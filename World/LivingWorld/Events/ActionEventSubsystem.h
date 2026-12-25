
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "ActionEventSubsystem.generated.h"

class APawn;
class FMythicCombatOutcomes;
class UMythicLivingWorldSubsystem;
class UMythicTerritoryGrid;

UCLASS()
class MYTHIC_API UMythicActionEventSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    FMythicCombatOutcomes *GetCombatOutcomes() const { return CombatOutcomes.Get(); }

    MythicCombat::FIncidents &GetCombatIncidents() { return Incidents; }
    MythicCombat::FLifeStore &GetCombatLifeStates() { return LifeStates; }
    const MythicCombat::FLifeStore &GetCombatLifeStates() const { return LifeStates; }
    void SubmitAction(const FMythicActionEvent &Action);
    void ObserveViolence(const FMythicActionEvent &Action);
    void RecordViolenceDecision(const FMythicActionEvent &Action);
    TConstArrayView<FMythicViolenceDecision> GetRecentViolenceDecisions() const { return RecentViolenceDecisions; }
    TConstArrayView<FMythicFactionLawReview> GetRecentFactionLawDecisions() const { return RecentFactionLawDecisions; }


    TArray<FMythicPendingActionEvent> &GetPendingEvents() { return PendingEvents; }

    void FlushProcessedEvents();
    bool HasRunnableReviews() const { return PendingEvents.Num() > WaitingForPawn; }
    void RebindWitnessClaims();

    TArray<FMythicWitnessResult> &GetPendingWitnessResults() { return PendingWitnessResults; }

    void FlushProcessedWitnessResults();

    bool HasPendingWork() const { return PendingEvents.Num() > 0 || PendingWitnessResults.Num() > 0; }


    FMythicCrimeReportQueue& GetCrimeReportQueue() { return CrimeReports; }
    void RetireCrimeReports();
    TConstArrayView<FMythicCrimeRecord> GetRecentCrimeIncidents() const { return RecentCrimeIncidents; }
    void ConfirmCrime(FMythicCrimeRecord Crime, const FMythicWitnessClaim &Claim = {});
    float ConsumeAdditionalCrimePenalty(const FMythicCrimeRecord &Crime, float TotalPenalty);
    bool ClaimGuardDispatch(const FMythicCrimeRecord &Crime);


    float GetPerceptionMultiplier() const { return PerceptionMultiplier; }
    void SetPerceptionMultiplier(float NewMultiplier) { PerceptionMultiplier = FMath::Clamp(NewMultiplier, 0.01f, 2.0f); }

private:
    TSharedPtr<FMythicCombatOutcomes> CombatOutcomes;
    MythicCombat::FIncidents Incidents;
    MythicCombat::FLifeStore LifeStates;
    enum class EDelivery : uint8 { Record, WitnessesOnly };
    void DispatchAction(const FMythicActionEvent &Action, EDelivery Delivery);
    struct FCrimeKey {
        FGuid IncidentId;
        uint8 FactionIndex;

        bool operator==(const FCrimeKey &) const = default;

        friend uint32 GetTypeHash(const FCrimeKey &Key) {
            return HashCombine(GetTypeHash(Key.IncidentId), GetTypeHash(Key.FactionIndex));
        }
    };

    struct FConfirmedCrime {
        EMythicCrimeKind Kind = EMythicCrimeKind::None;
        FMythicEntityId SubjectEntityId;
        FString PerpPlayerKey;
        FMythicEntityId PerpEntityId;
        float AppliedPenalty = 0.0f;
        bool bGuardDispatchClaimed = false;
    };

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorldSubsystem;


    friend class UMythicCausalFabric;
    void InstallWitnessClaims(TArray<FMythicPendingActionEvent> &&Restored);
    int32 UnboundClaims = 0;
    int32 WaitingForPawn = 0;
    uint64 WitnessDeadline = 0;
    void ResumeWitnessClaims(const FString &PlayerKey, APawn *Pawn);
    void ExpireWitnessClaims();
    void ReleaseWaiters();
    TArray<FMythicPendingActionEvent> PendingEvents;

    TArray<FMythicWitnessResult> PendingWitnessResults;

    FMythicCrimeReportQueue CrimeReports;
    TArray<FMythicCrimeRecord> RecentCrimeIncidents;
    TArray<FMythicViolenceDecision> RecentViolenceDecisions;
    TArray<FMythicFactionLawReview> RecentFactionLawDecisions;
    TMap<FCrimeKey, FConfirmedCrime> ConfirmedCrimes;

    void AddViolenceDecision(const FMythicPendingActionEvent &Event, bool bQueuedForWitnessReview);
    void AddFactionLawReview(const FMythicPendingActionEvent &Event, const FMythicFactionLawDecision &Decision,
                            TConstArrayView<FMythicPendingActionEvent> Reports);
    /** The open case for this offence, or null when Crime names somebody or something else. */
    FConfirmedCrime *FindCase(const FMythicCrimeRecord &Crime);
    void ResolveCrimeReport(const FMythicCrimeRecord &Crime, EMythicViolenceReportOutcome Outcome);

    float PerceptionMultiplier = 1.0f;

    FMythicCellCoord ResolveActorCell(const AActor *Actor) const;

    FMythicFactionId ResolveActorFaction(const AActor *Actor) const;

    /** Credits the perpetrator's deed counter for this action, when the perpetrator is a player and a row maps it. */
    void RecordDeed(const AActor *Perpetrator, const FGameplayTag &ActionTag) const;
};

