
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

    /** Lets people see an act that the world record gets from somewhere else. */
    void ObserveViolence(const FMythicActionEvent &Action);

    /** Asks the law of every faction with a say, once for each act. SubmitAction does it for an act that nobody asked about before. */
    void Judge(FMythicActionEvent &Action) const;

    TArray<FMythicPendingActionEvent> &GetPendingEvents() { return PendingEvents; }

    void FlushProcessedEvents();
    bool HasRunnableReviews() const { return PendingEvents.Num() > WaitingForPawn; }
    void RebindWitnessClaims();

    TArray<FMythicWitnessResult> &GetPendingWitnessResults() { return PendingWitnessResults; }

    void FlushProcessedWitnessResults();

    bool HasPendingWork() const { return PendingEvents.Num() > 0 || PendingWitnessResults.Num() > 0; }


    float GetPerceptionMultiplier() const { return PerceptionMultiplier; }
    void SetPerceptionMultiplier(float NewMultiplier) { PerceptionMultiplier = FMath::Clamp(NewMultiplier, 0.01f, 2.0f); }

private:
    TSharedPtr<FMythicCombatOutcomes> CombatOutcomes;
    MythicCombat::FIncidents Incidents;
    MythicCombat::FLifeStore LifeStates;
    enum class EDelivery : uint8 { Record, WitnessesOnly };
    void DispatchAction(const FMythicActionEvent &Action, EDelivery Delivery);
    /** Fills in who, whom and where. False for an act that happened nowhere. */
    bool Complete(FMythicActionEvent &Action) const;

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> LivingWorldSubsystem;


    friend class UMythicCausalFabric;
    void InstallWitnessClaims(TArray<FMythicPendingActionEvent> &&Restored);
    int32 UnboundClaims = 0;
    int32 WaitingForPawn = 0;
    uint64 WitnessDeadline = 0;
    void ResumeWitnessClaims(const FMythicEntityId &Player, APawn *Pawn);
    void ExpireWitnessClaims();
    void ReleaseWaiters();
    TArray<FMythicPendingActionEvent> PendingEvents;

    TArray<FMythicWitnessResult> PendingWitnessResults;

    float PerceptionMultiplier = 1.0f;


    FMythicFactionId ResolveActorFaction(const AActor *Actor) const;

    /** Credits the perpetrator's deed counter for this action, when the perpetrator is a player and a row maps it. */
    void RecordDeed(const AActor *Perpetrator, const FGameplayTag &ActionTag) const;
};

