
#include "GAS/Executions/MythicMMC_StatContribution.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicStatContribution.h"
#include "Mythic.h"
#include "Settings/MythicCombatSettings.h"

UMythicMMC_StatContribution::UMythicMMC_StatContribution() {
    // Captured from the Target, because this runs inside an infinite effect the character applies to itself.
    // Not snapshotted: raising Strength must move MaxHealth now, not at whatever value it held when the
    // effect was first applied.
    PowerDef = FGameplayEffectAttributeCaptureDefinition(
        UMythicAttributeSet_Offense::GetPowerAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);
    StrengthDef = FGameplayEffectAttributeCaptureDefinition(
        UMythicAttributeSet_Defense::GetStrengthAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);
    ResolveDef = FGameplayEffectAttributeCaptureDefinition(
        UMythicAttributeSet_Utility::GetResolveAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);

    RelevantAttributesToCapture.Add(PowerDef);
    RelevantAttributesToCapture.Add(StrengthDef);
    RelevantAttributesToCapture.Add(ResolveDef);
}

float UMythicMMC_StatContribution::MakeMultiplicativeFactor(
    const float Contribution) {
    const float Factor = 1.0f + Contribution;
    return FMath::IsFinite(Factor) && Factor > 0.0f ? Factor : 1.0f;
}

float UMythicMMC_StatContribution::CalculateBaseMagnitude_Implementation(const FGameplayEffectSpec &Spec) const {
    if (!TargetAttribute.IsValid()) {
        UE_LOG(Myth, Error,
               TEXT("Stat contribution MMC %s has no TargetAttribute; using neutral factor 1.0."),
               *GetNameSafe(this));
        return 1.0f;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Settings) {
        UE_LOG(Myth, Error,
               TEXT("Stat contribution MMC %s cannot resolve combat settings; using neutral factor 1.0."),
               *GetNameSafe(this));
        return 1.0f;
    }

    // The captures above recalculate this effect when a stat changes. The amount comes from the character's own rule.
    auto *Owner = FMythicGameplayEffectContext::FindSource(Spec.GetContext());
    const auto Read = [&](const FGameplayAttribute &Attribute) {
        float Value = 0.f;
        if (Owner) {
            UMythicAttributeSet::ReadCombatStat(*Owner, Attribute, *Spec.CapturedSourceTags.GetAggregatedTags(),
                *Spec.CapturedTargetTags.GetAggregatedTags(), Value);
        }
        return Value;
    };
    const float Power = Read(PowerDef.AttributeToCapture);
    const float Strength = Read(StrengthDef.AttributeToCapture);
    const float Resolve = Read(ResolveDef.AttributeToCapture);

    const float Contribution = FMythicStatContributionRules::ResolveTarget(
        Settings->StatContributions.Contributions, TargetAttribute,
        [Power, Strength, Resolve](const FGameplayAttribute &Attr) -> float {
            if (Attr == UMythicAttributeSet_Offense::GetPowerAttribute()) {
                return Power;
            }
            if (Attr == UMythicAttributeSet_Defense::GetStrengthAttribute()) {
                return Strength;
            }
            if (Attr == UMythicAttributeSet_Utility::GetResolveAttribute()) {
                return Resolve;
            }
            // A row sourced from a stat this calculation does not capture contributes nothing rather than
            // reading as a confident zero, so adding a source later is a capture change and not a silent bug.
            return 0.0f;
        });
    const float Factor = MakeMultiplicativeFactor(Contribution);
    if (Factor == 1.0f
        && (!FMath::IsFinite(Contribution)
            || !FMath::IsFinite(1.0f + Contribution)
            || Contribution <= -1.0f)) {
        UE_LOG(Myth, Error,
               TEXT("Stat contribution MMC %s produced invalid factor %.6f for %s; using neutral factor 1.0."),
               *GetNameSafe(this), Factor, *TargetAttribute.GetName());
        return 1.0f;
    }
    return Factor;
}
