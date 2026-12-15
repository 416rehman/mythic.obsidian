#pragma once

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
        double LastStrike;
        int32 Player;
    };

    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
    TArray<FContender> Contenders;
    double LastDecision = -1.;
};
