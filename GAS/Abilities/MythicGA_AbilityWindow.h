#pragma once
#include "CoreMinimal.h"
#include "GAS/MythicEventData.h"
#include "GAS/Abilities/MythicDamageAction.h"
#include "MythicAbilityWindowTypes.h"
#include "MythicAbilityActionTypes.h"
#include "GAS/Effects/MythicStatusGroupReservation.h"
#include "GAS/Cues/MythicAbilityPoseRemnant.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MassAbilityRuntime.h"
#include "MythicGA_AbilityWindow.generated.h"

class UMythicAbilityCost;
class UMythicCombatComponent;
class UMythicEffect;
class UMythicSkillComponent;
class UMythicSkillDefinition;
namespace MythicMassCombat { class FShieldGrants; }
struct FMythicAbilityIntentTargetData;
struct FMythicAbilityPayment;
class ACharacter;
class UCharacterMovementComponent;
struct FMythicLootCreditContext;
struct FMythicEffectContext;
struct FMythicTerminalKill;
struct FLootTierBonus;
class UMythicEntityPresentationComponent;

USTRUCT(BlueprintType)
struct FMythicAbilityPayload {
    GENERATED_BODY()
    /** Hit the target with the caster's stats and weapon. Off, the payload only applies its status. */
    UPROPERTY(EditAnywhere,BlueprintReadOnly) bool bDealsDamage = false;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) FGameplayTag Status;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) float Chance = 1;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0")) float StatusDuration = 0;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class MYTHIC_API UMythicGA_AbilityWindow : public UObject {
    GENERATED_BODY()
public:
    virtual UWorld *GetWorld() const override;
    UMythicSkillComponent *GetSkillComponent() const;
    UMythicSkillDefinition *GetSkillDefinition() const { return Skill; }
    bool CanStart(double *SecondsUntilCostChanges = nullptr, FGameplayTagContainer *Failure = nullptr) const;
    void ResolveActivationTags(const UMythicCombatComponent &System, const FGameplayTagContainer &Tags,
        FGameplayTagContainer &Required, FGameplayTagContainer &Blocked) const;
    bool IsActive() const { return !bCleaned; }
    float GetStaminaPaid() const { return StaminaPaid; }

    /** Change stamina during a committed cast. Positive points restore stamina and negative points spend up to the remaining balance. */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Window")
    bool AdjustOwnerStamina(float Delta);

    /** Costs paid together on release. Increasing a price can prevent the skill from starting or interrupt its windup. */
    UPROPERTY(EditDefaultsOnly, Instanced, Category="Window|Cost")
    TArray<TObjectPtr<UMythicAbilityCost>> AdditionalCosts;

    /** The caster needs every listed state to start and release. Leave empty to require none. */
    UPROPERTY(EditDefaultsOnly, Category="Window|Requirements")
    FGameplayTagContainer ActivationRequiredTags;

    /** Any of these states prevents a cast, including a release after windup. Leave empty for the normal skill rules. */
    UPROPERTY(EditDefaultsOnly, Category="Window|Requirements")
    FGameplayTagContainer ActivationBlockedTags;

    float ResolveCooldownSeconds(float BaseSeconds,const UMythicCombatComponent* ASC) const;
    /** Active seconds after windup, greater than zero. Raising this lets the sequence and its reactions run longer. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Window", meta=(Units="s"))
    float Duration = 30.f;

    /** Seconds from aim to payment, zero or greater. Longer windups leave more time to interrupt the cast. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Window", meta=(Units="s", ClampMin="0"))
    float WindupSeconds = 0.f;

    /** Positive seconds between movement samples. Smaller intervals give path effects more detail at higher cost. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Window|Movement", meta=(Units="s"))
    float MovementSampleSeconds = .03f;

    /** Maximum route length in cm for this skill, positive. Raise it to allow longer paths including detours. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Window|Movement", meta=(Units="cm", ClampMin="0"))
    float MaxPathLength = 2500.f;

    /** Distance in cm from a waypoint that permits the next leg. Larger values allow wider turns. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Window|Movement", meta=(Units="cm", ClampMin="0"))
    float WaypointTolerance = 80.f;

    /** Maximum gap in cm at the end of a ground escape. Larger values accept shorter travel near obstacles. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Window|Movement", meta=(Units="cm", ClampMin="0"))
    float EscapeArrivalTolerance = 20.f;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") float IntentRange = 1200;
    /** Pure self utility can admit movement or defense even when no camera ray can converge. */
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") bool bRequiresCameraAim = true;
    /**
     * How far off the crosshair, in degrees, a single-target skill still finds an enemy NPC. Zero needs an exact hit. It
     * never pulls toward a player or a neutral NPC. Those need the crosshair on their body.
     */
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window",meta=(ClampMin="0",ClampMax="12")) float HostileAimAssistDegrees = 6;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") EMythicAbilityIntent InitialIntent = EMythicAbilityIntent::Self;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") TMap<FGameplayTag,EMythicAbilityIntent> IntentOverrides;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") TMap<FName,int32> Budgets;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") TMap<FName,FMythicAbilityPayload> Payloads;
    /** Instant effect that carries every heal of this ability. The ability supplies the amount in health points. Leave it empty if nothing is healed. */
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") TSubclassOf<UMythicEffect> HealingEffect;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") bool bAcceptRecast = false;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") bool bListenForLootCredits = false;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") FGameplayTag CastCue;
    UPROPERTY(EditDefaultsOnly,BlueprintReadOnly,Category="Window") FMythicAbilityQuery LifecycleTargetQuery;

    UFUNCTION(BlueprintNativeEvent, Category="Window") void OnWindowStarted();
    UFUNCTION(BlueprintNativeEvent, BlueprintCosmetic, Category="Window") void OnPredictedWindowStarted();
    UFUNCTION(BlueprintNativeEvent, Category="Window") void OnWindowSignal(FName Name, const FMythicAbilitySignal &Signal);
    UFUNCTION(BlueprintImplementableEvent,Category="Window") void OnWindowEnding(EMythicAbilityWindowEnd Reason);
    UFUNCTION(BlueprintNativeEvent,Category="Window") bool ValidateAbilityIntent();
    UFUNCTION(BlueprintPure,Category="Window") bool ValidateAbilityGroundPoint(FVector Point,FVector& GroundPoint) const;
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool ScheduleSignal(FName Name,float Delay);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void EndAbilityWindow(EMythicAbilityWindowEnd Reason);
    UFUNCTION(BlueprintPure,Category="Window") float GetAbilityNumber(FGameplayTag Key,float Fallback = 0) const;
    UFUNCTION(BlueprintPure,Category="Window") float GetAbilityParameter(FName Name,float Fallback = 0) const;
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") FGuid BeginAbilityAction(FName ActionId);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void EndAbilityAction(FGuid ActionHandle);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") FMythicAbilityDamageResult ApplyAbilityAction(AActor* Target,FGuid ActionHandle,int32 ShareIndex = 0);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window")
    FMythicAbilityDamageResult ApplyActionToRecipient(const FMythicAbilityRecipient &Recipient, FGuid ActionHandle, int32 ShareIndex = 0);
    /** Evaluate once before the loop. A hit can kill a recipient or change which target ranks next. */
    UFUNCTION(BlueprintCallable,BlueprintPure=false,BlueprintAuthorityOnly,Category="Window")
    TArray<FMythicAbilityRecipient> QueryAbilityRecipients(FMythicAbilityQuery Query, FVector Origin, FVector Direction) const;
    UFUNCTION(BlueprintPure,Category="Window") FMythicAbilityRecipient GetWindowRecipient() const { return IntentTarget; }
    UFUNCTION(BlueprintPure,Category="Window") bool IsValidRecipient(const FMythicAbilityRecipient &Recipient, bool bParty, bool bRequireLOS = true) const;
    UFUNCTION(BlueprintPure,Category="Window") FVector GetRecipientLocation(const FMythicAbilityRecipient &Recipient) const;
    UFUNCTION(BlueprintPure,Category="Window") bool HasRecipientStatus(const FMythicAbilityRecipient &Recipient, FGameplayTag Status) const;
    UFUNCTION(BlueprintPure,Category="Window|Utility") bool TryGetResolvedUtilityParameter(FName ActionId,FName Name,float& Value) const;
    UFUNCTION(BlueprintPure,Category="Window|Utility") bool TryGetUtilityActionParameter(FGuid ActionHandle,FName Name,float& Value) const;
    UFUNCTION(BlueprintPure,Category="Window|Utility") bool TryReadUtilityActionSourceAttribute(FGuid ActionHandle,FMythicStat Attribute,float& Value) const;
    UFUNCTION(BlueprintPure,Category="Window") bool HasAbilityFlag(FGameplayTag Tag) const;
    UFUNCTION(BlueprintPure,Category="Window") FVector GetWindowOrigin() const { return Origin; }
    UFUNCTION(BlueprintPure,Category="Window") AActor* GetWindowTarget() const;
    UFUNCTION(BlueprintPure,Category="Window") AActor* GetWindowAvatar() const { return WindowAvatar.Get(); }
    UFUNCTION(BlueprintPure,Category="Window") FVector GetAimDirection() const;
    /** Frozen world movement input; a neutral request uses the activation's facing or its opposite. */
    UFUNCTION(BlueprintPure,Category="Window|Movement") FVector GetMovementIntentDirection(bool bBackwardWhenNeutral = false) const;
    UFUNCTION(BlueprintPure,Category="Window") float GetWindowElapsed() const;
    UFUNCTION(BlueprintPure,Category="Window") float GetAbilityHealthFraction(AActor* Target) const;
    UFUNCTION(BlueprintPure,Category="Window") float GetAbilityMaxHealth(AActor* Target) const;
    UFUNCTION(BlueprintPure,Category="Window") bool HasAbilityStatus(AActor* Target,FGameplayTag Status) const;
    UFUNCTION(BlueprintPure,Category="Window") int32 CountAbilityConditions(AActor* Target) const;
    UFUNCTION(BlueprintPure,Category="Window") int32 GetAbilityConditionMask(AActor* Target) const;
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool TrySpendAbilityBudget(FName Key,int32 Count = 1);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool TryVisitAbilityTarget(FName Set,AActor* Target,int32 Maximum = 0);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void ClearAbilityVisitedSet(FName Set);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") TArray<AActor*> QueryAbilityTargets(FMythicAbilityQuery Query,FVector Origin,FVector Direction) const;
    UFUNCTION(BlueprintPure,Category="Window") bool IsValidAbilityTarget(AActor* Target,bool bParty,bool bRequireLOS = true) const;
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void ApplyAbilityPayload(AActor* Target,FName PayloadRow,float Scalar = 1);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") FMythicAbilityHealResult ApplyAbilityHeal(AActor* Target,float Amount);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") FGuid GrantOwnedShield(AActor* Target,FName Key,float Amount,float ShieldDuration);
    /**
     * Give a party member or companion a ward. It is refused during windup and ends when this skill's window closes.
     * Reusing the key on this recipient replaces this cast's grant.
     */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Window")
    FGuid GrantShieldToRecipient(const FMythicAbilityRecipient &Recipient, FName Key, float Amount, float ShieldDuration);
    UFUNCTION(BlueprintPure,Category="Window") float GetOwnedShieldRemaining(FGuid Handle) const;
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void RemoveOwnedShield(FGuid Handle);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void CleanseAbilityStatuses(AActor* Target,FGameplayTagContainer Allowlist);
    /** Preparation only, before commitment. Selects one explicitly removable self status group in priority order. */
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Status") FGuid ReserveSelfStatusGroup(const TArray<FGameplayTag>& Priority);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Status") FMythicStatusGroupRemoval ConsumeSelfStatusGroup(FGuid Reservation);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Utility") FMythicStatusGroupRemoval ConsumeUtilityStatusGroup(FGuid ActionHandle,FGuid Reservation);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Status") void ReleaseStatusGroupReservation(FGuid Reservation);
    /** Capsule and walkable-floor admission for a short grounded escape. Returns only the reachable path. */
    UFUNCTION(BlueprintPure,Category="Window|Movement") bool ValidateAbilityEscapePath(FVector Direction,float Distance,TArray<FVector>& Points) const;
    /** Read-only bounded geometry query, also usable after a failed window has cleaned up its avatar.
     * StopReason describes the first obstruction even when a shorter reachable prefix is admitted. */
    UFUNCTION(BlueprintPure,Category="Window|Movement")
    static void InspectAbilityEscapePath(ACharacter* Character,FVector Direction,float Distance,bool& bAdmitted,TArray<FVector>& Points,FName& StopReason,FHitResult& StoppingHit);
    static bool QueryAbilityEscapePath(ACharacter* Character,FVector Direction,float Distance,TArray<FVector>& Points,FName& StopReason,FHitResult& StoppingHit);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Utility") FGuid PrepareUtilityEscape(FName ActionId,FVector Direction);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Utility") bool StartPreparedUtilityEscape(FGuid ActionHandle,FGuid Preparation);
    /** Consumes only a native successful removal receipt; cosmetic failure never changes paid gameplay. */
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Utility") bool PresentUtilityStatusRemnant(FGuid RemovalReceiptId,FGuid EscapePreparation,UMythicAbilityPoseRemnantStyle* Style);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window|Utility") bool PlayPreparedUtilityDepartureCue(FGuid Preparation,FGameplayTag Cue);
    UFUNCTION(BlueprintImplementableEvent,Category="Window|Utility") void OnUtilityMovementFinished(const FMythicAbilityMovementReceipt& Receipt);
    FMythicAbilityUtilityMovementEvent OnUtilityMovementResolved;
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool ListenToActor(AActor* Actor,FGameplayTag Event,FName SignalName);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool ListenToStatus(AActor* Actor,FGameplayTag Status,FName SignalName);
    UFUNCTION(BlueprintCallable,Category="Window") bool StartAbilityMovement(FVector Destination,float MovementSeconds,FName SignalName);
    UFUNCTION(BlueprintCallable,Category="Window") bool StartAbilityPathMovement(const TArray<FVector>& Points,float MovementSeconds,FName SignalName);
    /**
     * Mark a target and play a looping cue on it. The mark ends after Seconds, when Remove Mark takes it away, or when
     * this skill's window closes. The window hears Ended Signal unless its own end took the mark away.
     */
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Window", meta=(Categories="GameplayCue"))
    FGuid MarkTarget(AActor *Target, FGameplayTag Cue, float Seconds, FName EndedSignal);
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Window")
    void RemoveMark(FGuid Mark);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void PlayAbilityCue(FGameplayTag Tag,FVector Location,bool bPersistent,AActor* Target = nullptr);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") void RemoveAbilityCue(FGameplayTag Tag,AActor* Target = nullptr);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool ModifyAbilityOutgoingHit(float Multiplier);
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Window") bool TryModifyAbilityLootCredit(FGuid Receipt,float Scale,FName Budget);
    FGuid GetWindowActivationId() const { return ActivationId; }
    bool IsWindowAuthority() const;
    bool IsAwaitingCommit() const { return !bCleaned && !bEnding && !bCommitted; }
protected:
    virtual bool ValidateAbilityIntent_Implementation();
    virtual void OnWindowStarted_Implementation() {}
    virtual void OnPredictedWindowStarted_Implementation() {}
    virtual void OnWindowSignal_Implementation(FName Name, const FMythicAbilitySignal &Signal) {}
    void AbortCast();
    UMythicCombatComponent *SourceSystem() const;
    FMythicEffectContextHandle MakeEffectContext() const;

    FGameplayTagContainer Classification;
    int32 CastLevel = 0;
    /** Whoever stands under the exact aim. The cast can strike them even when they are not an enemy. */
    FMythicAbilityRecipient AimedTarget;

private:
    friend class UMythicSkillComponent;
    friend class FMythicSkillActions;

    UPROPERTY(Transient) TObjectPtr<UMythicSkillDefinition> Skill;
    uint8 Slot = 0;
    uint32 Binding = 0;
    uint32 LastPress = 0;
    uint32 ActivePress = 0;
    float StaminaPaid = 0.f;

    APawn *CurrentPawn() const;
    bool IsAuthority() const;
    bool IsEquipped() const;
    bool MeetsRequirements(const UMythicCombatComponent &System) const;
    bool QuoteCosts(FMythicAbilityPayment &Price, FGameplayTagContainer *Failure = nullptr) const;
    bool CaptureIntent(FMythicAbilityIntentTargetData &Intent) const;
    EMythicSkillRefusal CheckStart(double *SecondsUntilCostChanges, FGameplayTagContainer *Failure) const;
    EMythicSkillRefusal StartCast(uint32 Press, const FMythicAbilityIntentTargetData *RemoteIntent);
    void InterruptInput();
    void FinishCast(bool bCancelled, EMythicSkillRefusal Reason = EMythicSkillRefusal::None);
    TWeakPtr<class FMythicSkillActions> Schedule;
    UE::MassAbilities::FActionHandle ScheduledAction;
    void DeliverStep(int32 Token);
    bool StartMotion(FVector End, float Seconds);
    void StopMotion();
    bool ScheduleMovementSample(float Remaining);
    void AdvanceMotion();
    void HandleMovementFinished();
    bool CheckWindupTarget() const;
    EMythicAbilityIntent ResolvedIntent = EMythicAbilityIntent::Self;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FAbilityCueOwnershipTest;
    friend class FAbilityMassRecipientRecycleTest;
    friend class FAbilityUtilityActionTest;
#endif
    bool CheckTargetIncarnation(AActor* Actor,bool bRetain = true) const;
    bool EligibleActor(AActor *Target, bool bParty, float *OutHealthFraction) const;
    bool ResolveRecipient(const FMythicAbilityRecipient &Target, AActor *&Actor, FVector &Point, bool bRetain = true) const;
    bool EligibleRecipient(const FMythicAbilityRecipient &Target, AActor *Actor, bool bParty, float *Health = nullptr) const;
    bool ValidateRecipient(const FMythicAbilityRecipient &Target, bool bParty, bool bRequireLOS, AActor *&Actor, FVector &Point) const;
    struct FRetainedActor {
        TWeakObjectPtr<UMythicEntityPresentationComponent> Presentation;
        FMythicEntityPresentationInstance Instance;
        FDelegateHandle Deactivated;
    };
    mutable TMap<TWeakObjectPtr<AActor>,FRetainedActor> RetainedActors;
    mutable TSet<TWeakObjectPtr<AActor>> InvalidatedActors;
    float ResolveIntentRange() const;
    bool ResolveIntent();
    float FindAimedTarget(float Range);
    bool ResolveHostileIntent(float Range, float Reach);
    void BeginAuthorityWindow();
    void BeginPredictedSequence();
    void ResolveSnapshot();
    bool CaptureActionSource();
    bool ValidatePreparedUtilityEscapes() const;
    void FinishUtilityMovement(EMythicAbilityMovementOutcome Outcome);
    bool ValidatePreparedUtilityEscape(FGuid Preparation) const;
    void BeginSequence();
    void PublishLifecycleEvent(FGameplayTag EventTag);
    void DispatchReaction(FName Name, FMythicAbilitySignal &Signal, const FMythicEffectContext *Context,
        FName Event, const FMythicTerminalKill *TerminalKill = nullptr);
    void ExtendReaction(FName Name, FMythicAbilitySignal &Signal, const FMythicEntityId &Owner,
        const FMythicEntityId &Other, FName Event, const FMythicTerminalKill *TerminalKill = nullptr);
    void DispatchSignal(FName Name,FMythicAbilitySignal Signal,const FMythicTerminalKill* TerminalKill=nullptr);
    void CleanupWindow();
    void HandleActorEvent(const FMythicEventData* Event,TWeakObjectPtr<AActor> Actor,FName Name);
    void HandleShieldAbsorption(FGuid Handle, float Amount, const FMythicEffectContextHandle &Context);
    void CreditShield(FGuid Handle, float Amount, const FMythicEntityId &Source, FGameplayTag OriginTag,
        const FMythicReactionPath &Reactions);
    void HandleLootCredit(const FMythicLootCreditContext& Credit,FLootTierBonus& Bonus);
    void SampleMovement();
    TWeakObjectPtr<AActor> WindowAvatar;
    FMythicAbilityRecipient IntentTarget;
    FGuid ActivationId;
    FVector Origin = FVector::ZeroVector;
    FVector PreviousMovementLocation = FVector::ZeroVector;
    double StartTime = 0;
    bool bCommitted = false;
    bool bSequenceStarted = false;
    bool bLifecycleEnded = false;
    bool bEnding = false;
    bool bCleaned = true;
    bool bPredictingMotion = false;
    FVector ActivationAim = FVector::ZeroVector;
    FVector ActivationMovement = FVector::ZeroVector;
    FVector ActivationFacing = FVector::ForwardVector;
    FMythicReactionPath CurrentReactions;
    bool bHasReactionLineage = true;
    FMythicAbilitySignal CaptureSignalLineage() const;
    TMap<FGameplayTag,float> Numbers;
    TMap<FName,float> Parameters;
    UPROPERTY() TMap<FName,FMythicAbilityActionProfile> ActionProfiles;
    TMap<FName,TSharedPtr<const FMythicAbilityActionSource>> ActionSources;
    struct FActionGroup {
        FGuid Activation;
        FMythicAbilityActionProfile Profile;
        FMythicMassDamageSource Damage;
        FMythicEffectContextHandle Context;
        TArray<TSet<FMythicAbilityRecipient>> ClaimedTargets;
    };
    bool PrepareDamage(FActionGroup &Group) const;
    TMap<FGuid,TSharedPtr<FActionGroup>> ActionGroups;
    TMap<FGuid,TSharedPtr<FMythicStatusGroupReservation>> StatusReservations;
    struct FPreparedUtilityEscape {
        FName ActionId;
        FGuid Activation;
        TWeakObjectPtr<AActor> Avatar;
        TSharedPtr<const FMythicAbilityActionSource> Source;
        FVector Start=FVector::ZeroVector,End=FVector::ZeroVector,Direction=FVector::ZeroVector;
        FTransform Departure;
        bool bDeparturePresented=false;
        float Distance=0,Transit=0,Radius=0,HalfHeight=0;
    };
    TMap<FGuid,FPreparedUtilityEscape> PreparedUtilityEscapes;
    struct FSuccessfulUtilityRemoval { FGuid Activation; double ServerTime=0; float Duration=0; };
    TMap<FGuid,FSuccessfulUtilityRemoval> SuccessfulUtilityRemovals;
    UPROPERTY() TArray<FMythicAbilityPoseRemnantEvent> ActivePoseRemnants;
    TOptional<FMythicAbilityMovementReceipt> PendingUtilityMovement;
    int32 UtilityCallbackDepth=0;
    FGameplayTagContainer Flags;
    TMap<FName,int32> RemainingBudgets;
    struct FVisitedTarget {
        TWeakObjectPtr<AActor> Actor;
        FMythicEntityPresentationInstance Instance;
        bool operator==(const FVisitedTarget& Other) const = default;
        friend uint32 GetTypeHash(const FVisitedTarget& Target) {
            return HashCombineFast(GetTypeHash(Target.Actor), GetTypeHash(Target.Instance));
        }
    };
#if WITH_DEV_AUTOMATION_TESTS
    friend class FAbilityKillReceiptTest;
#endif
    TMap<FName,TSet<FVisitedTarget>> Visited;
    const FMythicTerminalKill* CurrentTerminalKill=nullptr;
    struct FDeferredSignal {
        FName Name;
        FMythicAbilitySignal Context;
        /** Set when this step ends a mark. */
        FGuid Mark;
    };
    TSparseArray<FDeferredSignal> DeferredSignals;
    struct FListener {
        TWeakObjectPtr<UMythicCombatComponent> ASC;
        FGameplayTag Tag;
        FDelegateHandle Handle;
        bool bStatus = false;
        FName Name;
    };
    TArray<FListener> Listeners;
    struct FShield {
        UE::MassAbilities::FParticipant Owner;
        FMythicAbilityRecipient Recipient;
    };
    TWeakPtr<MythicMassCombat::FShieldGrants> ShieldPool;
    TMap<FGuid, FShield> Shields;
    TMap<TWeakObjectPtr<UMythicCombatComponent>,FDelegateHandle> ShieldListeners;
    struct FCue { TWeakObjectPtr<UMythicCombatComponent> ASC; FGameplayTag Tag; int32 ReplicationId=INDEX_NONE; };
    TArray<FCue> Cues;
    FDelegateHandle LootListener;
    TSet<FGuid> LootReceipts;
    const FMythicLootCreditContext* CurrentLootCredit = nullptr;
    FLootTierBonus* CurrentLootBonus = nullptr;
    FMythicEffectContextHandle CurrentOutgoingContext;
    TWeakObjectPtr<UCharacterMovementComponent> MotionOwner;
    uint16 MotionId = 0;
    FName MovementSignal;
    FMythicAbilitySignal MovementLineage;
    struct FMark {
        TWeakObjectPtr<AActor> Target;
        FGameplayTag Cue;
        FName EndedSignal;
        FMythicAbilitySignal Ended;
    };
    TMap<FGuid, FMark> Marks;
    TArray<FVector> MovementPath;
    double PathSpeed = 0.;
    int32 MovementPoint = 0;
    bool StartNextMovementSegment();
};
