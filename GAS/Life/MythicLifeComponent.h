
#pragma once

#include "CoreMinimal.h"
#include "GAS/MythicEventData.h"
#include "Engine/EngineTypes.h"
#include "World/Survival/MythicSurvivalValues.h"
#include "MassAbilityResourceSample.h"
#include "MythicStatusMeter.h"
#include "GAS/MythicCombatComponent.h"
#include "Components/GameFrameworkComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicEffectContext.h"
#include "Rewards/LootReward.h"
#include "GAS/Life/MythicLifeState.h"
#include "World/Entity/MythicEntityId.h"
#include "GAS/Abilities/MythicAbilityWindowTypes.h"
#include "Player/MythicRegistryInterface.h"
#include "MythicLifeComponent.generated.h"

class UMythicCombatComponent;
class FMythicVitalSchedule;
struct FMythicPlayerValuesFragment;
class APawn;
class FMythicParticipant;
struct FMythicDeathRecord;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FMythicHealthChanged, float, New, float, Old,
                                                const FMythicEffectContextHandle&, ContextHandle);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnDeath, AActor*, DeadActor);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicResolvedDeathEvent, const FMythicDeathRecord &);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicNativeLifeEvent, AActor *);
enum class EMythicMovementGrace : uint8 { Began, Interrupted };
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMythicMovementGrace, EMythicMovementGrace);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMythicFallDepthSampled, float /*Metres*/);

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UMythicLifeComponent : public UGameFrameworkComponent {
    GENERATED_BODY()

public:
    UMythicLifeComponent(const FObjectInitializer &ObjectInitializer);

    // Returns the health component if one exists on the specified actor.
    UFUNCTION(BlueprintPure, Category = "Mythic|Health")
    static UMythicLifeComponent *FindHealthComponent(const AActor *Actor) {
        if (!Actor) {
            return nullptr;
        }
        if (const IMythicRegistryInterface *Reg = Cast<IMythicRegistryInterface>(Actor)) {
            return Reg->GetCachedLife();
        }
        return Actor->FindComponentByClass<UMythicLifeComponent>();
    }

    // Initialize the component using a combat component.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    void InitializeWithAbilitySystem(UMythicCombatComponent *InASC);

    // True once InitializeWithAbilitySystem has run. Used to avoid re-init on repeated InitializeASC calls.
    UFUNCTION(BlueprintPure, Category = "Mythic|Health")
    bool IsInitialized() const { return AbilitySystemComponent != nullptr; }

    // Uninitialize the component, clearing any references to the ability system.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    void UninitializeFromAbilitySystem();

    // Returns the current health value.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    float GetHealth() const;
    FMassAbilityResourceSample GetHealthSample() const;
    FMassAbilityResourceSample GetShieldSample() const;
    const FMythicSurvivalValues &GetSurvivalValues() const;
    bool AdjustNeeds(const FMythicNeedLevels &Change);
    bool CommitNeeds(const FMythicNeedLevels &Levels);
    bool ReceiveHealing(FMythicEventData &Event);
    bool TrySpendHealth(float Fraction, const UObject *Ability, bool bCommit);

    /** Accepted strikes against this life, used when grading its remains. */
    int32 GetStrikeCount() const { return StrikesTaken; }
    FMythicEntityId ResolveFallSource() const;
    void RememberGround(const FVector &Location);
    void HandleWorldBoundary(AActor &Body);
    void BindEntityIdentity(const FMythicEntityId &InEntityId, FMassEntityHandle InMassEntity = {});
    void SampleMovement(const FVector &Location, const FVector &Velocity, bool bFalling);
    void NotifyMovementModeChanged(bool bFalling, float WorldZ);
    FMythicEntityId GetBoundEntityId() const { return BoundEntityId; }
    FMythicEntityId GetEntityId() const;
    FMassEntityHandle GetMassEntity() const;
    const FMythicEntityLifeState &GetLifeState() const { return LifeState; }
    void RestoreLifeState(const FMythicEntityLifeState &InState, double WorldTime);

    // Returns the current maximum health value.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    float GetMaxHealth() const;

    // Returns the current health in the range [0.0, 1.0].
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    float GetHealthNormalized() const;

    /**
     * Republishes the GAS.State.Health.* tags for the owner's current health fraction. Authority only: the tags
     * replicate, so a client that recomputed them locally would fight the server's copy.
     */
    void RefreshHealthBands() const;

    UPROPERTY(BlueprintAssignable, Blueprintable)
    FMythicHealthChanged OnHealthChanged;

    // SERVER: broadcast once when the owner dies. NPCs bind this to return to pool / drop loot.
    UPROPERTY(BlueprintAssignable, Category = "Mythic|Health")
    FMythicOnDeath OnDeath;

    // SERVER: broadcast when a revivable owner enters / leaves the co-op downed state (cosmetics: down pose, revive
    // prompt, get-up montage). Same one-actor signature as OnDeath. Only fires when co-op down is enabled.
    UPROPERTY(BlueprintAssignable, Category = "Mythic|Health")
    FMythicOnDeath OnDowned;

    UPROPERTY(BlueprintAssignable, Category = "Mythic|Health")
    FMythicOnDeath OnRevived;

    // Native lifecycle channels keep authoritative C++ teardown independent
    // from Blueprint delegate serialization and component reinstancing.
    FMythicResolvedDeathEvent OnDeathResolved;
    FMythicNativeLifeEvent OnDeathNative;
    FMythicNativeLifeEvent OnDownedNative;
    FMythicNativeLifeEvent OnRevivedNative;

    // Blueprint hook for death cosmetics (ragdoll, montage, VFX). Runs on the server; cosmetics should be driven
    // off the replicated GAS.State.Dead tag on clients.
    UFUNCTION(BlueprintImplementableEvent, Category = "Mythic|Health")
    void BP_OnDeath();

    /** Combat proficiency XP the killer earns when this character dies. Raising it speeds up combat levels. Zero pays nothing. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|Health")
    float XPReward = 0.0f;

    /** Distance in centimetres from the victim within which other players also earn the full XP Reward. Raising it credits partners who stand farther away. Zero credits only the killer. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|Health")
    float SharedKillCreditRange = 0.0f;

    /** Loot tables rolled when a player kills this character. The items drop where it died, with rarity chosen for the killer's level. Empty drops nothing. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|Health")
    FLootTableOverride LootDrop;

    // SERVER: re-enable the movement + collision that StartDeath disabled, so a revived owner can move
    // again. Mirror of StartDeath's disable (kept colocated as the single source of truth).
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    void RestoreAfterDeath();

    static bool IsEligibleForSharedKillCredit(bool bIsKiller, float DistSqToVictim, float RangeSq);

    static bool IsKillCreditedToOther(const AActor *Victim, const AActor *Killer, const APawn *KillerPawn);

    // True while the owner is in the co-op downed state (incapacitated, bleeding out, revivable).
    UFUNCTION(BlueprintPure, Category = "Mythic|Health")
    bool IsDowned() const { return LifeState.IsDowned(); }

    bool HasNearbyRescuer() const;
    float GetBleedOutRemaining(double WorldTime) const;
    float GetBleedOutFraction(double WorldTime) const;
    FSimpleMulticastDelegate OnLifePhaseChanged;

    UFUNCTION(Server, Reliable)
    void ServerStartGivingIn(double ObservedDeadline);
    UFUNCTION(Server, Reliable)
    void ServerFinishGivingIn(double ObservedDeadline, bool bCompleted);

    // True once the owner has latched the dead state (GAS.State.Dead). Distinct from downed: a dead pawn is NOT revivable.
    UFUNCTION(BlueprintPure, Category = "Mythic|Health")
    bool IsDead() const;

    // SERVER: revive a downed owner — clears the bleed-out timer + downed tag, restores movement, and heals to the
    // configured ReviveHealthFraction (which clears the out-of-health latch). No-op if not downed / off authority.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    void ServerReviveFromDowned();

    /** Sets the fraction of maximum health and lets a revived character take damage again. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Mythic|Health")
    void ServerSetHealthFraction(float Fraction);

    // Centimetres of ground travel since the owner was last still. Server-side; a client reads GAS.State.Moving.
    UFUNCTION(BlueprintPure, Category = "Mythic|Movement")
    float GetDistanceSinceStill() const { return DistanceSinceStill; }

    // Seconds the owner has been under the moving threshold. 0 while moving. Server-side.
    UFUNCTION(BlueprintPure, Category = "Mythic|Movement")
    float GetSecondsStill() const { return SecondsStill; }

    // Metres dropped from the top of the current fall. Read live, so a landing listener sees the whole drop while
    // the movement mode is still Falling; 0 once the owner is back on the ground. Server-side.
    UFUNCTION(BlueprintPure, Category = "Mythic|Movement")
    float GetFallDepthMetres() const;

    // SERVER: credits travel a rune earned another way (a dash, a threaded evade) to the odometer and raises
    // GAS.Event.Moved with it, so distance listeners see it as ordinary ground covered.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Mythic|Movement")
    void AddDistanceSinceStill(float Centimetres);

    // The moving tag stays set during a short stop. Listeners still need to start and cancel their own timers.
    FOnMythicMovementGrace OnMovementGrace;

    // SERVER: every sample while the owner is falling, carrying GetFallDepthMetres.
    FOnMythicFallDepthSampled OnFallDepthSampled;

    /** Proficiency XP a teammate earns for reviving this character. Raising it makes helping pay more. Zero pays nothing. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|Health")
    float ReviveXPReward = 0.0f;

    /** Proficiency that receives Revive XP Reward. Choose one to make reviving count as its own skill. Empty adds the XP to combat. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|Health")
    TObjectPtr<class UProficiencyDefinition> ReviveRewardProficiency = nullptr;

    bool ServerBeginReviveHold(const FMythicParticipant &Reviver, FSimpleDelegate OnInterrupted);
    bool ServerPerformRevive(const FMythicParticipant &Reviver);
    void CancelReviveHold(const UObject *Holder);

    static float ComputeReviveReward(bool bReviverIsEligiblePlayer, float ConfiguredReward);

    UFUNCTION(BlueprintPure, Category = "Mythic|Health")
    float GetReviveProgress01() const;

    static float ComputeReviveProgressAfterTick(float CurrentSeconds, float DeltaSeconds, float ChannelSeconds);
    static bool IsReviveComplete(float ProgressSeconds, float ChannelSeconds);
    static bool ShouldContinueReviveChannel(bool bTargetDowned, bool bReviverValid, bool bReviverDowned, bool bReviverInRange);

    static bool ShouldInterruptReviveOnDamage(float ReviverHealthNow, float ReviverHealthAtLastTick);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    /** Share of normal walking speed left while this character is slowed, from 0 to 1. Lowering it makes slows stronger. It stacks with Haste Multiplier. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|CrowdControl", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SlowMultiplier = 0.5f;

    /** Multiple of normal walking speed while this character is hasted, 1 or more. Raising it makes haste stronger. It stacks with Slow Multiplier. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|CrowdControl", meta = (ClampMin = "1.0"))
    float HasteMultiplier = 1.5f;

    float MovementScale(float Multiplier, float Slow, bool bHasted, bool bSprinting) const;

    float ReadEncounterStrain(double Now) const;
    void AddEncounterStrain(float Amount, double Now);

    // Fast travel, mounts and the HUD share one replicated state. Only another hit refreshes the deadline.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat")
    void MarkInCombat();

    // SERVER: drop out of combat immediately, whatever the timer says (death, respawn, pool recycle).
    UFUNCTION(BlueprintCallable, Category = "Mythic|Combat")
    void ClearInCombat();

    /** Seconds one hit keeps this character in combat, which blocks fast travel and mounts. Raising it survives longer pauses in a fight. Lowering it frees people sooner after they walk away. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mythic|Combat", meta = (ClampMin = "0.0"))
    float CombatTagDuration = 8.0f;

    UFUNCTION(BlueprintPure, Category = "Mythic|Health")
    float GetCurrentStamina() const;
    FMassAbilityResourceSample GetStaminaSample() const;

    // A listener can start another skill. It must see both prices and the new cooldown.
    class FScopedSkillPayment {
        friend class UMythicLifeComponent;
        UMythicLifeComponent &Life;
        FScopedSkillPayment *Outer;
        FMassAbilityResourceSample StaminaBefore;
        FMassAbilityResourceSample HealthBefore;
        TOptional<FMythicEventData> HealthEvent;
        float PaidFrom = 0.f;
        float HealthLost = 0.f;
    public:
        explicit FScopedSkillPayment(UMythicLifeComponent &Owner);
        ~FScopedSkillPayment();
        FScopedSkillPayment(const FScopedSkillPayment &) = delete;
    };

    // SERVER: attempt to spend stamina (StaminaCostReduction is applied). Returns false (and spends nothing) if
    // the owner does not have enough stamina. Abilities / sprint / dodge call this to gate actions.
    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    bool TrySpendStamina(float Cost);
    // Add each charge to the action's total before changes to stamina can trigger another action.
    bool PayStamina(float Cost, float &TotalPaid);
    bool AdjustStamina(float Delta);

    UFUNCTION(BlueprintCallable, Category = "Mythic|Health")
    bool CanSpendStamina(float Cost) const;
    double SecondsUntilStaminaCostChanges(float Cost) const;

    static float EffectiveCooldownReduction(const UMythicCombatComponent *System);

    static float ComputeRegenTarget(float Cur, float Max, float Rate, float DeltaSeconds);

    static float ComputeStaminaAfterSprintTick(float Cur, float DrainPerSecond, float DeltaSeconds);

    static bool ShouldRecoverFromExhaustion(float CurrentStamina, float MaxStamina, float RecoverFraction);

protected:
    virtual void OnUnregister() override;
    void ClearGameplayTags() const;

    void HandleCrowdControlTagChanged(const FGameplayTag Tag, int32 NewCount);

    void HandleStatChanged(const FMythicStat &Stat, float Before, float After);

    void ReevaluateCrowdControl();

    void RecoverFromStrike(float Amount);
    void ResolveLethalDamage(AActor *Killer);
    friend struct FMythicDeathRecord;
    friend struct FMythicCondition;
    void StartDeath(AActor *Killer);
    void CommitDeathState(AActor *Owner);
    void FinishDeath(AActor *Owner, AActor *Killer, UMythicCombatComponent *ASC);
    FGameplayTag LethalOrigin;
    FGameplayTag LethalStatus;
    FMythicEntityId LethalSource;
    FGameplayTagContainer LethalCauseTags;

    void EnterDownedState(AActor *Killer);
    void LeaveDownedState();
    void FinishDownedDeath();

    bool IsOwnerRevivablePlayer() const;

    friend class UMythicCombatComponent;
    void SetSprintExhausted(bool bExhausted);

    friend class UMythicPlayerRegistrySubsystem;
    friend class FMythicVitalSchedule;
    friend class FMythicDamageApplication;
    void CancelVitalEffects(bool bIncludeStatuses = true);
    FMythicStrainSample DetachedStrain;
    FMythicStrainSample &EditStrain();
    FMassEntityHandle PlayerValuesEntity;
    FMythicPlayerValuesFragment *FindPlayerValues() const;
    void SetPlayerStats(FMythicPlayerValuesFragment *Values);
    /** Put back what the character kept, once its new body is on Mass. */
    void ResumeEffects();
    bool CommitHealth(float Value, const FMythicEffectContextHandle &Context = {});
    void PublishHealth(const FMassAbilityResourceSample &Sample, const FMythicEffectContextHandle &Context = {});
    void NotifyHealth(const FMassAbilityResourceSample &Previous, const FMythicEffectContextHandle &Context);
    void RefreshHealthBands(float Current) const;

    UPROPERTY(ReplicatedUsing=OnRep_HealthSample)
    FMassAbilityResourceSample HealthSample;

    UFUNCTION()
    void OnRep_HealthSample(const FMassAbilityResourceSample &Previous);

    friend class UMythicCombatComponent;
    bool CommitShield(float Value, const FMythicEffectContextHandle &Context = {});
    void PublishShield(const FMassAbilityResourceSample &Sample, const FMythicEffectContextHandle &Context = {});

    UPROPERTY(ReplicatedUsing=OnRep_OwnerVitals)
    FMassAbilityResourceSample Shield;

    const FMythicStatusMeters &GetStatusMeters() const;
    void PublishMeters(const FMythicStatusMeters &Sample);

    UPROPERTY(ReplicatedUsing=OnRep_Meters)
    FMythicStatusMeters Meters;

    UFUNCTION()
    void OnRep_Meters();

    void BindMovementTags(bool bBind);

    void PublishSurvival(const FMythicSurvivalValues &Sample);
    UPROPERTY(ReplicatedUsing=OnRep_OwnerVitals)
    FMythicSurvivalValues Survival;

    FScopedSkillPayment *SkillPayment = nullptr;
    bool CommitStamina(float Value);
    void PublishStamina(const FMassAbilityResourceSample &Sample);

    // Also holds the joining player's balance until the grid registers the new body.
    UPROPERTY(ReplicatedUsing=OnRep_OwnerVitals)
    FMassAbilityResourceSample Stamina;

    UFUNCTION()
    void OnRep_OwnerVitals();

    void ScheduleBleedOut();
    void CancelGivingIn();
    void CompleteGivingIn(double Deadline);
    void HandleBleedOutDeadline();
    void HandleMovementSampleDeadline();
    void SyncLifeState();
    AActor *ResolveDownedKiller() const;

    void StartMovementSampling();
    void SampleMovement();
    void RaiseMovedEvent(float Centimetres) const;
    void ResetMovementSampling();
    void LatchFallState(bool bFalling, float Z);
    uint64 MovementSampleDeadlineHandle = 0;
    FVector LastSampledLocation = FVector::ZeroVector;
    bool bHasSampledLocation = false;
    bool bMovingTagActive = false;
    bool bStillBeganRaised = false;
    float DistanceSinceStill = 0.0f;
    float SecondsStill = 0.0f;
    bool bFallTracked = false;
    float FallStartZ = 0.0f;

protected:
    UPROPERTY()
    TObjectPtr<UMythicCombatComponent> AbilitySystemComponent;

    float BaseWalkSpeed = 0.0f;

    uint64 CombatTagDeadlineHandle = 0;
    uint64 BleedOutDeadlineHandle = 0;
    TOptional<double> GiveInStartedAt;
    uint64 GiveInHandle = 0;
    uint64 ReviveChannelCadenceHandle = 0;
    FSimpleDelegate InterruptHold;
    TOptional<double> HoldStartedAt;
    TWeakObjectPtr<UMythicLifeComponent> ReviverLife;
    int32 StrikesAtStart = 0;

    FMythicEntityId BoundEntityId;
    FMassEntityHandle BoundMassEntity;
    FMythicEntityLifeState LifeState;

    /** Sent to everyone nearby, so their aim skips a player who is down or dead. */
    UPROPERTY(ReplicatedUsing=OnRep_LifePhase)
    EMythicLifePhase LifePhase = EMythicLifePhase::Alive;

    UFUNCTION()
    void OnRep_LifePhase();

    /** Only the fallen player needs their exact deadline. */
    UPROPERTY(ReplicatedUsing=OnRep_RescueDeadline)
    double RescueDeadline = 0.;

    UFUNCTION()
    void OnRep_RescueDeadline();

    TWeakObjectPtr<AActor> DownedKillerActor;

#if WITH_AUTOMATION_WORKER
    friend struct FMythicTestBody;
    friend class FMythicViolenceDamageTest;
    friend class FMythicClientBoundedAttributeTest;
#endif
    void ResetKillContextCapture();
    void CaptureLethalKillContext(const FMythicDamageInput *Input, float DamageMagnitude, float OldValue);
    int32 StrikesTaken = 0;
    MythicCombat::FStrikeReceipt LastStrike;
    TOptional<FVector> LastGround;
    bool bResolvingBoundary = false;
    bool bLethalCritical = false;
    void ResetLethalCause();
    float LethalOverkillFraction = 0.0f;

    UPROPERTY(Replicated)
    float ReviveProgressSeconds = 0.0f;
    void ClearReviveChannel();
    const class UMythicContextActionDefinition *GetReviveAction() const;
    bool BeginRescue(const FMythicParticipant &Reviver);
    bool InReviveRange(const FMythicParticipant &Reviver) const;
    void ReviveChannelTick();
    void ThankReviver(const FMythicEntityId &ReviverId);
    void CancelReviveChannel();
};
