#pragma once

#include "MassEntityQuery.h"
#include "MassObserverProcessor.h"
#include "MythicConditionRemovalObserver.generated.h"

UCLASS()
class UMythicConditionObserver : public UMassObserverProcessor {
    GENERATED_BODY()

public:
    UMythicConditionObserver();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

    FMassEntityQuery Conditions;
};
