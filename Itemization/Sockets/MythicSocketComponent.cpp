#include "Itemization/Sockets/MythicSocketComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Misc/ScopeExit.h"

#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Sockets/MythicSocketTypes.h"
#include "Player/MythicPlayerController.h"

UMythicSocketComponent::UMythicSocketComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

AController *UMythicSocketComponent::GetOwningController() const {
    if (const APawn *Pawn = Cast<APawn>(GetOwner())) {
        return Pawn->GetController();
    }
    if (AController *AsController = Cast<AController>(GetOwner())) {
        return AsController;
    }
    return nullptr;
}

USocketsFragment *UMythicSocketComponent::GetSocketsFragment(UMythicItemInstance *Item) {
    if (!Item) {
        return nullptr;
    }
    return const_cast<USocketsFragment *>(Item->GetFragment<USocketsFragment>());
}

void UMythicSocketComponent::ServerSocketGem_Implementation(FGuid Operation, const FMythicInventorySourceLocator &Host,
                                                          int32 Index, const FMythicInventorySourceLocator &Stone) {
    const bool bPlaced = Operation.IsValid() && PlaceGem(Host, Index, Stone);
    ClientGemResult(Operation, {bPlaced ? EMythicSocketResult::Success : EMythicSocketResult::Changed});
}

void UMythicSocketComponent::ClientGemResult_Implementation(FGuid Operation, const FMythicSocketReceipt &Receipt) {
    OnGemSet.Broadcast(Operation, Receipt);
}

namespace {
bool OwnsSlot(const AMythicPlayerController &Player, const FMythicInventorySourceLocator &Entry) {
    if (!Entry.IsStructurallyValid() || !Player.GetInventoryView().Contains(Entry.Inventory.Get())
        || !IsValid(Entry.ExpectedItem) || Entry.ExpectedItem->GetInventoryComponent() != Entry.Inventory
        || UMythicInventoryComponent::IsItemMutationFrozen(Entry.ExpectedItem)) return false;
    return Entry.Inventory->GetItem(Entry.SlotIndex) == Entry.ExpectedItem
        && Entry.Inventory->CanPlayerTakeFromSlot(Entry.SlotIndex) && Entry.ExpectedItem->GetStacks() == Entry.ExpectedQuantity;
}
}

bool UMythicSocketComponent::IsBusy(const AMythicPlayerController &Player) {
    const auto *Combat = Player.GetCombatComponent();
    return UMythicTagComponent::Has(Combat, GAS_STATE_INCOMBAT)
        || UMythicTagComponent::Has(Combat, GAS_STATE_DOWNED);
}

bool UMythicSocketComponent::PlaceGem(const FMythicInventorySourceLocator &Host, int32 SocketIndex,
                                      const FMythicInventorySourceLocator &Stone) {
    auto *Player = Cast<AMythicPlayerController>(GetOwningController());
    if (!Player || !Player->HasAuthority() || IsBusy(*Player) || Host.ExpectedItem == Stone.ExpectedItem
        || !OwnsSlot(*Player, Host) || !OwnsSlot(*Player, Stone)) return false;
    auto *Target = Host.ExpectedItem.Get();
    auto *Sockets = GetSocketsFragment(Target);
    const auto *Well = Sockets ? Sockets->GetSocketState(SocketIndex) : nullptr;
    if (!Well || Well->bFilled || !Well->SocketGuid.IsValid()) return false;

    // A unit leaving a stack needs a distinct identity and source rolls, even when its values are identical.
    auto *Original = Stone.ExpectedItem.Get();
    const bool bSplit = Original->GetStacks() > 1;
    auto *Unit = bSplit ? Original->CloneForStackSplit(Player, 1) : Original;
    if (!Unit || Unit->GetStacks() != 1 || !Unit->GetItemDefinition() || Unit->GetFragment<USocketsFragment>()) return false;
    ON_SCOPE_EXIT { if (bSplit) Unit->MarkAsGarbage(); };
    const auto *Gem = Unit->GetFragment<UMythicGemFragment>();
    const FMythicGemUse *Use = nullptr;
    TArray<FRolledAffix> Affixes;
    TArray<FTalentSpec> Powers;
    if (!Gem || !FMythicSocketMath::IsGemCompatible(Gem->GetGemType(), Well->SocketColor)
        || !Gem->FindUse(*Target, Use) || !Gem->ReadUse(Use, Affixes, Powers)) return false;

    FMythicInlaidStone Record;
    Record.Identity = Unit->GetItemInstanceGuid();
    Record.Definition = Unit->GetItemDefinition();
    if (Use) Record.Position = Use->EquipmentSlot.Get();
    if (!Record.Identity.IsValid() || Record.Identity == Target->GetItemInstanceGuid()
        || Sockets->InlaidStones.ContainsByPredicate([&Record](const auto &Other) { return Record.Identity == Other.Identity; })
        || !Record.Item.Capture(*Unit)) return false;

    const UMythicInventoryComponent::FStagedSlotMutation Spend{
        Stone.Inventory.Get(), Stone.SlotIndex, Original, bSplit ? Original : nullptr, Stone.ExpectedQuantity - 1};
    const bool bSet = Host.Inventory->CommitRetiringItems(TConstArrayView<UMythicInventoryComponent::FStagedSlotMutation>(&Spend, 1), false, [&] {
        if (!Sockets->ServerSocketGem(SocketIndex, Gem->GetGemType(), Record.Identity, Affixes, Powers)) return false;
        Sockets->InlaidStones.Add(MoveTemp(Record));
        return true;
    });
    if (bSet) Host.Inventory->NotifyItemInstanceUpdated(Host.SlotIndex, false);
    return bSet;
}

int32 UMythicSocketComponent::RecoveryFee(const AMythicPlayerController &Player) {
    const auto *Vendor = Cast<UMythicVendorInventory>(Player.GetOpenContainer());
    return Vendor ? FMath::Max(0, Vendor->GetTerms().StoneRecoveryFee) : 0;
}

void UMythicSocketComponent::ServerRecoverGem_Implementation(FGuid Operation, uint8 Visit,
        const FMythicInventorySourceLocator &Host, int32 Index, FGuid Stone, int32 Fee) {
    auto *Player = Cast<AMythicPlayerController>(GetOwningController());
    FMythicSocketReceipt Receipt;
    if (Operation.IsValid() && Player && Player->HasAuthority() && Player->GetContainerVisit().Number == Visit
        && Player->CanUseOpenContainer(Player->GetOpenContainer()) && Fee > 0 && Fee == RecoveryFee(*Player) && OwnsSlot(*Player, Host)) {
        Receipt = IsBusy(*Player) ? FMythicSocketReceipt{EMythicSocketResult::Fighting} : Recover(*Player, Host, Index, Stone, Fee);
    }
    ClientGemResult(Operation, Receipt);
}

FMythicSocketReceipt UMythicSocketComponent::Recover(AMythicPlayerController &Player, const FMythicInventorySourceLocator &Host,
        int32 Index, FGuid Stone, int32 Fee) {
    auto *Sockets = GetSocketsFragment(Host.ExpectedItem.Get());
    const auto *Stored = Sockets ? Sockets->GetStone(Index) : nullptr;
    if (!Stored || !Stone.IsValid() || Stored->Identity != Stone) return {};
    auto *Vendor = Cast<UMythicVendorInventory>(Player.GetOpenContainer());
    if (!Vendor) return {};
    const auto *Coin = Vendor->ResolveCurrencyItemDefinition();
    if (!Coin) return {};
    const int32 Wallet = UMythicInventoryComponent::CountCarriedCurrency(Player, *Coin);
    if (Wallet < Fee) return {EMythicSocketResult::NeedGold, Fee - Wallet};

    const FMythicItemCharge Cost{Coin, Fee, nullptr, {}};
    UMythicInventoryComponent::FPaymentPlan Plan;
    if (!UMythicInventoryComponent::TrySpendItems(Player, TConstArrayView<FMythicItemCharge>(&Cost, 1), false, Plan)) return {};
    TStrongObjectPtr<UMythicItemInstance> Returned;
    if (!Stored->Item.Stage(&Player, Index, Returned) || Returned->GetStacks() != 1
        || Returned->GetItemInstanceGuid() != Stone || Returned->GetItemDefinition() != Stored->Definition.Get()) return {};
    auto *Gem = const_cast<UMythicGemFragment *>(Returned->GetFragment<UMythicGemFragment>());
    if (!Gem || Gem->GetGemType() != Sockets->GetSocketedGemType(Index)) return {};

    if (const auto *Talents = Host.ExpectedItem->GetFragment<UTalentFragment>()) {
        Gem->RestoreProgress(Sockets->GetSocketState(Index)->SocketGuid, Talents->TalentRuntimeReplicatedData.RolledTalents);
    }

    for (auto *Inventory : Player.GetInventoryView()) {
        if (!Inventory) continue;
        const auto &Slots = Inventory->GetAllSlots();
        for (int32 Slot = 0; Slot < Slots.Num(); ++Slot) {
            const auto &Entry = Slots[Slot];
            if (Entry.SlotDomain != EMythicInventorySlotDomain::Carried || !Entry.bCanPlayerTake
                || !Inventory->CanSlotAcceptItem(Slot, Returned.Get())) continue;
            // A payment that spends the last coin in a stack may also make room for the stone.
            auto *Payment = Plan.FindByPredicate([Inventory, Slot](const auto &Change) {
                return Change.Inventory == Inventory && Change.SlotIndex == Slot;
            });
            if (Payment && !Payment->ProposedItem) Payment->ProposedItem = Returned.Get();
            else if (!Entry.SlottedItemInstance) Plan.Add({Inventory, Slot, nullptr, Returned.Get()});
            else continue;
            if (!Host.Inventory->CommitRetiringItems(Plan, false, [&] {
                    return Sockets->ServerUnsocketGem(Index).IsValid();
                })) return {};
            Vendor->BookRecovery(Player, Fee);
            Host.Inventory->NotifyItemInstanceUpdated(Host.SlotIndex, false);
            return {EMythicSocketResult::Success, Fee, Returned->GetItemDefinition()->Name};
        }
    }
    return {EMythicSocketResult::NeedSpace};
}
