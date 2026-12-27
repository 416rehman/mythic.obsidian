
#include "MythicEnemyScaling.h"

#include "GAS/MythicCombatComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"
#include "GAS/Effects/MythicEffect.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_SCALING_HEALTH, "SetByCaller.Scaling.Health",
                               "Runtime health multiplier fed to the CombatScaling GE");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_SCALING_DAMAGE, "SetByCaller.Scaling.Damage",
                               "Runtime damage multiplier fed to the CombatScaling GE");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATE_COMBATSCALING, "GAS.State.CombatScaling",
                               "Granted by the infinite CombatScaling GE so pool-return can strip it (else it accumulates)");

FVector2D FMythicEnemyScaling::ComputeStatMultiplier(int32 PartySize, float PerExtraMemberHealth, float PerExtraMemberDamage,
                                                     float WorldHealthMultiplier, float WorldDamageMultiplier) {
    const int32 ExtraMembers = FMath::Max(PartySize, 1) - 1;

    const float PEMH = FMath::Max(PerExtraMemberHealth, 0.0f);
    const float PEMD = FMath::Max(PerExtraMemberDamage, 0.0f);

    // A world multiplier that has not replicated yet reads as zero. Treat anything non-positive as "no tier bonus"
    // so a late attribute leaves the enemy at its authored strength instead of erasing it.
    const float WorldH = WorldHealthMultiplier > 0.0f ? WorldHealthMultiplier : 1.0f;
    const float WorldD = WorldDamageMultiplier > 0.0f ? WorldDamageMultiplier : 1.0f;

    return FVector2D((1.0f + ExtraMembers * PEMH) * WorldH, (1.0f + ExtraMembers * PEMD) * WorldD);
}

FMythicTierScaling FMythicEnemyScaling::GetTierScaling(const FGameplayTag &TierTag) {
    const auto &Rows = GetDefault<UMythicCombatSettings>()->EnemyTierScaling;
    for (FGameplayTag Key = TierTag; Key.IsValid(); Key = Key.RequestDirectParent()) {
        if (const FMythicTierScaling *Row = Rows.Find(Key)) {
            return *Row;
        }
    }
    return {};
}

int32 FMythicEnemyScaling::ComputeDropItemLevel(float WorldItemLevelBase, const FGameplayTag &TierTag) {
    const int32 Base = FMath::RoundToInt(FMath::Max(WorldItemLevelBase, 0.0f));
    return FMath::Max(1, Base + GetTierScaling(TierTag).ItemLevelBonus);
}

UMythicGE_CombatScaling::UMythicGE_CombatScaling() {
    Lifetime = EMassEffectLifetime::Infinite;

    // Party, world and tier scaling is separate from what the primary stats add, so it multiplies on top of that.
    Modifiers = {
        {STAT_MAX_HEALTH, EMassAbilityOperation::MultiplyCompound, FMythicEffectAmount::SuppliedBy(GAS_SETBYCALLER_SCALING_HEALTH)},
        {STAT_DAMAGE_PER_HIT, EMassAbilityOperation::MultiplyCompound, FMythicEffectAmount::SuppliedBy(GAS_SETBYCALLER_SCALING_DAMAGE)}
    };
    GrantedTags.AddTag(GAS_STATE_COMBATSCALING);
}
