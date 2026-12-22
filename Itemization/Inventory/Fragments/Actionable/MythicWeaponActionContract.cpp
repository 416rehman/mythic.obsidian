#include "MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "AttackFragment.h"
#include "WeaponBlockFragment.h"
#include "WeaponSecondaryAttackFragment.h"
#include "Abilities/GameplayAbilityTypes.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/InventoryProviderInterface.h"
namespace MythicWeaponAction {
bool ValidateDefinition(const UItemDefinition* Definition,FText* Error) {
    auto Fail=[Error](const TCHAR* Why){if(Error)*Error=FText::FromString(Why);return false;};
    if (!Definition) return Fail(TEXT("Missing item definition"));
    int32 Primary=0, Secondary=0;
    for (const auto& Fragment:Definition->Fragments) {
        if (const auto* Attack=Cast<UAttackFragment>(Fragment)) {
            (Attack->IsSecondaryAttack()?Secondary:Primary)++;
            if (const auto* Heavy=Cast<UWeaponSecondaryAttackFragment>(Attack); Heavy && !Heavy->HasValidHeavyTuning())
                return Fail(TEXT("Invalid immutable heavy attack tuning"));
            if (Attack->InputTag!=Attack->GetCanonicalInputTag()) return Fail(TEXT("Attack role has a noncanonical input tag"));
        } else if (const auto* Block=Cast<UWeaponBlockFragment>(Fragment)) {
            ++Secondary;
            if (!Block->HasValidBuffs()) return Fail(TEXT("Invalid held defense contract"));
        }
    }
    const bool bWeapon=Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    if (Primary>1 || Secondary>1 || (Secondary && !bWeapon) || (bWeapon && Primary!=1))
        return Fail(TEXT("A weapon needs exactly one primary and at most one heavy OR held defense; non-weapons cannot grant a secondary"));
    return true;
}
EMythicAttackSourceDomain ResolveAttackSourceDomain(
    const UMythicItemInstance &Item) {
    const bool bWeapon = Item.HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    const bool bTool = Item.HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_TOOL);
    if (bWeapon == bTool) {
        return EMythicAttackSourceDomain::Invalid;
    }
    return bWeapon ? EMythicAttackSourceDomain::Weapon
                   : EMythicAttackSourceDomain::HarvestTool;
}

const UMythicHarvestToolTypeDefinition *
ResolveHarvestToolFamily(
    const UAttackFragment *AttackFragment) {
    UMythicItemInstance *ItemInstance = AttackFragment
        ? AttackFragment->GetOwningItemInstance()
        : nullptr;
    const UHarvestToolFragment *HarvestTool =
        UHarvestToolFragment::FindOnItem(ItemInstance);
    return HarvestTool ? HarvestTool->ToolType.Get() : nullptr;
}

EMythicAttackSourceDomain ResolveAttackSourceDomain(
    const UAttackFragment *AttackFragment) {
    const UMythicItemInstance *ItemInstance = AttackFragment
        ? AttackFragment->GetOwningItemInstance()
        : nullptr;
    if (!IsValid(ItemInstance)) {
        return EMythicAttackSourceDomain::Invalid;
    }
    const auto Domain = ResolveAttackSourceDomain(*ItemInstance);
    return AttackFragment->IsSecondaryAttack() && Domain!=EMythicAttackSourceDomain::Weapon
        ? EMythicAttackSourceDomain::Invalid : Domain;
}

static bool Match(const UItemFragment *Fragment, const UItemFragment *&Template) {
    const auto* Item=Fragment?Fragment->GetOwningItemInstance():nullptr;
    const auto* Definition=IsValid(Item)?Item->GetItemDefinition():nullptr;
    if (!IsValid(Fragment) || !Item || !Item->ContainsFragment(Fragment) || !ValidateDefinition(Definition)) return false;
    int32 Count = 0;
    for (const auto& Entry:Definition->Fragments) if (Entry && Entry->GetClass()==Fragment->GetClass()) {Template=Entry; ++Count;}
    if (Count!=1) return false;
    int32 LiveCount=0;
    for (const auto& Entry:Item->GetFragmentsView()) if (Entry && Entry->GetClass()==Fragment->GetClass()) ++LiveCount;
    if (LiveCount!=1) return false;
    // Exact class is deliberate: first-derived-match would let one source borrow another action's immutable config.
    if (const auto* Attack=Cast<UAttackFragment>(Fragment)) {
        const auto* Authored=Cast<UAttackFragment>(Template);
        if (const auto* Heavy=Cast<UWeaponSecondaryAttackFragment>(Attack)) {
            const auto* AuthoredHeavy=Cast<UWeaponSecondaryAttackFragment>(Template);
            if (!AuthoredHeavy || !Heavy->HasValidHeavyTuning()
                || Heavy->DamageMultiplier!=AuthoredHeavy->DamageMultiplier
                || Heavy->AttackRateMultiplier!=AuthoredHeavy->AttackRateMultiplier) return false;
        }
        return Authored && Attack->IsSecondaryAttack()==Authored->IsSecondaryAttack()
            && Attack->AttackConfig.AttackMontage==Authored->AttackConfig.AttackMontage
            && Attack->AttackConfig.ActionFacets==Authored->AttackConfig.ActionFacets;
    }
    return false;
}
bool MatchesDefinition(const UItemFragment *Fragment) {
    const UItemFragment *Template = nullptr;
    return Match(Fragment, Template);
}

static const UMythicItemInstance *EquippedItem(const UMythicInventoryComponent *Inventory, FGuid Tool) {
    if (!Inventory) return nullptr;
    const UMythicItemInstance *Source = nullptr;
    for (const auto &Slot : Inventory->GetAllSlots()) {
        const auto *Item = Slot.SlottedItemInstance.Get();
        if (!Slot.AppliesEquipmentEffects() || !IsValid(Item)) continue;
        if (Tool.IsValid() ? Item->GetItemInstanceGuid() != Tool : !Item->HasTypeTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)) continue;
        if (!Item->CanApplyWornEffects()) continue;
        if (Source) return nullptr;
        Source = Item;
    }
    return Source;
}

const UItemFragment *EquippedSecondary(const UMythicInventoryComponent *Inventory, FGuid &Item) {
    Item.Invalidate();
    const auto *Source = EquippedItem(Inventory, {});
    if (!Source || ResolveAttackSourceDomain(*Source) != EMythicAttackSourceDomain::Weapon) return nullptr;
    const auto *Guard = UItemDefinition::GetFragment<UWeaponBlockFragment>(Source->GetItemDefinition());
    const UAttackFragment *Action = Guard ? UAttackFragment::FindPrimaryOnItem(Source)
        : Source->GetFragment<UWeaponSecondaryAttackFragment>();
    const UItemFragment *Template = nullptr;
    if (!Action || !Match(Action, Template)) return nullptr;
    Item = Source->GetItemInstanceGuid();
    return Guard ? Guard : Template;
}

const UAttackFragment *EquippedAttack(const UMythicInventoryComponent *Inventory, bool bSecondary,
        FGuid Tool, const UAttackFragment **OutDefinition) {
    if (OutDefinition) *OutDefinition = nullptr;
    if (bSecondary && Tool.IsValid()) return nullptr;
    const auto *Source = EquippedItem(Inventory, Tool);
    if (!Source) return nullptr;
    const UAttackFragment *Attack = bSecondary ? Source->GetFragment<UWeaponSecondaryAttackFragment>()
        : UAttackFragment::FindPrimaryOnItem(Source);
    const auto Domain = Tool.IsValid() ? EMythicAttackSourceDomain::HarvestTool : EMythicAttackSourceDomain::Weapon;
    const UItemFragment *Template = nullptr;
    if (ResolveAttackSourceDomain(Attack) != Domain || !Match(Attack, Template)) return nullptr;
    if (OutDefinition) *OutDefinition = CastChecked<UAttackFragment>(Template);
    return Attack;
}

bool IsEquippedSource(const UItemFragment* Fragment,const FGameplayAbilityActorInfo* Info) {
    if (!Info || !MatchesDefinition(Fragment)) return false;
    const auto* Item=Fragment->GetOwningItemInstance(); auto* Inventory=Item->GetInventoryComponent();
    if (!Item->CanApplyWornEffects()) return false;
    AActor* Candidates[]={Info->OwnerActor.Get(),Info->AvatarActor.Get(),Info->PlayerController.Get()};
    for (AActor* Candidate:Candidates) {
        const auto* Provider=Cast<IInventoryProviderInterface>(Candidate);
        if (!Provider) if (const auto* Pawn=Cast<APawn>(Candidate)) Provider=Cast<IInventoryProviderInterface>(Pawn->GetController());
        if (!Provider) if (const auto* State=Cast<APlayerState>(Candidate)) Provider=Cast<IInventoryProviderInterface>(State->GetPlayerController());
        if (Provider && Provider->GetInventoryView().Contains(Inventory)) return true;
    }
    return false;
}
}
