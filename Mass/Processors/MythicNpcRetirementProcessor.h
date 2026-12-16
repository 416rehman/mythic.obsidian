#pragma once

#include "CoreMinimal.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MythicNpcRetirementProcessor.generated.h"

UCLASS()
class MYTHIC_API UMythicNpcRetirementProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcRetirementProcessor();

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
    virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
    FMassEntityQuery Deaths;
};
