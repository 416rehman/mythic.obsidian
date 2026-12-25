#pragma once

#include "AI/Cognition/MythicEngagement.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcFightProcessor.generated.h"

class AMythicPlayerState;
class APawn;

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
    struct FContender {
        FMassEntityHandle Entity;
        double DistanceSquared;
        int32 Target;
        bool bStriking;
        bool bReserved;
        bool bRecent;
        EMythicStrikeRole Role;
        bool bCanAct;
        EMythicEngagementAction Action = EMythicEngagementAction::Wait;
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
    FMassEntityQuery Motion;
    /** Declares what moves with a rider, so that no other processor reads it at the same time. */
    FMassEntityQuery Mounts;
    TSharedPtr<struct FMythicNpcNeighbourhood> Neighbours;
    TArray<FContender> Contenders;
    double LastDecision = -1.;
};
