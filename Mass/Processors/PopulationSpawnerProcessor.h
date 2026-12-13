
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "PopulationSpawnerProcessor.generated.h"

UCLASS()
class MYTHIC_API UMythicPopulationSpawnerProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicPopulationSpawnerProcessor();

    static int32 ComputeTargetDensity(int32 SettlementMaxDensity, int32 SystemMaxPerCell, int32 FactionPopulation, int32 FactionCapacity);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery ExistingNPCQuery;

    float TimeSinceLastTick = 0.0f;
    int32 NextSettlementOffset = 0;
};
