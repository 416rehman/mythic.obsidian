#pragma once

#include "GAS/Abilities/MythicGameplayAbility.h"
#include "TimerManager.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicCreatureStrikeAbility.generated.h"

UCLASS()
class UMythicCreatureStrikeAbility final : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicCreatureStrikeAbility();

private:
    virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                 FGameplayAbilityActivationInfo ActivationInfo,
                                 const FGameplayEventData *TriggerEventData) override;
    virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                            FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
    virtual FGameplayEffectContextHandle MakeEffectContext(FGameplayAbilitySpecHandle Handle,
                                                            const FGameplayAbilityActorInfo *ActorInfo) const override;
    virtual bool CanApplyDamageContainerTarget(const FGameplayAbilityTargetData &TargetData) const override;
    void Strike();
    void FinishStrike();

    FMythicEntityInstanceHandle Target;
    FMythicEntityInstanceHandle ResolvingTarget;
    FTimerHandle StrikeTimer;
};
