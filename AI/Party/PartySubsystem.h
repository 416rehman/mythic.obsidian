
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "AI/Party/MythicPartyTypes.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "PartySubsystem.generated.h"

struct FMassEntityManager;
class UMythicClockSubsystem;
class UMythicLivingWorldSubsystem;
class AMythicPlayerState;
enum class EMythicPartyOffer : uint8 { None, Standing, NeedsTags, Invite, Dismiss };
class AMythicPlayerController;
class APawn;
struct FMythicMoralAction;

class UMythicPersistentNPCRegistry;

/**
 * Who travels with whom: the companions of every player, and the players who share one party while the session is
 * cooperative. Companions are saved with the world. Who shares a party follows from who is in the world and the session rules.
 */
UCLASS()
class MYTHIC_API UMythicPartySubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    virtual void PostInitialize() override;
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;

    EMythicPartyOffer GetOffer(const AMythicPlayerState &Leader, const FMythicEntityId &Id) const;
    bool AnswerOffer(const AMythicPlayerState &Leader, const FMythicEntityId &Id, EMythicPartyOffer Expected);


    bool AddCompanion(const FMythicEntityId &LeaderId, const FMythicEntityId &Id);

    static bool AnyPartyContainsEntityIdentity(
        const TMap<FMythicEntityId, TArray<FMythicPartyMember>> &AllParties,
        const FMythicEntityId &EntityId);

    /** Returns true when any live or save-restored party slot durably owns this canonical person. */
    bool ReferencesEntityIdentity(const FMythicEntityId &EntityId) const {
        return CompanionByEntityId.Contains(EntityId);
    }

    bool RemoveCompanion(const FMythicEntityId &LeaderId, const FMythicEntityId &Id);
    bool RemoveCompanionFromAnyParty(const FMythicEntityId &Id);

    /** The player that a companion follows. Invalid for anybody else. */
    FMythicEntityId FindLeader(const FMythicEntityId &CompanionId) const;
    /** True for one person, a player and their companions, and everybody in one shared party. */
    bool AreTogether(const FMythicEntityId &A, const FMythicEntityId &B) const;
    /** Everybody else who travels with Id, players and companions, until Visit returns false. */
    void VisitPartners(const FMythicEntityId &Id, TFunctionRef<bool(const FMythicEntityId &)> Visit) const;
    /** Changes with every companion and partner that comes or goes. */
    uint64 GetBindingRevision() const { return BindingRevision; }

    void RegisterController(AMythicPlayerController *Controller);
    void UnregisterController(AMythicPlayerController *Controller);
    void NotifyPlayerReady(AMythicPlayerState *Player);
    /** Works out again who shares a party. */
    void Reconcile();
    /** PvP on dissolves the shared party even when SharedParty is on, so one switch makes players attackable. */
    static bool ShouldFormCoopParty(bool bSharedParty, bool bPvP) { return bSharedParty && !bPvP; }
    bool IsCooperative() const;
    bool IsReadyController(const AMythicPlayerController *Controller) const;
    void GetReadyControllers(TArray<AMythicPlayerController *> &Controllers) const;
    /** Called when the players who share a party have changed. */
    FSimpleMulticastDelegate OnPartnersChanged;

    TConstArrayView<FMythicPartyMember> PartyView(const FMythicEntityId &LeaderId) const;

    static float ComputeLoyaltyDelta(EMythicMoralSeverity Severity, float MercyAxisValue, float TendWeight);

    static float ComputeRestedLoyalty(float CurrentLoyalty, float Recovery);
    static float ComputeDecayedBetrayal(float CurrentPressure, float Decay);

    static float ComputeBetrayalPressureGain(float LoyaltyDelta, float TriggerDelta, float Multiplier);

    APawn *GetLeaderPawn(const FMythicEntityId &LeaderId) const;

    bool IsCompanionEntity(FMassEntityHandle Entity) const;


    int32 IssueOrders(const FMythicEntityId &LeaderId,
        EMythicCompanionOrder Order, const FVector &Location = FVector::ZeroVector, FMythicEntityId Target = {});
    void UpdateRoutes(FMassEntityManager &Manager);

    static float ComputeForcedComplianceGain(float LoyaltyDelta, float TriggerDelta, float BaseMultiplier, float ForcedComplianceScale);


    /** Companions like their leader more or less for what the leader did. */
    void OnLeaderAction(const FMythicEntityId &LeaderId, const FMythicMoralAction &MoralAction);

    void EnterRestPhase(const FMythicEntityId &LeaderId);

    void ExitRestPhase(const FMythicEntityId &LeaderId);


    static constexpr int32 SaveVersion = 9;
    virtual void Serialize(FArchive &Ar) override;

    using FCheckpoint = TMap<FMythicEntityId, TArray<FMythicPartyMember>>;
    void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending, const UMythicPersistentNPCRegistry *IdentityRegistry);
    bool InstallCheckpoint(FCheckpoint &&Pending);

private:
    bool IssueCompanionOrder(const FMythicEntityId &LeaderId, int32 MemberIndex, EMythicCompanionOrder Order,
        const FVector &Location, const FMythicEntityId &Target);
    void OnDaytimeChanged(EDayTime PrevDayTime, EDayTime NewDayTime);
    TWeakObjectPtr<UMythicClockSubsystem> BoundClock;

    struct FJoinedPlayer {
        TWeakObjectPtr<AMythicPlayerController> Controller;
        TWeakObjectPtr<AMythicPlayerState> Player;
    };
    TArray<FJoinedPlayer> Joined;
    /** Players who share one party now. */
    TArray<FMythicEntityId> Partners;
    bool bShuttingDown = false;
    bool bReconciling = false;
    bool bReconcileQueued = false;
    FTimerHandle ReconcileTimer;

    /** Everybody in the party tells the others what they know. */
    void ShareNews(TConstArrayView<FMythicPartyMember> Party);

    float EvaluateLoyaltyImpact(const FMythicPartyMember &Member, const FMythicMoralAction &MoralAction) const;

    void CheckCompanionThresholds(const FMythicEntityId &LeaderId, int32 MemberIndex);

    void HandleCompanionDeparture(const FMythicEntityId &LeaderId, int32 MemberIndex);

    void HandleCompanionBetrayal(const FMythicEntityId &LeaderId, int32 MemberIndex);

    void RemoveMemberAt(TArray<FMythicPartyMember> &Party, int32 Index);

    void NotifyCompanionLost(const FMythicEntityId &LeaderId, const FMythicPartyMember &Member, bool bBetrayed);


    bool RestoreMembers();
    FCheckpoint PlayerParties;

    TMap<FMythicEntityId, FSetElementId> CompanionByEntityId;
    uint64 BindingRevision = 0;

    void RebuildCompanionIndices();
    void ResetParties(int32 ExpectedParties = 0);

    TSet<FMassEntityHandle> CompanionEntities;

    float LoyaltyDepartureThreshold = 0.15f;

    float BetrayalThreshold = 5.0f;

    float RestLoyaltyRecovery = 0.02f;
    float RestBetrayalDecay = 0.1f;

    float BetrayalTriggerDelta = -0.1f;
    float BetrayalPressureMultiplier = 2.0f;

    float ForcedComplianceScale = 2.0f;

    float CompanionCommentaryLoyaltyDelta = 0.15f;


    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorld;
};
