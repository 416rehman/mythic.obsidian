
#pragma once

#include "CoreMinimal.h"
#include "AI/Cognition/MythicEngagement.h"
#include "Components/ActorComponent.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Mass/EntityHandle.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "CognitiveBrainComponent.generated.h"

struct FMythicCellRecordRead;
class AMythicAIController;
class UMythicFactionDatabase;
class UMythicSocialGraph;
class UMythicCognitiveBrainComponent;
struct FMythicBrainBatch;
struct FMythicDecisionUtility;
enum class EMythicSchedulePhase : uint8;
class AMythicPlayerController;
struct FMythicPartyMember;
class AMythicPlayerState;

UCLASS()
class MYTHIC_API UMythicCognitiveBrainSubsystem : public UMythicAuthorityWorldSubsystem, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    virtual void GatherContextActions_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer> &OutOffers) const override;
    virtual bool CanExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag ActionTag, int64 Revision, FGameplayTag &Failure) const override;
    virtual bool ExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag ActionTag, int64 Revision, FGameplayTag &Failure) override;

    static bool CanConverse(const AMythicPlayerState *Player, const FMythicEntityId &Speaker, float *RefreshSeconds = nullptr);

    const FMythicEngagementSlots &GetEngagements() const { return Engagements; }
    EMythicEngagementAction RequestStrike(const FMythicEntityId &Attacker, const FMythicEntityId &Target,
                                         EMythicStrikeRole Role, const FPrimaryAssetId &Definition, bool bCanReserve = true);
    void ReleaseStrike(const FMythicEntityId &Attacker) { Engagements.Release(Attacker); }

    virtual void OnWorldBeginPlay(UWorld &World) override;
    virtual void OnWorldEndPlay(UWorld &World) override;

    void ClosePlayerEngagements(const FMythicEntityId& Player);

    static void Remember(TArray<FMythicBelief> &Beliefs, const FMythicBelief &Belief);
    static void ShareReaction(AMythicPlayerController &Viewer, const FMythicPartyMember &Speaker, float Impact);

    struct FPlayerThreat {
        FMythicEntityId Id;
        bool bKnownToHostiles = false;
    };

    static void CheckPlayerThreats(UWorld &World, TArrayView<FPlayerThreat> Players);

    int32 GetScheduledIdleControllerCount() const { return IdleControllers.Num(); }
    int32 GetScheduledBehaviorControllerCount() const { return ScheduledControllers.Num(); }

private:
    friend class UMythicCognitiveBrainComponent;
    friend class AMythicAIController;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicCognitiveBatchTest;
    friend class FMythicMassConversationTest;
#endif
    struct FListener {
        TWeakObjectPtr<AMythicPlayerState> Player;
        double NextCheck = 0.;
    };
    struct FConversation {
        FMythicEntityId Speaker;
        TArray<FListener, TInlineAllocator<1>> Listeners;
    };

    TMap<FMassEntityHandle, FConversation> Conversations;
    void UpdateConversations(UWorld &World);

    FMythicEngagementSlots Engagements;
    FDelegateHandle RetiredHandle;
    struct FSlot {
        TWeakObjectPtr<UMythicCognitiveBrainComponent> Brain;
        double Next;
        float Interval;
    };

    void Register(UMythicCognitiveBrainComponent &Brain);
    void Remove(int32 Index);
    void RunDue(float DeltaSeconds);

    struct FIdleControllerSlot {
        TWeakObjectPtr<AMythicAIController> Controller;
        double Next = 0.0;
        float Interval = 0.0f;
    };
    struct FScheduledControllerSlot {
        TWeakObjectPtr<AMythicAIController> Controller;
        double Next = 0.0;
    };

    void RegisterIdleController(AMythicAIController &Controller, float Interval);
    void UnregisterIdleController(AMythicAIController &Controller);
    void ScheduleControllerBehavior(AMythicAIController &Controller, float Delay);
    void UnregisterScheduledController(AMythicAIController &Controller);
    void RunDueControllers(UWorld &World);
    void RemoveIdleControllerSlot(int32 Index);
    void RemoveScheduledControllerSlot(int32 Index);

    TPimplPtr<FMythicBrainBatch> Batch;
    TArray<FSlot> Slots;
    TArray<FIdleControllerSlot> IdleControllers;
    TArray<FScheduledControllerSlot> ScheduledControllers;
    double Earliest = 0.0;
    double EarliestIdle = 0.0;
    double EarliestScheduled = 0.0;
    double LastTime = 0.0;
    int32 Cursor = 0;
};

UCLASS(ClassGroup=(LivingWorld), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UMythicCognitiveBrainComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicCognitiveBrainComponent();

    /**
     * Resolves the best dialogue template for the NPC's current state.
     * Integrates faction, role, active intention, and emotional pressure.
     * bCompanionCommentary=true selects the COMMENTARY template family (a companion remarking on the player's moral
     * action), gated by PlayerActionMoralScore vs each template's CommentaryMoralThreshold; in that mode a no-match
     * returns EMPTY (caller skips the bark). Defaults reproduce the normal player-initiated bark exactly.
     */
    UFUNCTION(BlueprintCallable, Category = "Living World|Dialogue")
    FText SelectDialogue(AActor *InteractingPlayer = nullptr, bool bCompanionCommentary = false, float PlayerActionMoralScore = 0.0f) const;

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;


    static float DecayBeliefConfidence(float Confidence, float DecayRate, double DeltaSeconds);

    static bool ShouldOverrideIntention(float BestUtility, float CurrentUtility, float Hysteresis);


    void InitializeBrain(
        FMythicFactionId Faction,
        FMythicCellCoord HomeCell,
        const FMythicPersonalityFragment &Personality,
        FMassEntityHandle SourceEntity,
        FMythicFactionId TrueFaction = FMythicFactionId(),
        FGameplayTag Role = FGameplayTag());


    const FMythicIntention &GetCurrentIntention() const { return CurrentIntention; }

    const TArray<FMythicBelief> &GetBeliefs() const { check(IsInGameThread()); return Beliefs; }

    TArray<FMythicBelief> GetBeliefsCopy() const { return GetBeliefs(); }

    const TArray<FMythicDesire> &GetLastDesires() const { check(IsInGameThread()); return LastDesires; }

    TArray<FMythicDesire> GetLastDesiresCopy() const { return GetLastDesires(); }


    bool IsSpyBrain() const { return TrueFaction.IsValid() && TrueFaction.Index != Faction.Index; }

    FMythicFactionId GetTrueFaction() const { return TrueFaction; }

    FGameplayTag GetRole() const { return Role; }

    FMythicCellCoord GetHomeCell() const { return HomeCell; }

    EMythicSchedulePhase GetCachedSchedulePhase() const { return CachedSchedulePhase; }

    FMythicCellCoord GetCachedWorkCell() const { return CachedWorkCell; }

    void BindSourceEntity(FMassEntityHandle Entity) { SourceEntity = Entity; }
    FMassEntityHandle GetSourceEntity() const { return SourceEntity; }

    FMythicFactionId GetFaction() const { return Faction; }

    FText GetDisplayName() const;

    const FMythicPersonalityFragment &GetPersonality() const { return Personality; }


    void InjectBelief(const FMythicBelief &Belief);

    void OnSignificantEvent(const FGameplayTag &EventTag, FMythicCellCoord EventCell);

    void StopThinking();

    void StartThinking();

    void ResetForReuse();

private:
    friend class AMythicAIController;
    friend class UMythicCognitiveBrainSubsystem;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicClockSimEventReachesBeliefTest;
    friend class FMythicCognitiveBatchTest;
#endif

    void UpdateBeliefs(double WorldTime, const FMythicCellRecordRead &Read, float Hunger);
    void ResetTimeline();

    struct FSocialDecision {
        float Join = 0;
        float Flee = 0;
    };

    FSocialDecision CaptureSocialDecision(double WorldTime) const;
    void CommitIntention(double WorldTime, const FMythicDecisionUtility &Rules);
    void CommitDesire(const FMythicDesire &Desire, double WorldTime, const FMythicDecisionUtility &Rules);
    void CacheSchedule(const FMythicScheduleFragment *Schedule);
    void ResumeSchedule();

    void ValidateIntention(double WorldTime);

    void ApplyEmotions(float TotalPressure, const FMythicDecisionUtility &Rules);
    void SetEmotions(uint8 Desired);


    uint64 RecordEpoch = 0;
    uint32 LastObservedRecord = 0;

    UPROPERTY(Transient)
    TObjectPtr<UMythicCognitiveBrainSubsystem> Decisions;

    UPROPERTY()
    TObjectPtr<UMythicFactionDatabase> FactionDB;

    UMythicSocialGraph *SocialGraph = nullptr;


    FMythicFactionId Faction;
    FMythicFactionId TrueFaction;
    FGameplayTag Role;
    FMythicCellCoord HomeCell;
    FMythicPersonalityFragment Personality;
    FMassEntityHandle SourceEntity;
    float PressureChannels[PressureChannelCount] = {};

    EMythicSchedulePhase CachedSchedulePhase{};

    FMythicCellCoord CachedWorkCell;


    TArray<FMythicBelief> Beliefs;
    TArray<FMythicDesire> LastDesires;
    FMythicIntention CurrentIntention;

    int32 Slot = INDEX_NONE;
    uint32 Activation = 0;
    uint8 ActiveEmotions = 0;
    bool bInitialized = false;
};
