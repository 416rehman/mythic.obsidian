
#include "MythicAbilityCost_Stamina.h"

#include "MythicGameplayAbility.h"
#include "NativeGameplayTags.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "AbilitySystemComponent.h"

UMythicAbilityCost_Stamina::UMythicAbilityCost_Stamina() {
    Cost.SetValue(10.0f);
    FailureTag = NOTIFY_ABILITY_ACTIVATION_FAILED_COST;
}

bool UMythicAbilityCost_Stamina::CheckCost(const UMythicGameplayAbility *Ability, const FGameplayAbilitySpecHandle Handle,
                                           const FGameplayAbilityActorInfo *ActorInfo, FGameplayTagContainer *OptionalRelevantTags) const {
    if (!Ability || !ActorInfo) {
        return false;
    }

    const UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(ActorInfo->AvatarActor.Get());
    if (!Life) {
        return false;
    }

    const bool bCanApplyCost = Life->CanSpendStamina(AtLevel(Ability->GetAbilityLevel(Handle, ActorInfo)));

    if (!bCanApplyCost && OptionalRelevantTags && FailureTag.IsValid()) {
        OptionalRelevantTags->AddTag(FailureTag);
    }

    return bCanApplyCost;
}

double UMythicAbilityCost_Stamina::SecondsUntilCostChanges(const UMythicGameplayAbility *Ability, FGameplayAbilitySpecHandle Handle,
                                                           const FGameplayAbilityActorInfo *ActorInfo) const {
    if (!Ability || !ActorInfo) return 0.;
    const auto *Life = UMythicLifeComponent::FindHealthComponent(ActorInfo->AvatarActor.Get());
    return Life ? Life->SecondsUntilStaminaCostChanges(AtLevel(Ability->GetAbilityLevel(Handle, ActorInfo))) : 0.;
}

void UMythicAbilityCost_Stamina::ApplyCost(const UMythicGameplayAbility *Ability, const FGameplayAbilitySpecHandle Handle,
                                           const FGameplayAbilityActorInfo *ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) {
    if (!ActorInfo || !ActorInfo->IsNetAuthority() || !Ability) {
        return;
    }

    if (UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(ActorInfo->AvatarActor.Get())) {
        const float Price = AtLevel(Ability->GetAbilityLevel(Handle, ActorInfo));
        if (Ability->IsInstantiated()) Life->PayStamina(Price, Ability->StaminaPaid);
        else Life->TrySpendStamina(Price);
    }
}
