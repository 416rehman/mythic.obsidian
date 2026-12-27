#pragma once

#include "Stats/MythicStat.h"

class UMythicCombatComponent;

/** How work turns into experience, and the experience of every track into one overall level. */
namespace MythicProficiencyLevels {
/** What an XP gain is multiplied by. The bonuses add up, and together they never turn a gain into a loss. */
MYTHIC_API float ComposeXpMultipliers(float ProficiencyXpBonus, float EnlightenBonus);
MYTHIC_API float ApplyWorldTierXpMultiplier(float ScaledXp, float WorldTierMultiplier);
/** XP a character really gains, with their bonuses and the world tier counted. */
MYTHIC_API float ScaleGain(const UMythicCombatComponent &System, float Xp);

/** Overall level. bFound is false when the stats behind it are not available. */
MYTHIC_API int32 GetLevel(const UMythicCombatComponent *System, bool &bFound);
MYTHIC_API int32 LevelFromXp(float CurrentXp, float MaxXp);
/** The level, how far into it the character is, and how wide it is, all in the units of CurrentXp. */
MYTHIC_API void GetLevelXpWindow(float CurrentXp, float MaxXp, int32 &OutLevel, float &OutIntoLevel, float &OutLevelSpan);

/** Work out overall XP again after a track's XP or its maximum changed. */
void Refresh(UMythicCombatComponent &System, const FMythicStat &Changed);
}
