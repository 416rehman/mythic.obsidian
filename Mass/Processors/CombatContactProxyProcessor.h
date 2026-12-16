#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "CombatContactProxyProcessor.generated.h"

UCLASS()
class MYTHIC_API UMythicCombatContactProxyProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicCombatContactProxyProcessor();

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery EntityQuery;
};
