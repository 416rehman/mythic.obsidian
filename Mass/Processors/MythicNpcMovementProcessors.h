#pragma once

#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcMovementProcessors.generated.h"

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
