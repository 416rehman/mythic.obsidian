#include "Player/Proficiency/MythicProficiencyLevels.h"

#include "Engine/World.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Mythic.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Stats/MythicTags_Stats.h"
#include "System/MythicAssetManager.h"

namespace {
float OverallXpMax(const UMythicCombatComponent &System) {
    float Sum = 0.f, Weights = 0.f;
    for (const auto &Track : UMythicAssetManager::Get().GetProficiencyTracks()) {
        Sum += System.GetStat(Track.MaxXp) * Track.Definition->OverallWeight;
        Weights += Track.Definition->OverallWeight;
    }
    float Best = 1.f;
    for (const auto &Row : UMythicValuesSettings::Get().OverallXp.Breadth) Best += Row.Bonus;
    return Weights > 0.f ? Sum / Weights * Best : 0.f;
}

float OverallXp(const UMythicCombatComponent &System) {
    const auto &Rules = UMythicValuesSettings::Get().OverallXp;
    TArray<int32, TInlineAllocator<4>> Reached;
    Reached.SetNumZeroed(Rules.Breadth.Num());
    float Sum = 0.f, Weights = 0.f;
    for (const auto &Track : UMythicAssetManager::Get().GetProficiencyTracks()) {
        const float Xp = System.GetStat(Track.Xp);
        const float Capacity = System.GetStat(Track.MaxXp);
        Sum += Xp * Track.Definition->OverallWeight;
        Weights += Track.Definition->OverallWeight;
        const float Progress = Capacity > 0.f ? Xp / Capacity : 0.f;
        // A track counts for the highest row it reaches only.
        const int32 Row = Rules.Breadth.IndexOfByPredicate([Progress](const auto &Step) { return Progress >= Step.Progress; });
        if (Row != INDEX_NONE) ++Reached[Row];
    }
    if (Weights <= 0.f) return 0.f;
    float Multiplier = 1.f;
    for (int32 I = 0; I < Reached.Num(); ++I) {
        if (Reached[I] >= Rules.Breadth[I].Tracks) Multiplier += Rules.Breadth[I].Bonus;
    }
    const bool bOneSided = Reached.Num() > 1 && Reached[0] == 1 && Reached[1] <= Rules.OneSidedTracks;
    if (bOneSided) Multiplier -= Rules.OneSidedPenalty;
    return FMath::Max(0.f, Sum / Weights * Multiplier);
}
}

float MythicProficiencyLevels::ComposeXpMultipliers(float ProficiencyXpBonus, float EnlightenBonus) {
    return FMath::Max(0.0f, 1.0f + ProficiencyXpBonus + EnlightenBonus);
}

float MythicProficiencyLevels::ApplyWorldTierXpMultiplier(float ScaledXp, float WorldTierMultiplier) {
    return ScaledXp * (WorldTierMultiplier > 0.0f ? WorldTierMultiplier : 1.0f);
}

float MythicProficiencyLevels::ScaleGain(const UMythicCombatComponent &System, float Xp) {
    const bool bEnlightened = UMythicTagComponent::Has(&System, GAS_BUFF_ENLIGHTEN);
    const float Multiplier = ComposeXpMultipliers(System.GetStat(STAT_PROFICIENCY_XP_BONUS),
        bEnlightened ? GetDefault<UMythicCombatSettings>()->EnlightenProficiencyBonus : 0.f);
    const auto *World = System.GetWorld();
    const auto *Game = World ? World->GetGameState<AMythicGameState>() : nullptr;
    return ApplyWorldTierXpMultiplier(Xp * Multiplier, Game ? Game->GetWorldTierRates().Experience : 1.f);
}

int32 MythicProficiencyLevels::GetLevel(const UMythicCombatComponent *System, bool &bFound) {
    bFound = System && System->HasStat(STAT_OVERALL_XP);
    if (!bFound) {
        UE_LOG(Myth, Error, TEXT("%s has no overall XP to read a level from."), *GetNameSafe(System ? System->GetOwner() : nullptr));
        return 0;
    }
    return LevelFromXp(UMythicStatComponent::Read(System, STAT_OVERALL_XP), UMythicStatComponent::Read(System, STAT_OVERALL_XP_MAX));
}

int32 MythicProficiencyLevels::LevelFromXp(const float CurrentXp, const float MaxXp) {
    auto Settings = GetDefault<UMythicValuesSettings>();
    if (!Settings) {
        UE_LOG(Myth, Error, TEXT("Unable to find UMythicValuesSettings"));
        return 0;
    }

    const float MaxLevel = Settings->MaxLevel;
    if (MaxXp <= 0.0f) {
        return 1;
    }
    const float Fraction = FMath::Clamp(CurrentXp / MaxXp, 0.0f, 1.0f);

    // Proficiency XP curves are geometric, so the overall pair (a weighted average of them) is too. A
    // flat ratio against the lifetime total parks a new character at level 1 for hours; inverting the
    // same authored curve shape (the combat track's growth rate, rescaled to the overall span) paces
    // overall levels like proficiency levels. Falls back to the flat ratio only when no track is
    // authored.
    const UProficiencyDefinition *CombatDef =
        UProficiencyDefinition::FindByProgressAttribute(STAT_COMBAT_PROFICIENCY);
    if (CombatDef && CombatDef->GrowthRate > 1.0f + KINDA_SMALL_NUMBER && CombatDef->MaxLevel > 1) {
        const float Growth = CombatDef->GrowthRate;
        const float TrackSpan = static_cast<float>(CombatDef->MaxLevel);
        const float GeometricSpan = FMath::Pow(Growth, TrackSpan - 1.0f) - 1.0f;
        const float TrackLevel = 1.0f + FMath::LogX(Growth, 1.0f + Fraction * GeometricSpan);
        const float Level = 1.0f + (TrackLevel - 1.0f) * (MaxLevel - 1.0f) / (TrackSpan - 1.0f);
        return FMath::FloorToInt32(FMath::Clamp(Level, 1.0f, MaxLevel));
    }
    return FMath::FloorToInt32(FMath::Clamp(1.0f + Fraction * (MaxLevel - 1.0f), 1.0f, MaxLevel));
}

void MythicProficiencyLevels::GetLevelXpWindow(const float CurrentXp, const float MaxXp, int32 &OutLevel, float &OutIntoLevel,
        float &OutLevelSpan) {
    OutLevel = LevelFromXp(CurrentXp, MaxXp);
    OutIntoLevel = 0.0f;
    OutLevelSpan = 0.0f;
    auto Settings = GetDefault<UMythicValuesSettings>();
    if (!Settings || MaxXp <= 0.0f) {
        return;
    }
    const float MaxLevel = static_cast<float>(Settings->MaxLevel);

    // The same curve LevelFromXp inverts, run forward: the overall XP at which a given overall level
    // starts. The two must share one shape or the bar would disagree with the number beside it.
    const UProficiencyDefinition *CombatDef =
        UProficiencyDefinition::FindByProgressAttribute(STAT_COMBAT_PROFICIENCY);
    auto XpAtLevel = [&](const float Level) -> float {
        const float Clamped = FMath::Clamp(Level, 1.0f, MaxLevel);
        if (CombatDef && CombatDef->GrowthRate > 1.0f + KINDA_SMALL_NUMBER && CombatDef->MaxLevel > 1) {
            const float Growth = CombatDef->GrowthRate;
            const float TrackSpan = static_cast<float>(CombatDef->MaxLevel);
            const float TrackLevel = 1.0f + (Clamped - 1.0f) * (TrackSpan - 1.0f) / (MaxLevel - 1.0f);
            return MaxXp * (FMath::Pow(Growth, TrackLevel - 1.0f) - 1.0f) / (FMath::Pow(Growth, TrackSpan - 1.0f) - 1.0f);
        }
        return MaxXp * (Clamped - 1.0f) / (MaxLevel - 1.0f);
    };

    const float LevelStart = XpAtLevel(static_cast<float>(OutLevel));
    const float LevelEnd = OutLevel >= Settings->MaxLevel ? MaxXp : XpAtLevel(static_cast<float>(OutLevel + 1));
    OutIntoLevel = FMath::Max(0.0f, CurrentXp - LevelStart);
    OutLevelSpan = FMath::Max(0.0f, LevelEnd - LevelStart);
}

void MythicProficiencyLevels::Refresh(UMythicCombatComponent &System, const FMythicStat &Changed) {
    for (const auto &Track : UMythicAssetManager::Get().GetProficiencyTracks()) {
        if (Changed == Track.MaxXp) {
            System.SetStatBase(STAT_OVERALL_XP_MAX, OverallXpMax(System));
            return;
        }
        if (Changed == Track.Xp) {
            System.SetStatBase(STAT_OVERALL_XP, OverallXp(System));
            return;
        }
    }
}
