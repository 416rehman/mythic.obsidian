#include "GAS/Effects/MythicWeaponDamageEffects.h"

#include "GameplayEffectComponent.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWeaponDamageEffects)

namespace {
template <typename TExecution>
void ConfigureExactInstantExecution(UGameplayEffect &Effect) {
    Effect.DurationPolicy = EGameplayEffectDurationType::Instant;
    Effect.Modifiers.Reset();
    Effect.Executions.Reset();

    FGameplayEffectExecutionDefinition &Execution =
        Effect.Executions.AddDefaulted_GetRef();
    Execution.CalculationClass = TExecution::StaticClass();
}
}

UMythicGE_WeaponDamageCalculation::UMythicGE_WeaponDamageCalculation() {
    ConfigureExactInstantExecution<UMythicDamageCalculation>(*this);
    GameplayCues.Reset();
}

bool UMythicGE_WeaponDamageCalculation::IsIntentOnly() const {
    return DurationPolicy == EGameplayEffectDurationType::Instant && Modifiers.IsEmpty() && GameplayCues.IsEmpty()
        && GEComponents.IsEmpty() && GetGrantedTags().IsEmpty() && GetBlockedAbilityTags().IsEmpty()
        && Executions.Num() == 1 && Executions[0].CalculationClass == UMythicDamageCalculation::StaticClass()
        && Executions[0].ConditionalGameplayEffects.IsEmpty() && Executions[0].CalculationModifiers.IsEmpty()
        && Executions[0].PassedInTags.IsEmpty();
}

UMythicGE_WeaponDamageApplication::UMythicGE_WeaponDamageApplication() {
    ConfigureExactInstantExecution<UMythicDamageApplication>(*this);
    GameplayCues.Reset();
    GameplayCues.Emplace(TAG_GameplayCue_Damage_Hit, 0.0f, 0.0f);
}

TSubclassOf<UGameplayEffect> MythicWeaponDamage::GetCalculationEffectClass() {
    return UMythicGE_WeaponDamageCalculation::StaticClass();
}

TSubclassOf<UGameplayEffect> MythicWeaponDamage::GetApplicationEffectClass() {
    return UMythicGE_WeaponDamageApplication::StaticClass();
}

bool MythicWeaponDamage::CanApplyToMass(const UGameplayEffect *Effect) {
    if (!Effect || Effect->DurationPolicy != EGameplayEffectDurationType::Instant || !Effect->Modifiers.IsEmpty()
        || Effect->Executions.Num() != 1 || Effect->FindComponent<UGameplayEffectComponent>()
        || !Effect->GetGrantedTags().IsEmpty() || !Effect->GetBlockedAbilityTags().IsEmpty()) return false;
    const auto &Execution = Effect->Executions[0];
    if (Execution.CalculationClass != UMythicDamageApplication::StaticClass() || !Execution.ConditionalGameplayEffects.IsEmpty()
        || !Execution.CalculationModifiers.IsEmpty() || !Execution.PassedInTags.IsEmpty()) return false;
    if (Effect->GameplayCues.Num() != 1) return false;
    const auto &Tags = Effect->GameplayCues[0].GameplayCueTags;
    return Tags.Num() == 1 && Tags.HasTagExact(TAG_GameplayCue_Damage_Hit);
}

FMythicDamageContainer MythicWeaponDamage::MakeDamageContainer() {
    FMythicDamageContainer Container;
    Container.DamageCalculationEffect = GetCalculationEffectClass();
    Container.DamageApplicationEffect = GetApplicationEffectClass();
    return Container;
}
