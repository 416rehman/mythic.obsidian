#pragma once
#include "MythicAbilityTagRelationshipMapping.h"
#include "AttributeSets/MythicAttributeSet.h"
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
#include "GameplayEffectTypes.h"
#include "MythicCombatComponent.generated.h"

namespace MythicMassCombat { class FShieldGrants; }
class AGameStateBase;
class UMythicInventoryComponent;
class UWorld;

DECLARE_MULTICAST_DELEGATE_ThreeParams(FMythicOwnedShieldAbsorbed, FGuid, float, const FGameplayEffectContextHandle&);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicOwnedShieldRemoved, FGuid);
class UMythicEventComponent;
class UMythicLifeComponent;
class UMythicStatusEffectDefinition;
class UMythicTagComponent;
struct FMythicAttributeBreakdown;
struct FMythicCombatStats;
struct FMythicEquippedAffixes;
struct FMythicPermanentStat;
struct FMythicPlayerValuesFragment;
struct FMythicStatusSpill;
struct FMythicEntityId;
struct FMythicRecovery;
struct FMythicNeedLevels;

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
    FGameplayEffectContextHandle MakeEffectContext() const;

    TConstArrayView<TObjectPtr<UMythicAttributeSet>> GetAttributeSets() const { return Sets; }
    void AddSet(UMythicAttributeSet &Set);
    template <class T>
    const T *GetSet() const { return static_cast<const T *>(FindSet(T::StaticClass())); }
    bool HasAttributeSetForAttribute(const FGameplayAttribute &Attribute) const { return FindSet(Attribute.GetAttributeSetClass()) != nullptr; }
    void GetAllAttributes(TArray<FGameplayAttribute> &Out) const;
    /** The stat with every bonus counted. 0 when the character does not have it. */
    float GetNumericAttribute(const FGameplayAttribute &Attribute) const;
    float GetNumericAttributeBase(const FGameplayAttribute &Attribute) const;
    /** Write a stat's base on the server. Limits, derived stats and everyone who reads the stat follow at once. */
    void SetNumericAttributeBase(const FGameplayAttribute &Attribute, float Value);
    FOnGameplayAttributeValueChange &GetGameplayAttributeValueChangeDelegate(const FGameplayAttribute &Attribute) {
        return StatListeners.FindOrAdd(Attribute);
    }

    /** The server's record of every stat. Null on a client. */
    TSharedPtr<const FMythicCombatStats> GetStats() const { return Stats; }
    /** Set the starting values and derived stats these effects describe. An entry that cannot run is logged and skipped. */
    void SetStartingStats(TConstArrayView<TSubclassOf<UGameplayEffect>> Effects);
    /** Change what the character has before rewards and gear. A stat that a reward controls stays as it was. */
    void SetOwnStat(const FGameplayAttribute &Attribute, float Value);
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
    int32 AddAbilityGameplayCue(FGameplayTag Tag,const FGameplayCueParameters& Parameters);
    bool RemoveAbilityGameplayCue(int32 ReplicationId);
    FGuid GrantOwnedShield(const AActor *Source, FGuid ActivationId, FName LocalKey, float Amount, float Duration);
    bool RemoveOwnedShield(FGuid Handle);
    float GetOwnedShieldRemaining(FGuid Handle) const;
    float GetTotalOwnedShield() const;
    void PublishOwnedShieldDamage(const FGameplayEffectContextHandle& Context);
    FMythicOwnedShieldAbsorbed OnOwnedShieldAbsorbed;
    FMythicOwnedShieldRemoved OnOwnedShieldRemoved;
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

    /** Reconciles native Current/Maximum contracts after actor-info setup or bulk attribute initialization. */
    void ReconcileAllBoundedAttributes();

    /**
     * Reads how an attribute reaches its live value: base, every active modifier, then the attribute set's clamp.
     * False when no Mythic attribute set on this component owns the attribute.
     */
    bool ReadAttribute(const FGameplayAttribute &Attribute, FMythicAttributeBreakdown &OutBreakdown);

    /** Returns the cached authority combat pressure snapshot, refreshing only when combat-relevant inputs change. */
    FMythicCombatPressureSnapshot GetCachedAuthorityPressureSnapshot(
        const UObject *WorldContext, const AActor *Actor) const;

    /** Returns cached effective pressure derived from the cached authority pressure snapshot. */
    double GetCachedEffectivePressure(const UObject *WorldContext, const AActor *Actor) const;

    /** Invalidates the cached authority pressure snapshot and effective pressure. */
    void InvalidatePressureSnapshot() const;

    /** Invalidates the cached pressure snapshot when a combat-relevant attribute changes. */
    void NotifyAttributeChangedForPressure(const FGameplayAttribute &Attribute) const;

#if WITH_DEV_AUTOMATION_TESTS
    /** Automation-only cache state inspection helper for pressure snapshot invalidation tests. */
    bool IsPressureSnapshotCacheValid() const { return CachedPressureSnapshot.bValid; }
#endif

    /** Reads every attribute with a modifier, a clamp, or a base nothing explains, from one pass over the effects. */
    void ReadModifiedAttributes(TArray<FMythicAttributeBreakdown> &OutBreakdowns);

    void SetAbilityInputSuppressed(bool bSuppressed);

    void ClearAbilityInput();

    /** Executes a transient gameplay cue on every client through the authoritative unreliable multicast path. */
    UFUNCTION(BlueprintCallable, Category = "GameplayCue")
    void ExecuteGameplayCueMulticast(FGameplayTag CueTag, const FGameplayCueParameters &CueParams);
    void ExecuteEffectCues(const UGameplayEffect &Definition, FGameplayCueParameters &Params, float Level,
        const FGameplayAttribute &Modified = {}, float Amount = 0.f);

    /** Native authority-only cosmetic publication; ordered create/cancel for a finite pose lease. */
    void PublishAbilityPoseRemnant(const FMythicAbilityPoseRemnantEvent& Event,bool bCancel);

    /** Executes a transient gameplay cue on the owning client only; partners never see or hear it. */
    UFUNCTION(BlueprintCallable, Category = "GameplayCue")
    void ExecuteGameplayCueOwnerOnly(FGameplayTag CueTag, const FGameplayCueParameters &CueParams);

    /** Play a cue on this machine only. */
    void PlayCue(const FGameplayTag &Cue, EGameplayCueEvent::Type Event, const FGameplayCueParameters &Parameters) const;

private:
    UFUNCTION(Client, Unreliable)
    void ClientPlayCue(FGameplayTag Cue, const FGameplayCueParameters &Parameters);
    UFUNCTION(NetMulticast, Unreliable)
    void MulticastPlayCue(FGameplayTag Cue, EGameplayCueEvent::Type Event, const FGameplayCueParameters &Parameters);
    UFUNCTION()
    void OnRep_Avatar();
    void BindAvatar();
    UMythicAttributeSet *FindSet(const UClass *Type) const;

    UPROPERTY(Transient, ReplicatedUsing = OnRep_Avatar)
    TWeakObjectPtr<AActor> Avatar;

    /** Cues that run until the action behind them ends. A player who arrives later sees them too. */
    UPROPERTY(Transient, Replicated)
    FMythicHeldCues HeldCues;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicAttributeSet>> Sets;

    TMap<FGameplayAttribute, FOnGameplayAttributeValueChange> StatListeners;

    friend class UMythicAttributeSet;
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
    void RecordStats(UMythicAttributeSet &Set);
    /** Mark the stats an ability keeps from the moment it starts. */
    void MarkCombatStats();
    float LimitBase(const FGameplayAttribute &Attribute, float Value) const;
    void SetPlayerStats(FMythicPlayerValuesFragment *Values);
    /** Work out the derived stats that read this one, or all of them. */
    void RefreshDerivedStats(const FGameplayAttribute *Changed = nullptr);
    /** Change what a live effect adds to this player's stats. Zero stacks removes it. */
    void SetEffectModifiers(UE::MassAbilities::FEffectHandle Source, const UGameplayEffect &Effect,
        TConstArrayView<float> Amounts, int32 Stacks);
    /** Publish a stat again after its record changed. */
    void RefreshStat(const FGameplayAttribute &Attribute);
    /** Show a player's stat to the screens and abilities that read it, on the server and for the player who owns it. */
    void PublishStat(const FGameplayAttribute &Attribute, float Value) const;
    TWeakObjectPtr<class UMythicSurvivalComponent> PlayerSurvival;
    friend class UMythicSurvivalComponent;
    friend class UMythicAttributeSet_Survival;
    friend struct FMythicCondition;

    friend class UMythicStatusRegistry;
    friend class FMythicVitalSchedule;
    void PayStatusDamage(FGameplayEffectSpec &Spec);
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
                      const FGameplayEffectContextHandle &Context = {});
    void ScheduleVital(EMythicVital Vital, FMassAbilityResourceSample &Balance, double Now, float Rate, float Target);
    bool UpdateNeeds(const FMythicNeedLevels &Levels, bool bMetabolism, bool bExposure);
    bool bCommittingVitals = false;
    void ArmVitalDeadline();
    void CommitVitalCrossings();

    bool HasDueEffect(double Now) const;

private:
    TWeakPtr<MythicMassCombat::FShieldGrants> ShieldGrants;
    UE::MassAbilities::FParticipant ShieldTarget;
    friend class UMythicAttributeSet_Defense;
    void SettleShieldLoss(float Before, float After, const FGameplayEffectContextHandle &Context);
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
        int32 SetCount = INDEX_NONE;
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
