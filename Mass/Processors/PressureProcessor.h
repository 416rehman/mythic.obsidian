
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "PressureProcessor.generated.h"

class UMythicActionEventSubsystem;

/** Turns what NPCs witnessed into feelings, and lets strong feelings spread to those around them. */
UCLASS()
class MYTHIC_API UMythicPressureProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicPressureProcessor();

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery HydratedEntityQuery;

    TWeakObjectPtr<UMythicActionEventSubsystem> CachedActionSubsystem;
};
