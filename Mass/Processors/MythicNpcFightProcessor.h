#pragma once

#include "AI/Cognition/MythicEngagement.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcFightProcessor.generated.h"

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
        EMythicEngagementAction Action = EMythicEngagementAction::Wait;
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
    TSharedPtr<struct FMythicNpcNeighbourhood> Neighbours;
    TArray<FContender> Contenders;
    double LastDecision = -1.;
};
