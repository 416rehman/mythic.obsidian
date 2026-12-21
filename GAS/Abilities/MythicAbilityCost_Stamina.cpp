
#include "MythicAbilityCost_Stamina.h"

#include "GAS/MythicTags_GAS.h"

UMythicAbilityCost_Stamina::UMythicAbilityCost_Stamina() {
    Cost.SetValue(10.0f);
    FailureTag = NOTIFY_ABILITY_ACTIVATION_FAILED_COST;
}

bool UMythicAbilityCost_Stamina::AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *, int32 Level) const {
    Price.StaminaFailure = FailureTag;
    return Price.Stamina.Add(AtLevel(Level));
}
