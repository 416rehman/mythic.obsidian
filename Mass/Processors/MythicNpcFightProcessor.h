#pragma once

#include "AI/Cognition/MythicEngagement.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcFightProcessor.generated.h"

class AMythicPlayerState;
class APawn;
class UMythicCognitiveBrainSubsystem;
class UMythicLivingWorldSubsystem;

class MYTHIC_API FMythicNpcArrivalQuery {
public:
    FMythicNpcArrivalQuery(const AMythicPlayerState& Player, TConstArrayView<APawn*> Allies,
        const FVector& Origin, double Extent);
    ~FMythicNpcArrivalQuery();

    bool IsConcealed(const FVector& Center, double& Proximity) const;

private:
    struct FSurvey;
    TUniquePtr<FSurvey> Survey;
};

UCLASS()
class MYTHIC_API UMythicNpcFightProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcFightProcessor();

private:
    /** What the processor does next for the decision that is under way, or Read when it waits for the next one. */
    enum class EStage : uint8 { Read, Rank, Act, Count };
    struct FContender {
        FMassEntityHandle Entity;
        FMythicEntityId Attacker;
        double DistanceSquared = 0.;
        int32 Target = INDEX_NONE;
        bool bStriking = false;
        bool bGivesUpTurn = false;
        bool bReserved = false;
        bool bRecent = false;
        EMythicStrikeRole Role = EMythicStrikeRole::Melee;
        bool bCanAct = false;
        EMythicEngagementAction Action = EMythicEngagementAction::Wait;
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;
    /** Notes the state of everybody who can take part in a fight. */
    void Read(FMassExecutionContext& Context, const UMythicLivingWorldSubsystem& Living, double Now);
    /** Finds out for every NPC whom it would fight, flee or avoid. */
    void Rank(const FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living, double Now);
    /** Lets every NPC act on what the ranking found. */
    void Act(FMassEntityManager& Manager, FMassExecutionContext& Context, UMythicLivingWorldSubsystem* Living,
        UMythicCognitiveBrainSubsystem* Brain, double Now);

    FMassEntityQuery Agents;
    TSharedPtr<struct FMythicNpcNeighbourhood> Neighbours;
    TArray<FContender> Contenders;
    double LastDecision = -1.;
    EStage Stage = EStage::Read;
    /** How long each stage took the last time. */
    double StageSeconds[static_cast<int32>(EStage::Count)] = {};
};
