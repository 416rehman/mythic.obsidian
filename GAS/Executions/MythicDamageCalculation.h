
#pragma once

#include "CoreMinimal.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Stats/MythicStat.h"

class UMythicCombatComponent;

struct FMythicHitIntent {
    bool bEnabled = false;
    bool bOverridden = false;
};

/** Decides on the attacker's side whether a hit is critical and which statuses it tries to cause. */
class MYTHIC_API FMythicDamageCalculation {
public:
    static void ResolveLiveSource(UMythicCombatComponent &Source, struct FMythicEffectContext &Context,
                                  const FGameplayTagContainer &SpecSourceTags);
    static void ResolveActionIntents(struct FMythicEffectContext &Context, const FGameplayTagContainer *TargetTags,
                                     TConstArrayView<struct FMythicStatusProc> Procs);
    static bool ResolveIntentTags(const MythicCombat::FHitRollKey &Key, TConstArrayView<struct FMythicStatusProc> Procs,
        const FGameplayTagContainer *Overrides, FGameplayTagContainer &Intents,
        TFunctionRef<float(const FMythicStat &)> Read);
    /** Critical chance comes first, followed by the status registry's on-hit order, including overridden rolls. */
    static bool ResolveCapturedIntents(const MythicCombat::FHitRollKey &Key, TConstArrayView<struct FMythicStatusProc> Procs,
                                       TConstArrayView<float> Chances, float SoftCap, TArrayView<FMythicHitIntent> Results);
};
