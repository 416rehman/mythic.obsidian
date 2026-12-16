#pragma once

#include "Abilities/Tasks/AbilityTask.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "MythicNpcStrikeAbility.generated.h"

UCLASS()
class MYTHIC_API UMythicNpcStrikeAbility final : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicNpcStrikeAbility();

private:
    friend class UMythicAbilityTask_NpcStrike;
    void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                         FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData *TriggerEventData) override;
    void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                    FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
    FGameplayEffectContextHandle MakeEffectContext(FGameplayAbilitySpecHandle Handle,
                                                   const FGameplayAbilityActorInfo *ActorInfo) const override;
    bool CanApplyDamageContainerTarget(const FGameplayAbilityTargetData &TargetData) const override;

    bool ResolveVictim(FMythicCombatCapsule& Capsule) const;
    bool Contact(const FAttackHitSample &Sample, const FAttackHitSample *Previous);
    void FinishStrike(bool bCancelled);

    FMythicStrikeTarget Target;
    TWeakObjectPtr<const UAttackFragment> Weapon;
    uint64 Lease = 0;
    float Reach = 0.f;
    bool bResolving = false;
};

UCLASS()
class UMythicAbilityTask_NpcStrike final : public UAbilityTask {
    GENERATED_BODY()

public:
    static void Start(UMythicNpcStrikeAbility &Strike, TConstArrayView<FAttackHitSample> Samples, float Duration);

private:
    void Activate() override;
    void Advance();
    void OnDestroy(bool bInOwnerFinished) override;

    TArray<FAttackHitSample, TInlineAllocator<4>> Contacts;
    int32 Next = 0;
    double Started = 0.;
    float Length = 0.f;
    uint64 Deadline = 0;
};
