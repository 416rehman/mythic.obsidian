#include "ConsumableActionFragment.h"

#include "AbilitySystemGlobals.h"
#include "GameplayAbilitySpec.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"

bool UConsumableActionFragment::ExecuteReservedInventoryAction(UMythicItemInstance *ItemInstance, bool &bConsumeOne) {
    bConsumeOne = false;
    if (!ItemInstance || GetOwningItemInstance() != ItemInstance || !ItemInstance->ContainsFragment(this)
        || !UMythicInventoryComponent::IsItemMutationFrozen(ItemInstance)) return false;
    auto *Owner = ItemInstance->GetInventoryOwner();
    if (!Owner || !Owner->HasAuthority() || !ItemInstance->GetItemDefinition()) return false;
    const auto *Source = GetConsumableActionFragmentFromDefinition(ItemInstance->GetItemDefinition());
    auto *ASC = Cast<UMythicAbilitySystemComponent>(UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Owner));
    if (!Source || !ASC) return false;

    const auto &Action = Source->ConsumableActionConfig;
    bool bAccepted = false;
    bool bRetainForGrant = false;
    if (Action.GameplayAbility) {
        if (Action.RemoveAbility) {
            if (const auto *Spec = ASC->FindAbilitySpecFromClass(Action.GameplayAbility)) {
                ASC->ClearAbility(Spec->Handle);
                bAccepted = true;
            }
        } else {
            // The item stays in the pack. Preparing it again must keep the original grant.
            const bool bGranted = ASC->GetActivatableAbilities().ContainsByPredicate([&](const FGameplayAbilitySpec &Spec) {
                return !Spec.PendingRemove && !Spec.RemoveAfterActivation && Spec.Ability
                    && Spec.Ability->GetClass() == Action.GameplayAbility.Get() && Spec.SourceObject.Get() == this;
            });
            if (!bGranted) {
                FGameplayAbilitySpec Spec(Action.GameplayAbility, 1, INDEX_NONE, this);
                if (InputTag.IsValid()) Spec.GetDynamicSpecSourceTags().AddTag(InputTag);
                if (!ASC->GiveAbility(Spec).IsValid()) return false;
            }
            bRetainForGrant = true;
            bAccepted = true;
        }
    }
    if (!Action.TagsToAdd.IsEmpty()) {
        ASC->AddLooseGameplayTags(Action.TagsToAdd, 1, EGameplayTagReplicationState::TagAndCountToAll);
        bAccepted = true;
    }
    if (!Action.TagsToRemove.IsEmpty() && ASC->HasAnyMatchingGameplayTags(Action.TagsToRemove)) {
        ASC->RemoveLooseGameplayTags(Action.TagsToRemove, 1, EGameplayTagReplicationState::TagAndCountToAll);
        bAccepted = true;
    }
    if (Action.EventTag.IsValid()) {
        FGameplayEventData Payload;
        Payload.EventTag = Action.EventTag;
        Payload.Instigator = Owner;
        Payload.OptionalObject = this;
        bAccepted |= ASC->HandleGameplayEvent(Payload.EventTag, &Payload) > 0;
    }
    bConsumeOne = bAccepted && !bRetainForGrant;
    return bAccepted;
}
