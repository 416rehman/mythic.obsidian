#include "ActionableItemFragment.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GameplayAbilitySpec.h"

bool UActionableItemFragment::CanBeStackedWith(const UItemFragment *Other) const {
    const auto *Action = Cast<UActionableItemFragment>(Other);
    return Action && InputTag == Action->InputTag && Super::CanBeStackedWith(Other);
}

FGameplayAbilitySpecHandle UActionableItemFragment::GrantItemAbility(
    UMythicAbilitySystemComponent *ASC,
    UMythicItemInstance *ItemInstance,
    TSubclassOf<UMythicGameplayAbility> AbilityClass,
    const bool bBindInputTag) {
    if (!ASC || !ItemInstance || !AbilityClass || GetOwningItemInstance() != ItemInstance) return {};
    FGameplayAbilitySpec Spec(AbilityClass, 1, INDEX_NONE, this);
    if (bBindInputTag && InputTag.IsValid()) Spec.GetDynamicSpecSourceTags().AddTag(InputTag);
    return ASC->GiveAbility(Spec);
}
