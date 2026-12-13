
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "ActionEventSubsystem.generated.h"

class UMythicLivingWorldSubsystem;
class UMythicTerritoryGrid;

UCLASS()
class MYTHIC_API UMythicActionEventSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;

    MythicCombat::FIncidents &GetCombatIncidents() { return Incidents; }
    void SubmitAction(const FMythicActionEvent &Action);
    void ObserveViolence(const FMythicActionEvent &Action);
    void RecordViolenceDecision(const FMythicActionEvent &Action);
    TConstArrayView<FMythicViolenceDecision> GetRecentViolenceDecisions() const { return RecentViolenceDecisions; }
    TConstArrayView<FMythicFactionLawReview> GetRecentFactionLawDecisions() const { return RecentFactionLawDecisions; }


    TArray<FMythicPendingActionEvent> &GetPendingEvents() { return PendingEvents; }

    void FlushProcessedEvents();

    TArray<FMythicWitnessResult> &GetPendingWitnessResults() { return PendingWitnessResults; }

    void FlushProcessedWitnessResults();

    bool HasPendingWork() const { return PendingEvents.Num() > 0 || PendingWitnessResults.Num() > 0; }


    FMythicCrimeReportQueue& GetCrimeReportQueue() { return CrimeReports; }
    TConstArrayView<FMythicCrimeRecord> GetRecentCrimeIncidents() const { return RecentCrimeIncidents; }
    void ConfirmCrime(FMythicCrimeRecord Crime);
    float ConsumeAdditionalCrimePenalty(const FMythicCrimeRecord &Crime, float TotalPenalty);
    bool ClaimGuardDispatch(const FMythicCrimeRecord &Crime);


    float GetPerceptionMultiplier() const { return PerceptionMultiplier; }
    void SetPerceptionMultiplier(float NewMultiplier) { PerceptionMultiplier = FMath::Clamp(NewMultiplier, 0.01f, 2.0f); }

private:
    MythicCombat::FIncidents Incidents;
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
        float AppliedPenalty = 0.0f;
        bool bGuardDispatchClaimed = false;
    };

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorldSubsystem;

    UMythicLivingWorldSubsystem *ResolveLivingWorld() const;

    TArray<FMythicPendingActionEvent> PendingEvents;

    TArray<FMythicWitnessResult> PendingWitnessResults;

    FMythicCrimeReportQueue CrimeReports;
    TArray<FMythicCrimeRecord> RecentCrimeIncidents;
    TArray<FMythicViolenceDecision> RecentViolenceDecisions;
    TArray<FMythicFactionLawReview> RecentFactionLawDecisions;
    TMap<FCrimeKey, FConfirmedCrime> ConfirmedCrimes;
    TArray<FCrimeKey> ConfirmationOrder;
    int32 NextExpiredConfirmationIndex = 0;

    void AddViolenceDecision(const FMythicPendingActionEvent &Event, bool bQueuedForWitnessReview);
    void AddFactionLawReview(const FMythicPendingActionEvent &Event, const FMythicFactionLawDecision &Decision,
                            TConstArrayView<FMythicPendingActionEvent> Reports);
    void ResolveCrimeReport(const FMythicCrimeRecord &Crime, EMythicViolenceReportOutcome Outcome);
    void EnqueuePendingAction(FMythicPendingActionEvent Event);

    float PerceptionMultiplier = 1.0f;

    FMythicCellCoord ResolveActorCell(const AActor *Actor) const;

    FMythicFactionId ResolveActorFaction(const AActor *Actor) const;

    /** Credits the perpetrator's deed counter for this action, when the perpetrator is a player and a row maps it. */
    void RecordDeed(const AActor *Perpetrator, const FGameplayTag &ActionTag) const;
};

