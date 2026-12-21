
#pragma once

#include "CoreMinimal.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GameplayEffectExecutionCalculation.h"
#include "MythicDamageCalculation.generated.h"

struct FMythicHitIntent {
    bool bEnabled = false;
    bool bOverridden = false;
};

UCLASS()
class MYTHIC_API UMythicDamageCalculation : public UGameplayEffectExecutionCalculation {
    GENERATED_BODY()

public:
    UMythicDamageCalculation();
    static bool CanResolveSourceDirectly(const UAbilitySystemComponent &Source, const UGameplayEffect *Calculation);
    static bool TryResolveSource(UAbilitySystemComponent &Source, const FGameplayEffectSpecHandle &Calculation);
    static bool ResolveLiveSource(UAbilitySystemComponent &Source, struct FMythicGameplayEffectContext &Context,
                                  const FGameplayTagContainer &SpecSourceTags, const UGameplayEffect *Calculation);
    static void ResolveActionIntents(struct FMythicGameplayEffectContext &Context, const FGameplayTagContainer *TargetTags,
                                     TConstArrayView<struct FMythicStatusProc> Procs);
    static bool ResolveIntentTags(const MythicCombat::FHitRollKey &Key, TConstArrayView<struct FMythicStatusProc> Procs,
        const FGameplayTagContainer *Overrides, FGameplayTagContainer &Intents,
        TFunctionRef<float(const FGameplayEffectAttributeCaptureDefinition &)> Read);
    /** Critical chance comes first, followed by the status registry's on-hit order, including overridden rolls. */
    static bool ResolveCapturedIntents(const MythicCombat::FHitRollKey &Key, TConstArrayView<struct FMythicStatusProc> Procs,
                                       TConstArrayView<float> Chances, float SoftCap, TArrayView<FMythicHitIntent> Results);
    void CaptureActionAttributes(const UAbilitySystemComponent* ASC,struct FMythicAbilityActionSource& Out) const;
    bool IsSourceAttribute(const FGameplayAttribute& Attribute) const;

protected:
    virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters& ExecutionParams, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const override;

private:
    static void ResolveIntents(const FGameplayEffectCustomExecutionParameters &ExecutionParams,
                               const FGameplayTagContainer *TargetTags);
};
