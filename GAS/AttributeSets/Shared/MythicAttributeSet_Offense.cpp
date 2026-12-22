

#include "MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicStatusRegistry.h"

#include "Net/UnrealNetwork.h"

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

void UMythicAttributeSet_Offense::OnRep_Power(const FGameplayAttributeData &OldPower) {
    PublishReplicated(GetPowerAttribute(), Power, OldPower);
}

void UMythicAttributeSet_Offense::OnRep_DamagePerHit(const FGameplayAttributeData &OldDamagePerHit) {
    PublishReplicated(GetDamagePerHitAttribute(), DamagePerHit, OldDamagePerHit);
}

void UMythicAttributeSet_Offense::OnRep_AttackSpeed(const FGameplayAttributeData &OldAttackSpeed) {
    PublishReplicated(GetAttackSpeedAttribute(), AttackSpeed, OldAttackSpeed);
}

void UMythicAttributeSet_Offense::OnRep_CriticalHitChance(const FGameplayAttributeData &OldCriticalHitChance) {
    PublishReplicated(GetCriticalHitChanceAttribute(), CriticalHitChance, OldCriticalHitChance);
}

void UMythicAttributeSet_Offense::OnRep_CriticalHitDamage(const FGameplayAttributeData &OldCriticalHitDamage) {
    PublishReplicated(GetCriticalHitDamageAttribute(), CriticalHitDamage, OldCriticalHitDamage);
}

void UMythicAttributeSet_Offense::OnRep_ApplyBurnOnHitChance(const FGameplayAttributeData &OldApplyBurnOnHitChance) {
    PublishReplicated(GetApplyBurnOnHitChanceAttribute(), ApplyBurnOnHitChance, OldApplyBurnOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplyBleedOnHitChance(const FGameplayAttributeData &OldApplyBleedOnHitChance) {
    PublishReplicated(GetApplyBleedOnHitChanceAttribute(), ApplyBleedOnHitChance, OldApplyBleedOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplyPoisonOnHitChance(const FGameplayAttributeData &OldApplyPoisonOnHitChance) {
    PublishReplicated(GetApplyPoisonOnHitChanceAttribute(), ApplyPoisonOnHitChance, OldApplyPoisonOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplySlowOnHitChance(const FGameplayAttributeData &OldApplySlowOnHitChance) {
    PublishReplicated(GetApplySlowOnHitChanceAttribute(), ApplySlowOnHitChance, OldApplySlowOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplyFreezeOnHitChance(const FGameplayAttributeData &OldApplyFreezeOnHitChance) {
    PublishReplicated(GetApplyFreezeOnHitChanceAttribute(), ApplyFreezeOnHitChance, OldApplyFreezeOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplyStunOnHitChance(const FGameplayAttributeData &OldApplyStunOnHitChance) {
    PublishReplicated(GetApplyStunOnHitChanceAttribute(), ApplyStunOnHitChance, OldApplyStunOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplyWeakenOnHitChance(const FGameplayAttributeData &OldApplyWeakenOnHitChance) {
    PublishReplicated(GetApplyWeakenOnHitChanceAttribute(), ApplyWeakenOnHitChance, OldApplyWeakenOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ApplyTerrifyOnHitChance(const FGameplayAttributeData &OldApplyTerrifyOnHitChance) {
    PublishReplicated(GetApplyTerrifyOnHitChanceAttribute(), ApplyTerrifyOnHitChance, OldApplyTerrifyOnHitChance);
}

void UMythicAttributeSet_Offense::OnRep_ControlPotency(const FGameplayAttributeData &OldControlPotency) {
    PublishReplicated(GetControlPotencyAttribute(), ControlPotency, OldControlPotency);
}

void UMythicAttributeSet_Offense::OnRep_BonusSkillDamage(const FGameplayAttributeData &OldBonusSkillDamage) {
    PublishReplicated(GetBonusSkillDamageAttribute(), BonusSkillDamage, OldBonusSkillDamage);
}

void UMythicAttributeSet_Offense::OnRep_StatusThresholdReduction(const FGameplayAttributeData &OldStatusThresholdReduction) {
    PublishReplicated(GetStatusThresholdReductionAttribute(), StatusThresholdReduction, OldStatusThresholdReduction);
}

void UMythicAttributeSet_Offense::OnRep_BonusSwordDamage(const FGameplayAttributeData &OldBonusSwordDamage) {
    PublishReplicated(GetBonusSwordDamageAttribute(), BonusSwordDamage, OldBonusSwordDamage);
}

void UMythicAttributeSet_Offense::OnRep_BonusAxeDamage(const FGameplayAttributeData &OldBonusAxeDamage) {
    PublishReplicated(GetBonusAxeDamageAttribute(), BonusAxeDamage, OldBonusAxeDamage);
}

void UMythicAttributeSet_Offense::OnRep_BonusDaggerDamage(const FGameplayAttributeData &OldBonusDaggerDamage) {
    PublishReplicated(GetBonusDaggerDamageAttribute(), BonusDaggerDamage, OldBonusDaggerDamage);
}

void UMythicAttributeSet_Offense::OnRep_BonusSickleDamage(const FGameplayAttributeData &OldBonusSickleDamage) {
    PublishReplicated(GetBonusSickleDamageAttribute(), BonusSickleDamage, OldBonusSickleDamage);
}

void UMythicAttributeSet_Offense::OnRep_BonusSpearDamage(const FGameplayAttributeData &OldBonusSpearDamage) {
    PublishReplicated(GetBonusSpearDamageAttribute(), BonusSpearDamage, OldBonusSpearDamage);
}

void UMythicAttributeSet_Offense::OnRep_BonusHammerDamage(const FGameplayAttributeData &OldBonusHammerDamage) {
    PublishReplicated(GetBonusHammerDamageAttribute(), BonusHammerDamage, OldBonusHammerDamage);
}

void UMythicAttributeSet_Offense::
OnRep_IncreasedDamageToEnemiesUnderStatusEffects(const FGameplayAttributeData &OldIncreasedDamageToEnemiesUnderStatusEffects) {
    PublishReplicated(GetIncreasedDamageToEnemiesUnderStatusEffectsAttribute(), IncreasedDamageToEnemiesUnderStatusEffects, OldIncreasedDamageToEnemiesUnderStatusEffects);
}

void UMythicAttributeSet_Offense::OnRep_BonusDamageToSuperiorEnemies(const FGameplayAttributeData &OldBonusDamageToSuperiorEnemies) {
    PublishReplicated(GetBonusDamageToSuperiorEnemiesAttribute(), BonusDamageToSuperiorEnemies, OldBonusDamageToSuperiorEnemies);
}

void UMythicAttributeSet_Offense::OnRep_OutgoingDamageMultiplier(const FGameplayAttributeData &OldOutgoingDamageMultiplier) {
    PublishReplicated(GetOutgoingDamageMultiplierAttribute(), OutgoingDamageMultiplier, OldOutgoingDamageMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_StatusBuildupMultiplier(const FGameplayAttributeData &OldStatusBuildupMultiplier) {
    PublishReplicated(GetStatusBuildupMultiplierAttribute(), StatusBuildupMultiplier, OldStatusBuildupMultiplier);
}

void UMythicAttributeSet_Offense::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, Power, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, DamagePerHit, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, AttackSpeed, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, CriticalHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, CriticalHitDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyBurnOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyBleedOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyPoisonOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplySlowOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyFreezeOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyStunOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyWeakenOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ApplyTerrifyOnHitChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, ControlPotency, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusSkillDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, StatusThresholdReduction, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusSwordDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusAxeDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusDaggerDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusSickleDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusSpearDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusHammerDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, IncreasedDamageToEnemiesUnderStatusEffects, COND_OwnerOnly,
                                   REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BonusDamageToSuperiorEnemies, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, OutgoingDamageMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, StatusBuildupMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BurnBonusDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BleedBonusDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, PoisonBonusDamage, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BurnDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, BleedDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, PoisonDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, SlowDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, FreezeDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, StunDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, WeakenDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, TerrifyDurationMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, SkillRadiusBonus, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, SkillTargetCountBonus, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Offense, SkillDurationBonus, COND_OwnerOnly, REPNOTIFY_Always);
}

void UMythicAttributeSet_Offense::OnRep_BurnBonusDamage(const FGameplayAttributeData &OldBurnBonusDamage) {
    PublishReplicated(GetBurnBonusDamageAttribute(), BurnBonusDamage, OldBurnBonusDamage);
}

void UMythicAttributeSet_Offense::OnRep_BleedBonusDamage(const FGameplayAttributeData &OldBleedBonusDamage) {
    PublishReplicated(GetBleedBonusDamageAttribute(), BleedBonusDamage, OldBleedBonusDamage);
}

void UMythicAttributeSet_Offense::OnRep_PoisonBonusDamage(const FGameplayAttributeData &OldPoisonBonusDamage) {
    PublishReplicated(GetPoisonBonusDamageAttribute(), PoisonBonusDamage, OldPoisonBonusDamage);
}

void UMythicAttributeSet_Offense::OnRep_BurnDurationMultiplier(const FGameplayAttributeData &OldBurnDurationMultiplier) {
    PublishReplicated(GetBurnDurationMultiplierAttribute(), BurnDurationMultiplier, OldBurnDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_BleedDurationMultiplier(const FGameplayAttributeData &OldBleedDurationMultiplier) {
    PublishReplicated(GetBleedDurationMultiplierAttribute(), BleedDurationMultiplier, OldBleedDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_PoisonDurationMultiplier(const FGameplayAttributeData &OldPoisonDurationMultiplier) {
    PublishReplicated(GetPoisonDurationMultiplierAttribute(), PoisonDurationMultiplier, OldPoisonDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_SlowDurationMultiplier(const FGameplayAttributeData &OldSlowDurationMultiplier) {
    PublishReplicated(GetSlowDurationMultiplierAttribute(), SlowDurationMultiplier, OldSlowDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_FreezeDurationMultiplier(const FGameplayAttributeData &OldFreezeDurationMultiplier) {
    PublishReplicated(GetFreezeDurationMultiplierAttribute(), FreezeDurationMultiplier, OldFreezeDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_StunDurationMultiplier(const FGameplayAttributeData &OldStunDurationMultiplier) {
    PublishReplicated(GetStunDurationMultiplierAttribute(), StunDurationMultiplier, OldStunDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_WeakenDurationMultiplier(const FGameplayAttributeData &OldWeakenDurationMultiplier) {
    PublishReplicated(GetWeakenDurationMultiplierAttribute(), WeakenDurationMultiplier, OldWeakenDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_TerrifyDurationMultiplier(const FGameplayAttributeData &OldTerrifyDurationMultiplier) {
    PublishReplicated(GetTerrifyDurationMultiplierAttribute(), TerrifyDurationMultiplier, OldTerrifyDurationMultiplier);
}

void UMythicAttributeSet_Offense::OnRep_SkillRadiusBonus(const FGameplayAttributeData &OldSkillRadiusBonus) {
    PublishReplicated(GetSkillRadiusBonusAttribute(), SkillRadiusBonus, OldSkillRadiusBonus);
}

void UMythicAttributeSet_Offense::OnRep_SkillTargetCountBonus(const FGameplayAttributeData &OldSkillTargetCountBonus) {
    PublishReplicated(GetSkillTargetCountBonusAttribute(), SkillTargetCountBonus, OldSkillTargetCountBonus);
}

void UMythicAttributeSet_Offense::OnRep_SkillDurationBonus(const FGameplayAttributeData &OldSkillDurationBonus) {
    PublishReplicated(GetSkillDurationBonusAttribute(), SkillDurationBonus, OldSkillDurationBonus);
}

