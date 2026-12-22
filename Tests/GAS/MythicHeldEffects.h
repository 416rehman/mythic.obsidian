#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GameplayEffect.h"

/** How many of an effect the player's Mass record holds. */
inline int32 CountHeldEffects(const UAbilitySystemComponent &System, const TSubclassOf<UGameplayEffect> &Effect) {
    int32 Count = 0;
    if (const auto Clock = FMythicVitalSchedule::ForStatus(System)) {
        Clock->VisitEffects(System, [&](const FMythicPlayerEffect &Held) { Count += Held.Definition == Effect.GetDefaultObject(); });
    }
    return Count;
}

inline int32 CountEngineEffects(const UAbilitySystemComponent &System, const TSubclassOf<UGameplayEffect> &Effect) {
    FGameplayEffectQuery Query;
    Query.EffectDefinition = Effect;
    return System.GetActiveEffects(Query).Num();
}
#endif
