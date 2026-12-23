
#pragma once

#include "CoreMinimal.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GameplayEffectExecutionCalculation.h"
#include "MythicDamageCalculation.generated.h"

class UMythicCombatComponent;

struct FMythicHitIntent {
    bool bEnabled = false;
    bool bOverridden = false;
};

UCLASS()
class MYTHIC_API UMythicDamageCalculation : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()

public:
    UMythicDamageCalculation();
    static void ResolveLiveSource(UMythicCombatComponent &Source, struct FMythicGameplayEffectContext &Context,
                                  const FGameplayTagContainer &SpecSourceTags);
    static void ResolveActionIntents(struct FMythicGameplayEffectContext &Context, const FGameplayTagContainer *TargetTags,
                                     TConstArrayView<struct FMythicStatusProc> Procs);
    static bool ResolveIntentTags(const MythicCombat::FHitRollKey &Key, TConstArrayView<struct FMythicStatusProc> Procs,
        const FGameplayTagContainer *Overrides, FGameplayTagContainer &Intents,
        TFunctionRef<float(const FGameplayEffectAttributeCaptureDefinition &)> Read);
    /** Critical chance comes first, followed by the status registry's on-hit order, including overridden rolls. */
    static bool ResolveCapturedIntents(const MythicCombat::FHitRollKey &Key, TConstArrayView<struct FMythicStatusProc> Procs,
                                       TConstArrayView<float> Chances, float SoftCap, TArrayView<FMythicHitIntent> Results);
    void CaptureActionAttributes(const UMythicCombatComponent* ASC,struct FMythicAbilityActionSource& Out) const;
    bool IsSourceAttribute(const FGameplayAttribute& Attribute) const;
};
