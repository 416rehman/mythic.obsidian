// Copyright Stellar Games. All Rights Reserved.

#include "GAS/Executions/MythicMMC_PrimaryFromLevel.h"

#include "GameplayEffectAggregator.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"

UMythicMMC_PrimaryFromLevel::UMythicMMC_PrimaryFromLevel() {
    XpDef = FGameplayEffectAttributeCaptureDefinition(
        UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);
    RelevantAttributesToCapture.Add(XpDef);
}

float UMythicMMC_PrimaryFromLevel::CalculateBaseMagnitude_Implementation(const FGameplayEffectSpec &Spec) const {
    FAggregatorEvaluateParameters Evaluation;
    Evaluation.SourceTags = Spec.CapturedSourceTags.GetAggregatedTags();
    Evaluation.TargetTags = Spec.CapturedTargetTags.GetAggregatedTags();
    float CombatXp = 0.f;
    if (!GetCapturedAttributeMagnitude(XpDef, Spec, Evaluation, CombatXp)) return 0.f;

    const auto *Combat = UProficiencyDefinition::FindByProgressAttribute(XpDef.AttributeToCapture);
    return Combat ? GrowthAtLevel(UProficiencyDefinition::CalcLevelAtXP(CombatXp, Combat)) : 0.f;
}

float UMythicMMC_PrimaryFromLevel::GrowthAtLevel(int32 Level) const {
    const FCurveTableRowHandle *Curve = GetGrowthCurve();
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    if (!Curve || Curve->IsNull() || !Settings || Level <= 1) return 0.f;

    // The seed already includes the first level. Primary stats advance in whole points.
    const float Tail = Settings->PlayerPrimaryTailGrowth;
    return FMath::RoundToFloat(MythicCombat::SampleOpenEnded(*Curve, Level, Tail) - MythicCombat::SampleOpenEnded(*Curve, 1.0f, Tail));
}

const FCurveTableRowHandle *UMythicMMC_PowerFromLevel::GetGrowthCurve() const {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    return Settings ? &Settings->PlayerPowerCurve : nullptr;
}

const FCurveTableRowHandle *UMythicMMC_StrengthFromLevel::GetGrowthCurve() const {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    return Settings ? &Settings->PlayerStrengthCurve : nullptr;
}
