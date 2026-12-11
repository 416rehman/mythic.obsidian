#pragma once

#include "AI/NPCs/MythicAIController.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicCreatureAIController.generated.h"

class AMythicCreatureCharacter;

UENUM(BlueprintType)
enum class EMythicCreatureBehaviorMode : uint8 {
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

struct FMythicCreatureEncounterInput {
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
    EMythicCreatureBehaviorMode PreviousMode = EMythicCreatureBehaviorMode::Idle;
    bool bHomeIntrusion = false;
    bool bThreatening = false;
    bool bHitUs = false;
    bool bHitAlly = false;
    bool bOrdered = false;
    bool bReported = false;
    bool bCanEngage = false;
    bool bSeen = false;
};

struct FMythicCreatureEncounterChoice {
    EMythicCreatureBehaviorMode Mode = EMythicCreatureBehaviorMode::Idle;
    float Utility = 0.0f;
    float Stake = 0.0f;
};

FMythicCreatureEncounterChoice ChooseMythicCreatureEncounter(const FMythicCreatureEncounterInput &Input);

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
    EMythicCreatureBehaviorMode GetBehaviorMode() const { return Behavior; }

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
    virtual void HandlePerceivedActor(AActor &Actor, const FAIStimulus &Stimulus) override;
    virtual void ReactToAcceptedHit(APawn &Attacker) override;

    void ScheduleBehavior(float Delay);
    void EvaluateBehavior();
    void CommitBehavior(AMythicCreatureCharacter &Creature, EMythicCreatureBehaviorMode Mode, APawn *Target, float Utility);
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
    TArray<AActor *> SeenActors;
    double AggressorUntil = 0.0;
    double OrderUntil = 0.0;
    double FleeMemoryUntil = 0.0;
    double NextRoamAt = 0.0;
    double NextPathAt = 0.0;
    EMythicCreatureBehaviorMode Behavior = EMythicCreatureBehaviorMode::Idle;
    float BehaviorUtility = 0.0f;
    float LastBehaviorHunger = 0.0f;
    float LastBehaviorRisk = 0.0f;
    float LastBehaviorStake = 0.0f;
    float LastBehaviorAdvantage = 0.0f;
    float LastBehaviorFriendlyStrength = 0.0f;
    float LastBehaviorOpposingStrength = 0.0f;
    int32 BehaviorCandidateCount = 0;
    bool bMoveRequested = false;
    FTimerHandle BehaviorTimer;
};
