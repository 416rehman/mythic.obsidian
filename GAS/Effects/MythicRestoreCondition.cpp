#include "GAS/Effects/MythicRestoreCondition.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GameplayEffectExtension.h"
#include "Settings/MythicDeveloperSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicRestoreCondition)

UMythicGE_RestoreCondition::UMythicGE_RestoreCondition() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    const auto AddGauge = [this](const FGameplayAttribute &Attribute) {
        auto &Modifier = Modifiers.AddDefaulted_GetRef();
        Modifier.Attribute = Attribute;
        Modifier.ModifierOp = EGameplayModOp::Override;
        FSetByCallerFloat Caller;
        Caller.DataName = Attribute.GetUProperty()->GetFName();
        Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(Caller);
    };
    AddGauge(UMythicAttributeSet_Life::GetHealthAttribute());
    AddGauge(UMythicAttributeSet_Defense::GetShieldAttribute());
    AddGauge(UMythicAttributeSet_Utility::GetCurrentStaminaAttribute());
    AddGauge(UMythicAttributeSet_Life::GetEncounterStrainAttribute());
    for (const auto &Gauge : UMythicAttributeSet_Defense::GetBuildupAttributes()) AddGauge(Gauge);
}

bool UMythicGE_RestoreCondition::IsRestore(const FGameplayEffectModCallbackData &Data) {
    return Data.EvaluatedData.ModifierOp == EGameplayModOp::Override
        && Data.EffectSpec.Def && Data.EffectSpec.Def->IsA<UMythicGE_RestoreCondition>();
}

bool FMythicCondition::Capture(const UMythicAbilitySystemComponent &ASC) {
    const auto *Life = ASC.GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC.GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC.GetSet<UMythicAttributeSet_Utility>();
    const auto *World = ASC.GetWorld();
    if (!World || !ASC.IsOwnerActorAuthoritative() || !Life || !Defense || !Utility || Life->GetHealth() <= 0.f) return false;

    WrittenAt = UMythicClockSubsystem::Now(*World);
    Health = {Life->GetHealth(), FMath::Max(0.f, Defense->GetHealthRegenRate())};
    // Temporary shield grants leave with their effects. They cannot become permanent points on another body.
    Shield = {FMath::Max(0.f, Defense->GetShield() - ASC.GetTotalOwnedShield()), FMath::Max(0.f, Defense->GetShieldRegenRate())};
    Stamina = {Utility->GetCurrentStamina(), FMath::Max(0.f, Utility->GetStaminaRegenRate())};
    Strain = Life->ReadEncounterStrain(WrittenAt);
    const auto Attributes = UMythicAttributeSet_Defense::GetBuildupAttributes();
    for (int32 Index = 0; Index < Attributes.Num(); ++Index) {
        Buildups[Index] = Attributes[Index].GetNumericValue(Defense);
    }
    return true;
}

bool FMythicCondition::Restore(UMythicAbilitySystemComponent &ASC) const {
    const auto *World = ASC.GetWorld();
    const auto *Life = ASC.GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC.GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC.GetSet<UMythicAttributeSet_Utility>();
    if (!World || !ASC.IsOwnerActorAuthoritative() || !Life || !Defense || !Utility || !IsSet()) return false;

    auto Spec = ASC.MakeOutgoingSpec(UMythicGE_RestoreCondition::StaticClass(), 1.f, ASC.MakeEffectContext());
    if (!Spec.IsValid()) return false;
    const auto SetGauge = [&Spec](const FGameplayAttribute &Attribute, float Value) {
        Spec.Data->SetSetByCallerMagnitude(Attribute.GetUProperty()->GetFName(), Value);
    };
    const double Elapsed = FMath::Max(0., UMythicClockSubsystem::Now(*World) - WrittenAt);
    SetGauge(Life->GetHealthAttribute(), Health.Read(Elapsed, Life->GetMaxHealth()));
    SetGauge(Defense->GetShieldAttribute(), Shield.Read(Elapsed, Defense->GetMaxShield()));
    SetGauge(Utility->GetCurrentStaminaAttribute(), Stamina.Read(Elapsed, Utility->GetMaxStamina()));
    SetGauge(Life->GetEncounterStrainAttribute(), MythicEncounter::DecayStrain(Strain, Elapsed, MythicEncounter::GetTuning()));
    const auto Attributes = Defense->GetBuildupAttributes();
    const float Decay = GetDefault<UMythicDeveloperSettings>()->StatusBuildupDecayPerSecond;
    for (int32 Index = 0; Index < Attributes.Num(); ++Index) {
        SetGauge(Attributes[Index], Defense->ComputeBuildupAfterDecay(Buildups[Index], Decay, static_cast<float>(Elapsed)));
    }
    return ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data).WasSuccessfullyApplied();
}
