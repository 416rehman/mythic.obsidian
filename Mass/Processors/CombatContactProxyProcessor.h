#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "CombatContactProxyProcessor.generated.h"

/**
 * Syncs pooled physics contact proxies for stationary or combat-engaged unembodied
 * Mass combatants near active players using FMythicMassViewers::Read.
 */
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
