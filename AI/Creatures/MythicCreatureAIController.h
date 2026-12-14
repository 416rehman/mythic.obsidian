#pragma once

#include "AI/NPCs/MythicAIController.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "MythicCreatureAIController.generated.h"

class AMythicCreatureCharacter;

UENUM(BlueprintType)
enum class EMythicEncounterMode : uint8 {
    Idle,
    Roam,
    Regroup,
    Flee,
    Hunt,
    Defend,
    Contest,
    Confined,
    Watch,
    Avoid
};

struct FMythicEncounterUtilityInput {
    float Predation = 0.0f;
    float Threat = 0.0f;
    float Competition = 0.0f;
    float Proximity = 0.0f;
    float Approach = 0.0f;
    float Hunger = 0.0f;
    float Temperament = 1.0f;
    float Readiness = 1.0f;
    float Aggression = 0.0f;
    float Risk = 0.0f;
    float Advantage = 0.0f;
    EMythicEncounterMode PreviousMode = EMythicEncounterMode::Idle;
    bool bHomeIntrusion = false;
    bool bThreatening = false;
    bool bHitUs = false;
    bool bHitAlly = false;
    bool bOrdered = false;
    bool bReported = false;
    bool bCanEngage = false;
    bool bSeen = false;
};

struct FMythicEncounterUtilityChoice {
    EMythicEncounterMode Mode = EMythicEncounterMode::Idle;
    float Utility = 0.0f;
    float Stake = 0.0f;
};

FMythicEncounterUtilityChoice ChooseMythicEncounterUtility(const FMythicEncounterUtilityInput &Input, const FMythicEncounterTuning &Tuning);

UCLASS()
class AMythicCreatureAIController final : public AMythicAIController {
    GENERATED_BODY()

public:
    AMythicCreatureAIController();
    virtual ETeamAttitude::Type GetTeamAttitudeTowards(const AActor &Other) const override;
    virtual void OnPossess(APawn *InPawn) override;
    virtual void OnUnPossess() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void ForceEngageTarget(AActor *Target) override;

    UFUNCTION(BlueprintPure, Category = "Mythic AI|Ecology")
    EMythicEncounterMode GetBehaviorMode() const { return Behavior; }

    UFUNCTION(BlueprintPure, Category = "Mythic AI|Ecology")
    AActor *GetBehaviorTarget() const { return BehaviorTarget.Get(); }

    float GetBehaviorUtility() const { return BehaviorUtility; }
    int32 GetBehaviorCandidateCount() const { return BehaviorCandidateCount; }
    float GetLastBehaviorHunger() const { return LastBehaviorHunger; }
    float GetLastBehaviorRisk() const { return LastBehaviorRisk; }
    float GetLastBehaviorStake() const { return LastBehaviorStake; }
    float GetLastBehaviorAdvantage() const { return LastBehaviorAdvantage; }
    float GetLastBehaviorFriendlyStrength() const { return LastBehaviorFriendlyStrength; }
    float GetLastBehaviorOpposingStrength() const { return LastBehaviorOpposingStrength; }

private:
    virtual bool ShouldRunIdleDispatch() const override { return false; }
    virtual void RunScheduledBehavior() override { EvaluateBehavior(); }
    virtual void ReleasePlayerTarget(APawn &Player) override;
    virtual void HandlePerceivedActor(AActor &Actor, const FAIStimulus &Stimulus) override;

    void ScheduleBehavior(float Delay);
    void EvaluateBehavior();
    void CommitBehavior(AMythicCreatureCharacter &Creature, EMythicEncounterMode Mode, APawn *Target, float Utility);
    void Watch(AMythicCreatureCharacter &Creature, const FVector &Position);
    void TryRoam(AMythicCreatureCharacter &Creature, double Now);
    void TryRetreat(AMythicCreatureCharacter &Creature, double Now, const FVector &AwayDirection,
                    TConstArrayView<FVector> ThreatPositions);
    void TryPursue(AMythicCreatureCharacter &Creature, APawn &Target, double Now);
    void OrientForMovement(AMythicCreatureCharacter &Creature);

    FVector RoamOrigin = FVector::ZeroVector;
    FVector FleeThreatLocation = FVector::ZeroVector;
    FVector RetreatHeading = FVector::ZeroVector;
    FVector LastKnownThreatLocation = FVector::ZeroVector;
    FVector RecentAggressorLocation = FVector::ZeroVector;
    FVector OrderLocation = FVector::ZeroVector;
    TWeakObjectPtr<APawn> BehaviorTarget;
    TWeakObjectPtr<APawn> RecentAggressor;
    TWeakObjectPtr<APawn> OrderedTarget;
    FMythicEntityId BehaviorTargetId;
    FMythicEntityId RecentAggressorId;
    FMythicEntityId OrderedTargetId;
    double AggressorUntil = 0.0;
    double OrderUntil = 0.0;
    double FleeMemoryUntil = 0.0;
    double NextRoamAt = 0.0;
    double NextPathAt = 0.0;
    EMythicEncounterMode Behavior = EMythicEncounterMode::Idle;
    float BehaviorUtility = 0.0f;
    float LastBehaviorHunger = 0.0f;
    float LastBehaviorRisk = 0.0f;
    float LastBehaviorStake = 0.0f;
    float LastBehaviorAdvantage = 0.0f;
    float LastBehaviorFriendlyStrength = 0.0f;
    float LastBehaviorOpposingStrength = 0.0f;
    int32 BehaviorCandidateCount = 0;
    bool bMoveRequested = false;
    // Seeded from the NPC's entity id, so its thinking rhythm is its own and repeats across runs.
    FRandomStream BehaviorRandom;
};
