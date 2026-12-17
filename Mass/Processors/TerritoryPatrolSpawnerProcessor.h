
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "TerritoryPatrolSpawnerProcessor.generated.h"

class UMythicLivingWorldSubsystem;
class UMythicTerritoryGrid;
class UMythicFactionDatabase;
struct FMythicCellCoord;

UCLASS()
class MYTHIC_API UMythicTerritoryPatrolSpawnerProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicTerritoryPatrolSpawnerProcessor();

    static bool IsTravelerCell(int32 FactionIndex, const FMythicCellCoord& Cell, float Chance);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    double LastRunTime = -1.0;
};
