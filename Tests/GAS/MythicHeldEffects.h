#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Effects/MythicEffect.h"

/** How many of an effect the player's Mass record holds. */
inline int32 CountHeldEffects(const UMythicCombatComponent &System, const TSubclassOf<UMythicEffect> &Effect) {
    int32 Count = 0;
    if (const auto Clock = FMythicVitalSchedule::ForStatus(System)) {
        Clock->VisitEffects(System, [&](const FMythicPlayerEffect &Held) { Count += Held.Definition == Effect.GetDefaultObject(); });
    }
    return Count;
}
#endif
