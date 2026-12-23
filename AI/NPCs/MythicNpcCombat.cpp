#include "AI/NPCs/MythicNpcCombat.h"

#include "AI/MythicTags_AI.h"
#include "AI/NpcAffixes/MythicNpcAffixPool.h"
#include "AI/NpcAffixes/MythicNpcAffixTypes.h"
#include "AI/NPCs/MythicNPCData.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr uint32 HealthSalt = 0x48EA17u;
constexpr uint32 DamageSalt = 0xD4A6E3u;

float LevelFactor(const FMythicEntityId& Id, int32 CombatLevel, const FCurveTableRowHandle &Low, const FCurveTableRowHandle &High,
                  float Growth, uint32 Salt) {
    const float Level = FMath::Max(1, CombatLevel);
    const float A = MythicCombat::SampleOpenEnded(Low, Level, Growth);
    const float B = MythicCombat::SampleOpenEnded(High, Level, Growth);
    FRandomStream Stream(HashCombineFast(GetTypeHash(Id), Salt));
    return FMath::Lerp(FMath::Min(A, B), FMath::Max(A, B), Stream.FRand());
}

float PositiveMultiplier(float Value) {
    return FMath::IsFinite(Value) && Value > 0.f ? Value : 1.f;
}
}

FMythicTierScaling FMythicNpcCombatSpec::ScalingFor(const UWorld& World) const {
    return ResolveScaling(World, Id, Data.CombatLevel, Tier, PartyHealth, PartyDamage, bTrained);
}

TArray<FGameplayTag> FMythicNpcCombatSpec::SelectAffixes(const UWorld &World, const FVector &Location) const {
    const int32 Rank = GetAITierInt(Tier);
    if (Rank <= 1 || !Id.IsValid()) return {};
    uint8 Danger = static_cast<uint8>(EMythicDangerTier::Safe);
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    if (const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr) {
        Danger = static_cast<uint8>(Grid->GetCellDangerTier(Grid->WorldToCell(Location)));
    }
    const int32 Budget = FMythicNpcAffixSelector::ComputeAffixBudget(Rank, Danger);
    if (Budget <= 0) return {};
    const auto &Pool = UMythicNpcAffixPool::Resolve(Affixes);
    FRandomStream Stream(static_cast<int32>(GetTypeHash(Id)));
    return FMythicNpcAffixSelector::Select(Rank, Danger, Budget, Pool, Stream);
}

FMythicTierScaling FMythicNpcCombatSpec::ResolveScaling(const UWorld& World, const FMythicEntityId& Id, int32 CombatLevel,
    FGameplayTag TierTag, float PartyHealth, float PartyDamage, bool bTrained) {
    const auto *Game = World.GetGameState<AMythicGameState>();
    const auto WorldTier = Game ? Game->GetWorldTierRates() : FMythicWorldTierRates();
    const FVector2D Party = FMythicEnemyScaling::ComputeStatMultiplier(Game ? Game->PlayerArray.Num() : 1,
        PartyHealth, PartyDamage, WorldTier.EnemyHealth, WorldTier.EnemyDamage);
    auto Tier = FMythicEnemyScaling::GetTierScaling(TierTag);
    float MaxScale = Party.X * Tier.HealthMult;
    float DamageScale = Party.Y * Tier.DamageMult;
    // A civilian's level determines trade and loot. Only trained attackers gain combat stats from it.
    if (Game && bTrained) {
        const auto *Settings = GetDefault<UMythicCombatSettings>();
        MaxScale *= LevelFactor(Id, CombatLevel, Game->HealthMinCurveRowHandle, Game->HealthMaxCurveRowHandle,
                                Settings->CombatantHealthTailGrowth, HealthSalt);
        DamageScale *= LevelFactor(Id, CombatLevel, Game->DamageMinCurveRowHandle, Game->DamageMaxCurveRowHandle,
                                   Settings->CombatantDamageTailGrowth, DamageSalt);
    }
    Tier.HealthMult = PositiveMultiplier(MaxScale);
    Tier.DamageMult = PositiveMultiplier(DamageScale);
    return Tier;
}
