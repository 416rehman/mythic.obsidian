#include "ConsumableActionFragment.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"

bool UConsumableActionFragment::ExecuteReservedInventoryAction(UMythicItemInstance *ItemInstance, bool &bConsumeOne) {
    bConsumeOne = false;
    if (!ItemInstance || GetOwningItemInstance() != ItemInstance || !ItemInstance->ContainsFragment(this)
        || !UMythicInventoryComponent::IsItemMutationFrozen(ItemInstance)) return false;
    auto *Owner = ItemInstance->GetInventoryOwner();
    if (!Owner || !Owner->HasAuthority() || !ItemInstance->GetItemDefinition()) return false;
    const auto *Source = GetConsumableActionFragmentFromDefinition(ItemInstance->GetItemDefinition());
    auto *ASC = UMythicCombatComponent::Find(Owner);
    if (!Source || !ASC) return false;

    const auto &Action = Source->ConsumableActionConfig;
    bool bAccepted = false;
    if (!Action.TagsToAdd.IsEmpty()) {
        UMythicTagComponent::Add(*ASC, Action.TagsToAdd);
        bAccepted = true;
    }
    if (!Action.TagsToRemove.IsEmpty() && UMythicTagComponent::Read(ASC).HasAny(Action.TagsToRemove)) {
        UMythicTagComponent::Remove(*ASC, Action.TagsToRemove);
        bAccepted = true;
    }
    if (Action.EventTag.IsValid() && UMythicEventComponent::IsHeard(*ASC, Action.EventTag)) {
        FGameplayEventData Payload;
        Payload.EventTag = Action.EventTag;
        Payload.Instigator = Owner;
        Payload.OptionalObject = this;
        UMythicEventComponent::Send(*ASC, Payload);
        bAccepted = true;
    }
    bConsumeOne = bAccepted;
    return bAccepted;
}
