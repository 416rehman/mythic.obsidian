

#include "MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicStatusRegistry.h"

UMythicAttributeSet_Offense::UMythicAttributeSet_Offense() {
    InitOutgoingDamageMultiplier(1.0f);
    InitStatusBuildupMultiplier(1.0f);
    InitBurnDurationMultiplier(1.0f);
    InitBleedDurationMultiplier(1.0f);
    InitPoisonDurationMultiplier(1.0f);
    InitSlowDurationMultiplier(1.0f);
    InitFreezeDurationMultiplier(1.0f);
    InitStunDurationMultiplier(1.0f);
    InitWeakenDurationMultiplier(1.0f);
    InitTerrifyDurationMultiplier(1.0f);
}

bool UMythicAttributeSet_Offense::IsStatusScalingAttribute(const FGameplayAttribute &Attribute) {
    return UMythicStatusRegistry::ScalingAttributes().Contains(Attribute);
}

bool UMythicAttributeSet_Offense::IsProbabilityAttribute(const FGameplayAttribute &Attribute) {
    return Attribute == GetCriticalHitChanceAttribute()
        || UMythicStatusRegistry::ProcAttributes(EGameplayEffectAttributeCaptureSource::Source).Contains(Attribute);
}

FMythicAttributeLimits UMythicAttributeSet_Offense::GetFixedLimits(const FGameplayAttribute &Attribute) const {
    // The permanent stat ledger verifies the base it wrote, even when a probability exceeds one.
    if (IsProbabilityAttribute(Attribute)) return {TEXT("probability"), 0.f, 1.f};
    if (Attribute == GetStatusBuildupMultiplierAttribute() || IsStatusScalingAttribute(Attribute)) {
        return {TEXT("non-negative"), 0.f, MAX_flt, true};
    }
    return {};
}
