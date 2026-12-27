#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicCombatComponent.h"
#include "MassAbilityProfile.h"

class UMythicLifeComponent;
class UMythicStatusEffectDefinition;

/** A bare test actor whose vitals live on Mass, as a possessed player's do. Statuses and buffs only run on such a body. */
struct FMythicTestBody {
    /** Gives an actor everything a player state carries to fight with, and makes the actor its own body. */
    static UMythicCombatComponent *Give(AActor &Actor);

    /** Moves the actor's current vitals to Mass. */
    static UMythicLifeComponent *Join(UMythicCombatComponent &System);

    /** A stat change that lasts until it is dropped, as a buff makes one. The body has to be on Mass. */
    static UE::MassAbilities::FEffectHandle ChangeStat(UMythicCombatComponent &System, const FMythicStat &Stat,
        float Amount, EMassAbilityOperation Op = EMassAbilityOperation::AddBase);

    static TArray<FMythicTimedStatus> FindStatuses(const UMythicCombatComponent &System, const UMythicStatusEffectDefinition &Status);
    /** Moves the world clock and settles every effect that was due. */
    static void Advance(const UWorld &World, double Seconds);
    /** Moves the clock to the end of the only stack of this status. False when it has none, or several. */
    static bool Expire(const UMythicCombatComponent &System, const UMythicStatusEffectDefinition &Status);
    static void ClearStatuses(UMythicCombatComponent &System);

    /** Damage of a fixed size that a player deals to themselves. Armor and shield do not reduce it. */
    static bool Hurt(UMythicCombatComponent &System, float Amount);

    /** Every stat a character has, in the order they are sent. */
    static TArray<FMythicStat> AllStats();
};
#endif
