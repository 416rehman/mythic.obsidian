#include "Itemization/Inventory/MythicNpcEquipment.h"

#include "Mythic.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameStateBase.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"

const UAttackFragment *FMythicNpcEquipment::Weapon() const {
    if (!Component) {
        return nullptr;
    }
    for (const FMythicInventorySlotEntry &Slot : Component->GetAllSlots()) {
        const UMythicItemInstance *Item = Slot.SlottedItemInstance;
        if (!Slot.IsGearSlot() || !Slot.SlotDefinition || Slot.SlotDefinition->SlotType != EInventorySlotType::MainHand || !Item) {
            continue;
        }
        const UDurabilityFragment *Durability = Item->GetFragment<UDurabilityFragment>();
        if (!Durability || !Durability->IsBroken()) {
            return Item->GetFragment<UAttackFragment>();
        }
    }
    return nullptr;
}

bool FMythicNpcEquipment::Issue(UMythicItemFactorySubsystem &Factory, UObject &ItemOuter, const FMythicEntityId &Id,
        TConstArrayView<FMythicResidentPossession> Possessions, TArrayView<FMythicInventorySlotEntry> Slots,
        TArray<FMythicInventoryRestoreSlot> &Staged) {
    for (int32 Index = 0; Index < Possessions.Num(); ++Index) {
        auto *Item = Possessions[Index].Materialize(Factory, ItemOuter, Id, Index);
        if (!Item) return false;
        int32 Pack = INDEX_NONE;
        int32 Gear = INDEX_NONE;
        for (int32 I = 0; I < Slots.Num(); ++I) {
            const auto &Slot = Slots[I];
            if (Slot.SlottedItemInstance || !Slot.AcceptsType(*Item) || !Slot.AllowsCopy(Slots, *Item)) continue;
            if (Slot.IsGearSlot()) {
                Gear = I;
                break;
            }
            if (Pack == INDEX_NONE && Slot.IsEmptyPickupSlot()) Pack = I;
        }
        const int32 Destination = Gear == INDEX_NONE ? Pack : Gear;
        if (Destination == INDEX_NONE) return false;
        Staged.Add({Destination, TStrongObjectPtr<UMythicItemInstance>(Item), Destination});
        Slots[Destination].SlottedItemInstance = Item;
    }
    return true;
}

bool FMythicNpcEquipment::Prepare(AActor &Owner, FMythicEntityId Id, const FMythicResidentRecord &Resident) {
    if (Component || !Owner.HasAuthority() || !Id.IsValid() || Resident.bPossessionsClaimed) return false;
    auto *Game = Owner.GetGameInstance();
    auto *Factory = UGameInstance::GetSubsystem<UMythicItemFactorySubsystem>(Game);
    auto *ItemOuter = Owner.GetWorld()->GetGameState();
    auto *Profile = UMythicLootSettings::Get().NpcInventory.Get();
    if (!Factory || !ItemOuter || !Profile) return false;
    // Equipping an item can call back into the registry and move its rows.
    const auto Possessions = Resident.Possessions;
    const auto Snapshot = Resident.InventorySnapshot;
    if (!Owner.FindComponentByClass<UMythicAffixApplicationComponent>()) {
        UMythicAffixApplicationComponent *Affixes = NewObject<UMythicAffixApplicationComponent>(&Owner);
        Affixes->SetIsReplicated(false);
        Affixes->RegisterComponent();
    }
    Component = NewObject<UMythicInventoryComponent>(&Owner);
    Subject = Id;
    Component->SetIsReplicated(false);
    Component->InventoryProfile = Profile;
    Component->RegisterComponent();
    if (Component->GetAllSlots().IsEmpty()) {
        Component->InitializeSlots();
    }

    bool bReady = false;
    if (!Snapshot.IsEmpty()) {
        FSerializedInventoryData Data;
        bReady = Data.ReadResident(Snapshot, Subject) && FSerializedInventoryData::Deserialize(
            Component, Data, FMythicInventoryRestoreContext::Resident(Subject), ItemOuter);
    } else {
        TArray<FMythicInventorySlotEntry> Layout(Component->GetAllSlots());
        TArray<FMythicInventoryRestoreSlot> Staged;
        bReady = Issue(*Factory, *ItemOuter, Subject, Possessions, Layout, Staged)
            && Component->TryRestoreSlots(Staged) && Archive();
    }

    if (!bReady) {
        UE_LOG(Myth, Warning, TEXT("Could not prepare resident inventory for %s"), *Id.ToDebugString());
        Release(false);
    }
    return bReady;
}

bool FMythicNpcEquipment::ResolveOutfit(const FMythicIdentityFragment &Identity, bool bUniformed,
                                        FMythicAppearancePublicState &State) const {
    return BuildOutfit(Identity, bUniformed && !Component,
        Component ? MakeConstArrayView(Component->GetAllSlots()) : TConstArrayView<FMythicInventorySlotEntry>(), State);
}

bool FMythicNpcEquipment::BuildOutfit(const FMythicIdentityFragment &Identity, bool bUniformed,
        TConstArrayView<FMythicInventorySlotEntry> Slots, FMythicAppearancePublicState &State) {
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    if (!Catalog) return false;
    TArray<FMythicAppearanceEquippedItem> Worn;
    for (const auto &Slot : Slots) {
        if (const UMythicItemInstance *Item = Slot.SlottedItemInstance;
            Item && Slot.IsGearSlot() && Catalog->FindGear(Item->GetItemDefinition())) {
            Worn.Add({Item->GetItemDefinition(), Slot.SlotDefinition->SlotType, Item->GetAppearanceData(), Item->GetItemInstanceGuid()});
        }
    }
    const bool bFemale = (Identity.GetDemographicFlags() & (1u << 4)) != 0;
    if (!Catalog->ResolveAmbientOutfit(Identity.GetNameSeed(), bFemale, bUniformed, State, Worn)) return false;
    State.Incarnation = FGuid::NewGuid();
    State.Revision = 1;
    State.AmbientAnimationPhase = static_cast<uint8>(Identity.GetNameSeed() ^ (Identity.GetNameSeed() >> 16));
    return true;
}

bool FMythicNpcEquipment::Archive() const {
    if (!Component) {
        return true;
    }
    UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Component->GetWorld());
    UMythicPersistentNPCRegistry *Registry = LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
    if (!Registry) return false;
    if (Registry->IsPermaDead(Subject)) {
        return LivingWorld->ReleaseNpcPossessions(Subject, *Component);
    }
    FSerializedInventoryData Data;
    TArray<uint8> Bytes;
    return Data.WriteResident(Component->GetAllSlots(), Subject, Bytes)
        && Registry->StoreResidentInventory(Subject, MoveTemp(Bytes));
}

bool FMythicNpcEquipment::Release(bool bArchive) {
    if (!Component) {
        return true;
    }
    if (bArchive && !Archive()) {
        UE_LOG(Myth, Error, TEXT("Could not archive resident inventory for %s"), *Subject.ToDebugString());
        if (!Component->GetOwner()->IsActorBeingDestroyed()) {
            return false;
        }
    }
    if (!Component->GetOwner()->IsActorBeingDestroyed() && Component->GetWorld() && !Component->GetWorld()->bIsTearingDown && !Component->TryResetSlots()) {
        UE_LOG(Myth, Error, TEXT("Cannot release the active inventory of %s"), *Subject.ToDebugString());
        return false;
    }
    Component->DestroyComponent();
    Component = nullptr;
    Subject.Reset();
    return true;
}
