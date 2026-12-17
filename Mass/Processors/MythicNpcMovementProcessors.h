#pragma once

#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcMovementProcessors.generated.h"

struct FMassMovementParameters;
struct FMythicNpcAgentFragment;

namespace MythicNpcSpawner {
    FVector SeparationOffset(const FVector& Delta, float CombinedRadius, float OtherRadius, bool bFirst);
    float PassingOffset(const FVector& Goal, const FVector& Delta, const FVector& OtherVelocity,
        float CombinedRadius, float Horizon);
    FVector IntegrateStride(const FMassMovementParameters& Gait, const FMythicNpcAgentFragment& Agent, const FVector& Previous,
        const FVector& Force, float Step, float Override);
}

UCLASS()
class MYTHIC_API UMythicNpcSteeringProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcSteeringProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
};

UCLASS()
class MYTHIC_API UMythicNpcMovementProcessor final : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcMovementProcessor();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) override;
    virtual void Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) override;

    FMassEntityQuery Agents;
};
