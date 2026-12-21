
#pragma once

#include "CoreMinimal.h"
#include "AI/Cognition/MythicEngagement.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Mass/EntityHandle.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "CognitiveBrainSubsystem.generated.h"

class AMythicPlayerController;
class AMythicPlayerState;
struct FMythicBrainBatch;
struct FMythicPartyMember;

UCLASS()
class MYTHIC_API UMythicCognitiveBrainSubsystem : public UMythicAuthorityWorldSubsystem, public IMythicContextActionProvider {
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

    void ClosePlayerEngagements(const FMythicEntityId& Player);

    static void Remember(TArray<FMythicBelief> &Beliefs, const FMythicBelief &Belief);
    static void ShareReaction(AMythicPlayerController &Viewer, const FMythicPartyMember &Speaker, float Impact);

    static void CheckPlayerThreats(UWorld &World, TArrayView<FPlayerThreat> Players);

    static float DecayBeliefConfidence(float Confidence, float DecayRate, double DeltaSeconds);

    static bool ShouldOverrideIntention(float BestUtility, float CurrentUtility, float Hysteresis);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicCognitiveBatchFixture;
    friend class FMythicClockSimEventReachesBeliefTest;
    friend class FMythicMassConversationTest;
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

    void UpdateConversations(UWorld &World);
    void RunDue(float DeltaSeconds);

    TMap<FMassEntityHandle, FConversation> Conversations;
    FMythicEngagementSlots Engagements;
    FDelegateHandle RetiredHandle;
    TPimplPtr<FMythicBrainBatch> Batch;
    double LastTime = 0.0;
    int32 Cursor = 0;
};
