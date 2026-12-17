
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
class APawn;
struct FMythicMoralAction;
struct FMythicBelief;

class UMythicPersistentNPCRegistry;

UCLASS()
class MYTHIC_API UMythicPartySubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Deinitialize() override;
    virtual void PostInitialize() override;
    virtual void OnWorldBeginPlay(UWorld &InWorld) override;

    EMythicPartyOffer GetOffer(const AMythicPlayerState &Leader, const FMythicEntityId &Id) const;
    bool AnswerOffer(const AMythicPlayerState &Leader, const FMythicEntityId &Id, EMythicPartyOffer Expected);


    bool AddCompanion(const FString &PlayerKey, const FMythicEntityId &Id);

    static bool AnyPartyContainsEntityIdentity(
        const TMap<FString, TArray<FMythicPartyMember>> &AllParties,
        const FMythicEntityId &EntityId);

    /** Returns true when any live or save-restored party slot durably owns this canonical person. */
    bool ReferencesEntityIdentity(const FMythicEntityId &EntityId) const {
        return CompanionByEntityId.Contains(EntityId);
    }

    bool RemoveCompanion(const FString &PlayerKey, const FMythicEntityId &Id);
    bool RemoveCompanionFromAnyParty(const FMythicEntityId &Id);

    /** Borrow the existing leader key until the next roster edit. */
    const FString *FindLeaderKey(const FMythicEntityId &CompanionEntityId) const;
    FMythicNpcMemory *FindMemory(const FMythicEntityId &Id);
    uint64 GetBindingRevision() const { return BindingRevision; }

    TConstArrayView<FMythicPartyMember> PartyView(const FString &PlayerKey) const;
    static bool ShouldShareBelief(const FMythicBelief &Belief, int32 MaxHops);

    static float ComputeLoyaltyDelta(EMythicMoralSeverity Severity, float MercyAxisValue, float TendWeight);

    static float ComputeRestedLoyalty(float CurrentLoyalty, float Recovery);
    static float ComputeDecayedBetrayal(float CurrentPressure, float Decay);

    static float ComputeBetrayalPressureGain(float LoyaltyDelta, float TriggerDelta, float Multiplier);

    static void SerializeBelief(FArchive &Ar, FMythicBelief &Belief);

    APawn *GetLeaderPawn(const FString &PlayerKey) const;

    bool IsCompanionEntity(FMassEntityHandle Entity) const;


    int32 IssueOrders(const FString &PlayerKey,
        EMythicCompanionOrder Order, const FVector &Location = FVector::ZeroVector, FMythicEntityId Target = {});
    void UpdateRoutes(FMassEntityManager &Manager);

    static float ComputeForcedComplianceGain(float LoyaltyDelta, float TriggerDelta, float BaseMultiplier, float ForcedComplianceScale);


    void OnPlayerAction(const FString &PlayerKey, const FGameplayTag &EventTag, const FMythicMoralAction &MoralAction);

    void EnterRestPhase(const FString &PlayerKey);

    void ExitRestPhase(const FString &PlayerKey);


    static constexpr int32 SaveVersion = 7;
    virtual void Serialize(FArchive &Ar) override;

    using FCheckpoint = TMap<FString, TArray<FMythicPartyMember>>;
    void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending, const UMythicPersistentNPCRegistry *IdentityRegistry);
    bool InstallCheckpoint(FCheckpoint &&Pending);

private:
    bool IssueCompanionOrder(const FString &PlayerKey, int32 MemberIndex, EMythicCompanionOrder Order,
        const FVector &Location, const FMythicEntityId &Target);
    void OnDaytimeChanged(EDayTime PrevDayTime, EDayTime NewDayTime);
    TWeakObjectPtr<UMythicClockSubsystem> BoundClock;

    void PropagateBeliefs(const FString &PlayerKey);

    float EvaluateLoyaltyImpact(const FMythicPartyMember &Member, const FMythicMoralAction &MoralAction) const;

    void CheckCompanionThresholds(const FString &PlayerKey, int32 MemberIndex);

    void HandleCompanionDeparture(const FString &PlayerKey, int32 MemberIndex);

    void HandleCompanionBetrayal(const FString &PlayerKey, int32 MemberIndex);

    void RemoveMemberAt(TArray<FMythicPartyMember> &Party, int32 Index);

    void NotifyCompanionLost(const FString &PlayerKey, const FMythicPartyMember &Member, bool bBetrayed);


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

    float BeliefPropagationDecay = 0;

    int32 MaxBeliefPropagationHops = 0;


    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorld;
};
