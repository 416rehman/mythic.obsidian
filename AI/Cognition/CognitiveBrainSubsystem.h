
#pragma once

#include "CoreMinimal.h"
#include "AI/Cognition/MythicEngagement.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Mass/EntityHandle.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "CognitiveBrainSubsystem.generated.h"

class AMythicPlayerController;
class AMythicPlayerState;
class FMythicErrands;
struct FMythicWant;
struct FMythicBrainBatch;
struct FMythicPartyMember;

UCLASS()
class MYTHIC_API UMythicCognitiveBrainSubsystem : public UMythicAuthorityWorldSubsystem, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    struct FPlayerThreat {
        FMythicEntityId Id;
        bool bKnownToHostiles = false;
    };

    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld &World) override;
    virtual void OnWorldEndPlay(UWorld &World) override;

    /** Opens the dialogue panel for a player and keeps the NPC facing them until it closes. */
    bool TalkToPlayer(AMythicPlayerController &Viewer, const FMythicEntityId &Subject);
    /** Two NPCs tell each other what they know. */
    bool ShareNews(const FMythicEntityId &First, const FMythicEntityId &Second);

    static bool CanConverse(const AMythicPlayerState *Player, const FMythicEntityId &Speaker, float *RefreshSeconds = nullptr);

    const FMythicEngagementSlots &GetEngagements() const { return Engagements; }
    EMythicEngagementAction RequestStrike(const FMythicEntityId &Attacker, const FMythicEntityId &Target,
                                         EMythicStrikeRole Role, const FPrimaryAssetId &Definition, bool bCanReserve = true);
    void ReleaseStrike(const FMythicEntityId &Attacker) { Engagements.Release(Attacker); }

    void ClosePlayerEngagements(const FMythicEntityId& Player);

    /** An NPC reached a closed door on its way. It tries the door before the next decisions. */
    void MeetDoor(const FMythicEntityId &Id, const FVector &Door) { DoorsMet.Add({Id, Door}); }

    /** Lets an NPC that noticed something decide at world time At whether to go and see, even from a post. */
    void LookInto(FMassEntityHandle Entity, const FMythicEntityId &Id, double At);
    /** Sends a predator to a body at Place that it can eat from. False when it has something else to do. */
    bool FollowScent(FMassEntityHandle Entity, const FMythicEntityId &Id, const FMythicEntityId &Body, const FVector &Place);

    /**
     * Fights and searches share the time of an update, so fights say what they expect to need in the next one. Seconds is for
     * the decision under way, and NextSeconds for the start of another when it is due by then.
     */
    void ExpectFights(double DecidedAt, double Seconds, double NextSeconds) { Fights = {DecidedAt, Seconds, NextSeconds}; }

    /** What an NPC needs for the errands that it has planned after this one. */
    TConstArrayView<FMythicWant> FindWants(const FMythicEntityId &Id) const;
    /** What an NPC is doing and what for, for a debugging view. */
    FString DescribeErrand(const FMythicEntityId &Id) const;
    /** Everything an NPC could go and do now with what it is worth, the best first, for tuning. */
    TArray<FString> ExplainErrands(const FMythicEntityId &Id) const;

    static void ShareReaction(AMythicPlayerController &Viewer, const FMythicPartyMember &Speaker, float Impact);

    static void CheckPlayerThreats(UWorld &World, TArrayView<FPlayerThreat> Players);

    static bool ShouldOverrideIntention(float BestUtility, float CurrentUtility, float Hysteresis);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicCognitiveBatchFixture;
    friend class FMythicClockSimEventReachesBeliefTest;
    friend class FMythicMassConversationTest;
    friend struct FMythicErrandTestAccess;
    float LastScore(FMassEntityHandle Entity, EMythicDesireType Type) const;
#endif
    struct FListener {
        TWeakObjectPtr<AMythicPlayerState> Player;
        double NextCheck = 0.;
    };
    struct FConversation {
        FMythicEntityId Speaker;
        TArray<FListener, TInlineAllocator<1>> Listeners;
    };
    struct FFightTime {
        double DecidedAt = 0.;
        double Seconds = 0.;
        double NextSeconds = 0.;
    };

    virtual void GatherActions(const FMythicParticipant &User, const FMythicEntityId &Subject,
        TArray<FMythicWorldActionOffer> &Offers) const override;
    virtual bool Perform(FMythicParticipant &User, const FMythicEntityId &Subject, const FMythicWorldActionOffer &Offer,
        FGameplayTag &Failure) override;

    void UpdateConversations(UWorld &World);
    void RunDue(float DeltaSeconds);

    TPimplPtr<FMythicErrands> Errands;
    TArray<TPair<FMythicEntityId, FVector>> DoorsMet;

    TMap<FMassEntityHandle, FConversation> Conversations;
    FMythicEngagementSlots Engagements;
    FDelegateHandle RetiredHandle;
    TPimplPtr<FMythicBrainBatch> Batch;
    FFightTime Fights;
    double LastTime = 0.0;
    int32 Cursor = 0;
};
