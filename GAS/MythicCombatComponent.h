#pragma once
#include "MythicAbilityTagRelationshipMapping.h"
#include "MassAbilityResourceSample.h"
#include "MassAbilities/Participant.h"
#include "MassAbilities/Timeline.h"
#include "Templates/PimplPtr.h"
#include "Misc/Timespan.h"
#include "Abilities/MythicAbilityWindowTypes.h"
#include "Combat/MythicCombatPresentationProjection.h"
#include "Components/ActorComponent.h"
#include "Cues/MythicAbilityPoseRemnant.h"
#include "Cues/MythicHeldCue.h"
#include "GAS/Life/MythicStatusMeter.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/MythicEffectContext.h"
#include "World/Survival/MythicSurvivalValues.h"
#include "MythicCombatComponent.generated.h"

namespace MythicMassCombat { class FShieldGrants; }
class AGameStateBase;
class UMythicInventoryComponent;
class UNiagaraComponent;
class UTalentFragment;
class UWorld;

DECLARE_MULTICAST_DELEGATE_ThreeParams(FMythicOwnedShieldAbsorbed, FGuid, float, const FMythicEffectContextHandle&);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicOwnedShieldRemoved, FGuid);
class UMythicEventComponent;
class UMythicLifeComponent;
class UMythicStatusEffectDefinition;
class UMythicTagComponent;
struct FMythicAbilityDamageResult;
struct FMythicAttributeBreakdown;
struct FMythicCombatStats;
struct FMythicDamageInput;
struct FMythicEffectSpec;
struct FMythicEquippedAffixes;
struct FMythicEventData;
struct FMythicMassContact;
struct FMythicMassDamageSource;
struct FMythicPermanentStat;
struct FMythicPlayerValuesFragment;
struct FMythicStatRule;
struct FMythicStatusSpill;
struct FMythicStrikeTarget;
struct FMythicEntityId;
struct FMythicRecovery;
struct FMythicTerminalKill;
namespace MythicMassCombat { struct FReceipt; }
namespace UE::MassAbilities { class FStatSnapshot; }

/** A balance that fills or drains by itself. */
enum class EMythicVital : uint8 { Health, Shield, Stamina, Nourishment, Hydration, Count };

UENUM(BlueprintType)
enum class EMythicLethalOutcome : uint8 {
    Survive,
    EnterDownState,
    Die
};

/** A stat that just changed. */
struct FMythicStatChange {
    FMythicStat Stat;
    float OldValue = 0.f;
    float NewValue = 0.f;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FMythicStatWritten, const FMythicStatChange &);
DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicHealthSampleChanged, float /* Before */, float /* After */);

struct FMythicMovementStart {
    UObject *Skill;
    FVector Origin;
    float StaminaPaid;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FMythicMovementStarted, const FMythicMovementStart &);
DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicAbilityMovement, UObject *, const FVector&);

/**
 * What a player fights with: their stats, health, stamina and shields, and the effects and cues on them. It lives on the
 * player state, so it outlasts each body. The server works everything out and shares the numbers with the player's row on Mass.
 */
UCLASS(BlueprintType)
class MYTHIC_API UMythicCombatComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicCombatComponent();

    /**
     * The combat component of a player, given their body, controller or player state. Empty for everything else, such as an
     * NPC, whose combat numbers live on Mass.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat", meta = (DisplayName = "Get Combat Component", DefaultToSelf = "Actor"))
    static UMythicCombatComponent *Find(const AActor *Actor);

    /** The body the player controls now, or the owner itself before they have one. */
    AActor *GetAvatarActor() const { return Avatar.Get(); }
    /** Put the player in this body. Call it again when the same body gains a controller. */
    void SetAvatar(AActor *Next);
    bool IsOwnerActorAuthoritative() const { return GetOwner() && GetOwner()->HasAuthority(); }
    /** A context that names this character as the source and its body as the cause. */
    FMythicEffectContextHandle MakeEffectContext() const;

    /** False only for a name that no stat definition describes. */
    bool HasStat(const FMythicStat &Stat) const;
    /** The stat with every bonus counted. The server and the player who owns it read the same number. Elsewhere it is the starting value. */
    float GetStat(const FMythicStat &Stat) const;
    /** With rewards and gear, before anything temporary. */
    float GetStatBase(const FMythicStat &Stat) const;
    /** Write a stat's base on the server. Limits, derived stats and everyone who reads the stat follow at once. */
    void SetStatBase(const FMythicStat &Stat, float Value);
    /** Keep the returned rule for a cast. Capture it again for each live contact. Null when the stat has no valid value. */
    TSharedPtr<const UE::MassAbilities::FStatSnapshot> CaptureStat(const FMythicStat &Stat) const;
    /** The stat for one action and target, with their conditional bonuses. Base replaces the stored one when it is given. */
    bool ReadStat(const FMythicStat &Stat, const FGameplayTagContainer &Source, const FGameplayTagContainer &Target,
        float &Out, const float *Base = nullptr) const;
    /** Hears every write of this stat on the server. */
    FMythicStatWritten &OnStatChanged(const FMythicStat &Stat) { return StatListeners.FindOrAdd(Stat); }

    /** The server's record of every stat. Null on a client. */
    TSharedPtr<const FMythicCombatStats> GetStats() const { return Stats; }
    /** Set the starting values and derived stats these effects describe. An entry that cannot run is logged and skipped. */
    void SetStartingStats(TConstArrayView<TSubclassOf<UMythicEffect>> Effects);
    /** Change what the character has before rewards and gear. A stat that a reward controls stays as it was. */
    void SetOwnStat(const FMythicStat &Stat, float Value) { SetStatBase(Stat, Value); }
    /** Replace every reward and worn roll at once. An error leaves the old ones in place. */
    bool SetPermanentStats(TArray<FMythicPermanentStat> &&Rows, FString &Error);
    /** Actions choose conditional bonuses from this gear, and refuse to start while it is not ready. */
    void SetWornGear(const TSharedPtr<const FMythicEquippedAffixes> &Gear);
    void StartVitalRates(UMythicLifeComponent &Owner);
    void StopVitalRates(const UMythicLifeComponent &Owner);
    void SetSprintMovement(bool bMoving);
    bool HasActiveVitalRates() const;
    bool IsConditionTransitionActive() const { return bApplyingCondition || bChangingSurvival || bCommittingVitals; }
    FSimpleMulticastDelegate OnVitalRateChanged;
    /** Play a cue until ReleaseCue, once for each activation. Players who arrive later see it too. Returns the id to release. */
    int32 HoldCue(FGameplayTag Tag, const FMythicCueParameters &Parameters, FGuid ActivationId);
    bool ReleaseCue(int32 ReplicationId);
    FGuid GrantOwnedShield(const AActor *Source, FGuid ActivationId, FName LocalKey, float Amount, float Duration);
    bool RemoveOwnedShield(FGuid Handle);
    float GetOwnedShieldRemaining(FGuid Handle) const;
    float GetTotalOwnedShield() const;
    void PublishOwnedShieldDamage(const FMythicEffectContextHandle& Context);
    FMythicOwnedShieldAbsorbed OnOwnedShieldAbsorbed;
    FMythicOwnedShieldRemoved OnOwnedShieldRemoved;

    /** Only fragments currently granting powers take part in damage and kill callbacks. */
    TConstArrayView<TWeakObjectPtr<UTalentFragment>> GetWornTalents() const { return WornTalents; }
    FMythicMovementStarted OnAbilityMovementStarted;
    FMythicAbilityMovement OnAbilityMovementEnded;
    bool HasDueCondition(double Now) const {
        return (VitalDeadlineHandle && VitalDeadline <= Now) || HasDueEffect(Now);
    }
    void SettleDueCondition();
    bool IsStatusPulseDue() const;
    bool ExecuteDueStatusPulses();
    /** Local projection invalidation after avatar, grant/removal or input suppression changes. No replicated loadout. */
    FSimpleMulticastDelegate OnAbilityProjectionChanged;
    bool CanAcceptAbilityInput() const;
    UPROPERTY()
    TObjectPtr<UMythicAbilityTagRelationshipMapping> AbilityTagRelationshipMapping;

    virtual void InitializeComponent() override;
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    void SetTagRelationshipMapping(UMythicAbilityTagRelationshipMapping *NewMapping);

    /**
     * Reads how a stat reaches its live value: base, every active modifier, then its limits.
     * False when no stat definition describes it.
     */
    bool ReadAttribute(const FMythicStat &Stat, FMythicAttributeBreakdown &OutBreakdown);

    /** Returns the cached authority combat pressure snapshot, refreshing only when combat-relevant inputs change. */
    FMythicCombatPressureSnapshot GetCachedAuthorityPressureSnapshot(
        const UObject *WorldContext, const AActor *Actor) const;

    /** Returns cached effective pressure derived from the cached authority pressure snapshot. */
    double GetCachedEffectivePressure(const UObject *WorldContext, const AActor *Actor) const;

    /** Invalidates the cached authority pressure snapshot and effective pressure. */
    void InvalidatePressureSnapshot() const;

#if WITH_DEV_AUTOMATION_TESTS
    /** Automation-only cache state inspection helper for pressure snapshot invalidation tests. */
    bool IsPressureSnapshotCacheValid() const { return CachedPressureSnapshot.bValid; }
#endif

    /** Reads every attribute with a modifier, a clamp, or a base nothing explains, from one pass over the effects. */
    void ReadModifiedAttributes(TArray<FMythicAttributeBreakdown> &OutBreakdowns);

    void SetAbilityInputSuppressed(bool bSuppressed);

    void ClearAbilityInput();

    /** Play a cue once on this character for every player nearby. Server only. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Cue", meta = (DisplayName = "Play Cue"))
    void ExecuteCue(FGameplayTag CueTag, const FMythicCueParameters &CueParams);

    /** Native authority-only cosmetic publication; ordered create/cancel for a finite pose lease. */
    void PublishAbilityPoseRemnant(const FMythicAbilityPoseRemnantEvent& Event,bool bCancel);

    /** Play a cue once for the player who owns this character. Partners never see or hear it. Server only. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Cue", meta = (DisplayName = "Play Cue For Owner"))
    void ExecuteCueForOwner(FGameplayTag CueTag, const FMythicCueParameters &CueParams);

    /** What this character can lose in a fight. Amounts are in points and samples run on the world clock. */
    float GetHealth() const;
    FMassAbilityResourceSample GetHealthSample() const;
    mutable FMythicHealthSampleChanged OnHealthSampleChanged;
    FMassAbilityResourceSample GetShieldSample() const;
    float GetShield() const;

    /** Nourishment, hydration, warmth and wetness now, in points. */
    FMythicNeedLevels GetLevels() const;
    float GetNourishment() const { return GetLevels().Nourishment; }
    float GetHydration() const { return GetLevels().Hydration; }
    /** 0 is full and 1 is starving. */
    float GetHunger() const;
    float GetThirst() const;
    using FLevel = float FMythicNeedLevels::*;
    /** The need whose maximum this stat is. Null for every other stat. */
    static FLevel FindBalance(const FMythicStat &Capacity);
    /** Food, water, warmth or wetness, their capacities or how fast they fall. */
    static bool IsNeed(const FMythicStat &Stat);

    /** True once health reached zero on the server. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat")
    bool IsDead() const { return bOutOfHealth; }
    void ResetForRespawn();
    /** A restore or revive can return health outside normal hit settlement. */
    void RefreshOutOfHealthLatch();
    /**
     * Honours GAS.Pipeline.Death.Handled after a PreDeath event on the server. When a listener claimed the death this
     * leaves health at 1 or more and returns true. The tag is used up here, so a claim never saves the next death too.
     */
    bool ConsumeDeathHandled();
    void ReceiveHealing(FMythicEventData &Event);
    void ReceiveDamage(const FMythicDamageInput &Input, float RawDamage);

    /** Tags describing the hit itself, beyond the source's own. */
    static void AppendHitTags(const FMythicEffectContextHandle &Context, FGameplayTagContainer &OutTags);
    static void ReportMassPulse(AActor &Source, const FMythicStrikeTarget &Target,
        const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill &Pulse);
    static FMythicAbilityDamageResult ReportMassHit(UMythicCombatComponent &Source, const FMythicEffectContextHandle &Origin,
        const FMythicMassDamageSource *Direct, const FMythicMassContact &Contact, const MythicMassCombat::FReceipt &Receipt,
        const FMythicStatusSpill *Pulse = nullptr);
    static bool ComputeOutOfHealthLatch(float NewHealth);
    /** Returns the finite, positive health amount actually removed after clamping. */
    static float ResolveAppliedHealthDamage(float OldHealth, float NewHealth);
    /** Returns the finite, positive shield amount actually absorbed without rounding it for transport. */
    static float ResolveAppliedShieldDamage(float RawShieldAbsorbed);
    /** True only when the server settled a finite, positive amount. */
    static bool ShouldEmitResolvedCombatText(float ResolvedMagnitude, bool bAuthoritative);
    /** The attacker sees an outgoing copy only when somebody else took the damage. */
    static bool ShouldRouteResolvedCombatTextToSource(bool bHasSourceViewer, bool bSourceIsTargetViewer);
    static bool ShouldRouteResolvedCombatTextToTarget(bool bHasTargetViewer);
    /** The status behind a pulse. Null for direct damage and for a pulse that no status caused. */
    static const UMythicStatusEffectDefinition *ResolvePeriodicStatusDefinition(const FMythicEffectContextHandle &Context);
    static EMythicLethalOutcome ResolveLethalOutcome(bool bWouldBeLethal, bool bCoopDownStateEnabled, bool bAlreadyDowned, bool bRevivablePawn);

    /** Status points collected now, which fall while no new hit adds to them. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat")
    float ReadBuildup(EMythicStatusMeter Meter) const;
    void ReceiveBuildup(EMythicStatusMeter Meter, float Amount, const FMythicEffectContextHandle &Handle);
    void ReceiveBuildups(TConstArrayView<FMythicBuildup> Gains, const FMythicEffectContextHandle &Handle);
    const FMythicStatusMeters *GetMeters() const;
    void ClearBuildups();
    void ResetCcAndBuildupState();
    mutable FSimpleMulticastDelegate OnBuildupChanged;
    static float ComputeBuildupAfterDecay(float Cur, float DecayPerSecond, float DeltaSeconds);
    /**
     * Points needed before a status lands, less what the attacker's build takes off. The defender's resistance is left out:
     * it already lowers the chance of every proc, so counting it here would pay one stat twice.
     */
    static float ComputeBuildupThreshold(float ThresholdReduction);
    bool TryAdmitHardCrowdControl(FGameplayTag Status);

#if WITH_DEV_AUTOMATION_TESTS
    static void SeedHealth(UMythicCombatComponent &System, float Value);
    static void SeedShield(UMythicCombatComponent &System, float Value, const FMythicEffectContextHandle &Context = {});
#endif

private:
    friend class UTalentFragment;
    TArray<TWeakObjectPtr<UTalentFragment>, TInlineAllocator<4>> WornTalents;

    UFUNCTION(Client, Unreliable)
    void ClientPlayCue(FGameplayTag Cue, const FMythicCueParameters &Parameters);
    UFUNCTION(NetMulticast, Unreliable)
    void MulticastPlayCue(FGameplayTag Cue, const FMythicCueParameters &Parameters);
    UFUNCTION()
    void OnRep_Avatar();
    void BindAvatar();

    UPROPERTY(Transient, ReplicatedUsing = OnRep_Avatar)
    TWeakObjectPtr<AActor> Avatar;

    /** Cues that run until the action behind them ends. A player who arrives later sees them too. */
    UPROPERTY(Transient, Replicated)
    FMythicHeldCues HeldCues;

    TMap<FMythicStat, FMythicStatWritten> StatListeners;
    /** A maximum is being applied to the stats below it. */
    bool bApplyingLimits = false;

    /** The body these balances live on. Null between bodies. */
    TWeakObjectPtr<UMythicLifeComponent> BoundLife;
    void SetHealth(float Value, const FMythicEffectContextHandle &Context = {});
    void SettleDamage(FMythicEventData &Event, float HealthBeforeDamage, float DamageDone, float AppliedHealthDamage,
        const FMythicDamageInput *Input);
    static void DispatchHit(UMythicCombatComponent &Source, const FMythicTerminalKill *Kill, TFunctionRef<FMythicEventData *()> MakeEvent);
    bool bOutOfHealth = false;
    bool bInDeathPreHook = false;

    bool ProjectShieldCapacity(float Extra, float &Out) const;
    bool SetShield(float Value, const FMythicEffectContextHandle &Context = {});
    bool ApplyShieldChange(float Before, float After, const FMythicEffectContextHandle &Context);
    void PublishMeters(const FMythicStatusMeters &Meters);
    bool bBreakingPoise = false;

    void CaptureControl(FMythicRecovery &Recovery, double Now) const;
    void RestoreControl(const FMythicRecovery &Recovery, double Now);
    void GrantControlImmunity(double Seconds);
    TMap<FGameplayTag, FMythicCcTrackState> CcHardTrackStates;
    UE::MassAbilities::FEffectHandle ControlImmunity;

    /** Needs keep their level between two bodies. */
    TOptional<FMythicNeedLevels> PausedLevels;
#if WITH_DEV_AUTOMATION_TESTS
    TOptional<float> UnboundTestHealth;
    float UnboundTestShield = 0.f;
    FMythicStatusMeters UnboundTestMeters;
#endif

    friend class UMythicLifeComponent;
    friend class UMythicTagComponent;
    friend class UMythicEventComponent;
    struct FVitalGauge {
        FMassAbilityResourceSample Balance;
        float Rate = 0.f;
        bool bSet = false;

        FVitalGauge() = default;
        FVitalGauge(FMassAbilityResourceSample Sample, float NewRate) : Balance(Sample), Rate(NewRate), bSet(true) {}
    };
    TWeakObjectPtr<UMythicLifeComponent> VitalOwner;
    TSharedPtr<FMythicCombatStats> Stats;
    UPROPERTY(Transient)
    TObjectPtr<UMythicTagComponent> CharacterTags;
    UPROPERTY(Transient)
    TObjectPtr<UMythicEventComponent> CharacterEvents;
    bool bOnMass = false;
    void RecordStats();
    /** Mark the stats an ability keeps from the moment it starts. */
    void MarkCombatStats();
    /** The highest value another stat allows this one. */
    float ReadCap(const FMythicStatRule &Rule) const;
    float LimitBase(const FMythicStatRule &Rule, float Value) const;
    /** Write the stats below this maximum again. */
    void ApplyLimit(const FMythicStatRule &Maximum);
    /** Let the balance behind a changed stat follow it. */
    void FollowStat(const FMythicStat &Stat, float Before);
    void SetPlayerStats(FMythicPlayerValuesFragment *Values);
    /** Work out the derived stats that read this one, or all of them. */
    void RefreshDerivedStats(const FMythicStat *Changed = nullptr);
    /** Change what a live effect adds to this player's stats. Zero stacks removes it. */
    void SetEffectModifiers(UE::MassAbilities::FEffectHandle Source, const UMythicEffect &Effect,
        TConstArrayView<float> Amounts, int32 Stacks);
    /** Publish a stat again after its record changed. */
    void RefreshStat(const FMythicStat &Stat);
    /** Show a player's stat to the screens and abilities that read it, on the server and for the player who owns it. */
    void PublishStat(const FMythicStat &Stat, float Value) const;
    TWeakObjectPtr<class UMythicSurvivalComponent> PlayerSurvival;
    friend class UMythicSurvivalComponent;
    friend struct FMythicCondition;

    friend class UMythicStatusRegistry;
    friend class FMythicVitalSchedule;
    void PayStatusDamage(FMythicEffectSpec &Spec);
    bool bApplyingCondition = false;

    // Each status occupies one bit, even when its authored effect is absent.
    UE::MassAbilities::FEffectHandle SurvivalHandles[sizeof(uint8) * CHAR_BIT];
    uint8 ActiveSurvivalMask = 0;
    bool bSurvivalBound = false;
    bool bChangingSurvival = false;
    bool RefreshSurvivalStates(TOptional<uint8> Previous = {});
    void ClearSurvivalStates();
    double NextNeedBoundary() const;
    bool PlanRecovery(FMythicRecovery &Out, double From, double Until,
                      TConstArrayView<FMythicStatusSpill> TimedStatuses = {});
    void AdjustRecovery(TOptional<float> &Health, TOptional<float> &Stamina, double From, double Until);

    bool bMovingForSprint = false;
    struct FVitalCrossing {
        double At = 0.;
        float Target = 0.f;
    };
    FVitalCrossing VitalCrossing[static_cast<int32>(EMythicVital::Count)];
    uint64 VitalDeadlineHandle = 0;
    double VitalDeadline = 0.;
    FVitalGauge ReadVital(EMythicVital Vital) const;
    void RefreshVital(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum = {}, TOptional<float> Replacement = {},
                      const FMythicEffectContextHandle &Context = {});
    void ScheduleVital(EMythicVital Vital, FMassAbilityResourceSample &Balance, double Now, float Rate, float Target);
    bool UpdateNeeds(const FMythicNeedLevels &Levels, bool bMetabolism, bool bExposure);
    bool bCommittingVitals = false;
    void ArmVitalDeadline();
    void CommitVitalCrossings();

    bool HasDueEffect(double Now) const;

private:
    TWeakPtr<MythicMassCombat::FShieldGrants> ShieldGrants;
    UE::MassAbilities::FParticipant ShieldTarget;
    friend class FMythicDamageApplication;
    void SettleShieldLoss(float Before, float After, const FMythicEffectContextHandle &Context);
    float ExtraShieldCapacity() const;
    void RefreshShieldCapacity();
    void OnShieldRemoved(FGuid Id, float Remaining);
    void ClearOwnedShields();

protected:
    struct FMythicCachedPressureSnapshot {
        FMythicCombatPressureSnapshot Snapshot;
        double EffectivePressure = 0.0;
        TWeakObjectPtr<const AActor> Actor;
        TWeakObjectPtr<const UWorld> World;
        TWeakObjectPtr<const AGameStateBase> GameState;
        float WeaponDamageMaximumMultiplier = 0.0f;
        float CombatRatingFallbackAttacksPerSecond = 0.0f;
        float MinAttackSpeedPlayRate = 0.0f;
        float MaxAttackSpeedPlayRate = 0.0f;
        float ProbabilitySoftCap = 0.0f;
        float MaxDodgeChance = 0.0f;
        float MaxArmorMitigation = 0.0f;
        bool bHasActor = false;
        bool bHasWorld = false;
        bool bHasGameState = false;
        bool bIsPlayerControlled = false;
        bool bValid = false;
    };
    TWeakObjectPtr<UMythicInventoryComponent> PressureEquipment;
    mutable FMythicCachedPressureSnapshot CachedPressureSnapshot;

    bool bAbilityInputSuppressed = false;
};
