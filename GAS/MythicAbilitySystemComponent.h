#pragma once
#include "AbilitySystemComponent.h"
#include "MythicAbilityTagRelationshipMapping.h"
#include "Abilities/MythicGameplayAbility.h"
#include "AttributeSets/MythicAttributeSet.h"
#include "MassAbilityResourceSample.h"
#include "MassAbilities/Participant.h"
#include "MassAbilities/Timeline.h"
#include "Templates/PimplPtr.h"
#include "Misc/Timespan.h"
#include "Abilities/MythicAbilityWindowTypes.h"
#include "Combat/MythicCombatPresentationProjection.h"
#include "Cues/MythicAbilityPoseRemnant.h"
#include "MythicAbilitySystemComponent.generated.h"

namespace MythicMassCombat { class FShieldGrants; }
class AGameStateBase;
class UMythicInventoryComponent;
class UWorld;

DECLARE_MULTICAST_DELEGATE_ThreeParams(FMythicOwnedShieldAbsorbed, FGuid, float, const FGameplayEffectContextHandle&);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicOwnedShieldRemoved, FGuid);
class UMythicEventComponent;
class UMythicLifeComponent;
class UMythicStatusEffectDefinition;
struct FMythicAttributeBreakdown;
struct FMythicCombatStats;
struct FMythicEquippedAffixes;
struct FMythicPermanentStat;
struct FMythicPlayerValuesFragment;
struct FMythicStatusSpill;
struct FMythicEntityId;
struct FMythicNpcCombat;
struct FMythicRecovery;
struct FMythicNeedLevels;

struct FMythicMovementStart {
    UObject *Skill;
    FVector Origin;
    float StaminaPaid;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FMythicMovementStarted, const FMythicMovementStart &);
DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicAbilityMovement, UObject *, const FVector&);
DECLARE_MULTICAST_DELEGATE_OneParam(FMythicStatusGroupWillRefresh, FActiveGameplayEffectHandle);

UCLASS(BlueprintType, Blueprintable)
class MYTHIC_API UMythicAbilitySystemComponent : public UAbilitySystemComponent {
    GENERATED_BODY()

public:
    UMythicAbilitySystemComponent(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

    /** The engine starts the abilities that wait for the event, then every other listener hears it. */
    virtual int32 HandleGameplayEvent(FGameplayTag EventTag, const FGameplayEventData *Payload) override;
    virtual void AbilitySpecInputPressed(FGameplayAbilitySpec& Spec) override;
    virtual void AbilitySpecInputReleased(FGameplayAbilitySpec& Spec) override;
    static TSharedPtr<const FMythicCombatStats> PlayerStats(const UAbilitySystemComponent &System);
    static TSharedPtr<FMythicCombatStats> BuildCombatStats(UAbilitySystemComponent &System);
    /** The bases here are right even while the engine still has updates to apply. Read rules through PlayerStats. */
    const FMythicCombatStats *GetStatRecord() const { return Stats.Get(); }
    /** Set the starting values and derived stats these effects describe. An entry that cannot run is logged and skipped. */
    void SetStartingStats(TConstArrayView<TSubclassOf<UGameplayEffect>> Effects);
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
    /** Fired before a refresh can run callbacks, even when the group is already full. */
    FMythicStatusGroupWillRefresh OnStatusGroupWillRefresh;
    bool HasDueCondition(double Now) const {
        return (VitalDeadlineHandle && VitalDeadline <= Now) || HasDueStatus(Now);
    }
    void SettleDueCondition();
    float ReadStatusRemaining(const FActiveGameplayEffect &Effect, float GameTime, uint64 *Order = nullptr) const;
    bool IsStatusPulseDue() const;
    bool ExecuteDueStatusPulses();
    void TrackStatusPulse(FActiveGameplayEffectHandle Handle, double Period, double FirstDelay, bool bExpiresNow = false);
    bool CaptureStatusPhase(FActiveGameplayEffectHandle Handle, double Now, FMythicStatusSpill &Group, uint64 *Order = nullptr) const;
    const FActiveGameplayEffect *FindSourceStatus(const UMythicStatusEffectDefinition &Definition,
        const FMythicEntityId &Source, const AActor *LocalSource = nullptr) const;
    /** Local projection invalidation after avatar, grant/removal or input suppression changes. No replicated loadout. */
    FSimpleMulticastDelegate OnAbilityProjectionChanged;
    bool CanAcceptAbilityInput() const;
    UPROPERTY()
    TObjectPtr<UMythicAbilityTagRelationshipMapping> AbilityTagRelationshipMapping;

    virtual void BeginPlay() override;
    /** Leaves attribute sets that have nothing to send out of replication. */
    virtual void ReadyForReplication() override;

    /** Rebuild persistent equipment-affix handles after possession, avatar swaps and reconnect actor-info setup. */
    virtual void InitAbilityActorInfo(AActor *InOwnerActor, AActor *InAvatarActor) override;

    /** Registers an activated Mythic ability in its local activation group before activation callbacks run. */
    virtual void NotifyAbilityActivated(FGameplayAbilitySpecHandle Handle, UGameplayAbility *Ability) override;

    /** Unregisters an ended Mythic ability from its local activation group before end callbacks run. */
    virtual void NotifyAbilityEnded(FGameplayAbilitySpecHandle Handle, UGameplayAbility *Ability,
                                    bool bWasCancelled) override;

    void SetTagRelationshipMapping(UMythicAbilityTagRelationshipMapping *NewMapping);

    /** Returns every Mythic attribute set currently registered to this ability-system component. */
    UFUNCTION(BlueprintCallable, Category = MythicAbilitySystemComponent)
    const TArray<UMythicAttributeSet *> &GetAttributeSets() const;

    /** Reconciles native Current/Maximum contracts after actor-info setup or bulk attribute initialization. */
    void ReconcileAllBoundedAttributes();

    /**
     * Reads how an attribute reaches its live value: base, every active modifier, then the attribute set's clamp.
     * False when no Mythic attribute set on this component owns the attribute. Not const: when an effect names the
     * attribute but no aggregator exists yet, GAS creates one to capture it.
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

    /** Active ability count for each activation group on this local authority or predicting client ASC. */
    int32 ActivationGroupCounts[static_cast<uint8>(EMythicAbilityActivationGroup::MAX)] = {};

    using TShouldCancelAbilityFunc = TFunctionRef<bool(const UMythicGameplayAbility *MythicAbility, FGameplayAbilitySpecHandle Handle)>;

    bool IsActivationGroupBlocked(EMythicAbilityActivationGroup Group) const;
    void AddAbilityToActivationGroup(EMythicAbilityActivationGroup Group, UMythicGameplayAbility *MythicAbility);
    void RemoveAbilityFromActivationGroup(EMythicAbilityActivationGroup Group, UMythicGameplayAbility *MythicAbility);
    void CancelActivationGroupAbilities(EMythicAbilityActivationGroup Group, UMythicGameplayAbility *IgnoreMythicAbility, bool bReplicateCancelAbility);
    void CancelAbilitiesByFunc(TShouldCancelAbilityFunc ShouldCancelFunc, bool bReplicateCancelAbility);

    void GetAbilityTargetData(const FGameplayAbilitySpecHandle AbilityHandle, FGameplayAbilityActivationInfo ActivationInfo,
                              FGameplayAbilityTargetDataHandle &OutTargetDataHandle);

    void AbilityInputTagPressed(const FGameplayTag &InputTag);
    void AbilityInputTagReleased(const FGameplayTag &InputTag);
    void AbilityInputTagCanceled(const FGameplayTag &InputTag);
    void AbilityInputSpecCanceled(FGameplayAbilitySpecHandle SpecHandle);
    void SetAbilityInputSuppressed(bool bSuppressed);

    /** Queues one already-authorized exact ability spec for the normal input processing lifecycle. */
    void AbilityInputSpecPressed(FGameplayAbilitySpecHandle SpecHandle);

    /** Queues release for one previously pressed exact ability spec without matching any dynamic input tags. */
    void AbilityInputSpecReleased(FGameplayAbilitySpecHandle SpecHandle);

    void ProcessAbilityInput(float DeltaTime, bool bGamePaused);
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

    UFUNCTION(Client, Unreliable, Category = "GameplayCue")
    void Client_ExecuteGameplayCue(FGameplayTag CueTag, FGameplayCueParameters Parameters);

private:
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
    /** Set on the server for a player, and for an NPC that wears gear. */
    TSharedPtr<FMythicCombatStats> Stats;
    /** Null for a character that keeps its states here. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicTagComponent> CharacterTags;
    /** Null for a character whose listeners are kept here. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicEventComponent> CharacterEvents;
    /** True when an ability the engine runs waits for this event. */
    static bool ObservesEvent(const UAbilitySystemComponent &Source, FGameplayTag Event);
    int32 CountTag(const FGameplayTag &Tag) const { return GameplayTagCountContainer.GetExplicitTagCount(Tag); }
    bool bOnMass = false;
    FMythicCombatStats &OwnStats();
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
    friend struct FMythicNpcCombat;
    void ResetNpcBases(TConstArrayView<TPair<FGameplayAttribute, float>> Bases);
    bool SeedNpcProficiencies(TConstArrayView<FRolledAttributeSpec> Rolls);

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

    struct FStatusSchedule;
    TPimplPtr<FStatusSchedule> StatusSchedule;
    uint64 StatusDeadlineHandle = 0;
    FTimespan StatusDeadline;
    bool HasDueStatus(double Now) const;
    void ArmStatusDeadline();
    void ProcessStatusPulses();
    void OnPulseRemoved(const FGameplayEffectRemovalInfo &Info, FActiveGameplayEffectHandle Handle);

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
    virtual void OnTagUpdated(const FGameplayTag &Tag, bool TagExists) override;
    virtual void OnGiveAbility(FGameplayAbilitySpec& AbilitySpec) override;
    virtual void OnRemoveAbility(FGameplayAbilitySpec& AbilitySpec) override;
    UFUNCTION(Server, Reliable)
    void ServerAbilityInputCanceled(FGameplayAbilitySpecHandle SpecHandle, FPredictionKey ActivationKey);
    void CancelActiveAbilityInput(FGameplayAbilitySpecHandle SpecHandle, const FPredictionKey* RequiredKey = nullptr);
    struct FAbilityInputEdge { FGameplayAbilitySpecHandle Handle; bool bPressed = false; uint32 CancelEpoch = 0; };
    TArray<FAbilityInputEdge> AbilityInputEdges;
    TMap<FGameplayAbilitySpecHandle,uint32> InputCancelEpochs;
    TArray<FGameplayAbilitySpecHandle> ProcessingInputOwners;
    uint32 InputClearEpoch = 0;
    TMap<FGameplayTag,TArray<FGameplayAbilitySpecHandle>> PressedInputOwners;
    TArray<FGameplayAbilitySpecHandle> InputHeldSpecHandles;
    struct FMythicCachedPressureSnapshot {
        FMythicCombatPressureSnapshot Snapshot;
        double EffectivePressure = 0.0;
        TWeakObjectPtr<const AActor> Actor;
        TWeakObjectPtr<const UWorld> World;
        TWeakObjectPtr<const AGameStateBase> GameState;
        const UClass *NpcAttackAbilityClass = nullptr;
        int32 SpawnedAttributeCount = INDEX_NONE;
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
    bool bProcessingAbilityInput = false;
    bool bClearingAbilityInput = false;
    bool bInputWasBlocked = false;
};
