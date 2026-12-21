#pragma once

#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "MythicGA_Triggered.generated.h"

UCLASS()
class MYTHIC_API UMythicGA_Triggered : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicGA_Triggered(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    TArray<FMythicTriggerSpec> Triggers;

    virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                 const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData *TriggerEventData) override;

    virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                            const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;

    // True when the clause would do something. A clause with neither a status nor an effect is inert.
    static bool HasPayload(const FMythicTriggerSpec &Spec);

    // Whether a clause's gate is open. Pure, so every world and health combination is testable without a world.
    static bool PassesCondition(const FMythicTriggerCondition &Condition, const FGameplayTagContainer &WorldTags,
                                const FGameplayTagContainer &EventTags, const FGameplayTagContainer &SourceTags,
                                const FGameplayTagContainer &TargetTags, float SourceHealthFraction,
                                float TargetHealthFraction);

    // Health as a 0..1 fraction. Returns 1 for anything with no health, so a "below half" gate stays shut on it.
    static float GetHealthFraction(const AActor *Actor);

    // Which arc of the other party the owner is standing in. Any when either vector is degenerate.
    static EMythicTriggerFacing ResolveFacing(const FVector &OtherForward, const FVector &OtherToOwner, float Threshold);

    // Whether a resolved arc satisfies what a clause asked for.
    static bool PassesFacing(EMythicTriggerFacing Required, EMythicTriggerFacing Actual);

    // The target's resistance to a status, read from the attribute the status definition names. 0 when unknown.
    static float GetStatusResistance(const AActor *Target, const FGameplayTag &StatusType);

protected:
    // Applies the clause's effect to the resolved target, with its rolled magnitude set by caller.
    bool ApplyClauseEffect(const FMythicTriggerSpec &Spec, AActor *Target, const FGameplayEffectContextHandle &Context) const;

    // Payload-bound args follow the delegate's own, so EventTag comes second.
    void HandleTriggerEvent(const FGameplayEventData *Payload, FGameplayTag EventTag);

private:
    friend struct FMythicTriggerState;
    TMap<FGameplayTag, FDelegateHandle> BoundEvents;

    TSharedPtr<struct FMythicTriggerState> TriggerState;
};
