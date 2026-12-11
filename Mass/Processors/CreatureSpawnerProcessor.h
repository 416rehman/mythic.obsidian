
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CreatureSpawnerProcessor.generated.h"

class UMythicLivingWorldSubsystem;
class UMythicTerritoryGrid;
struct FMythicCellCoord;
struct FMythicCreatureSpeciesRow;
struct FMythicSpawnPoint;

struct FMythicWildSpeciesCount {
    uint8 SpeciesId = 0;
    int32 Count = 0;
};

UCLASS()
class MYTHIC_API UMythicCreatureSpawnerProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicCreatureSpawnerProcessor();

    static int32 ComputeCreatureTargetDensity(int32 MaxCreaturesPerBiomeCell, float DensityScale, int32 SystemCap);
    static bool IsLivestockSpeciesEligible(const FMythicSpawnPoint &Anchor, const FMythicCreatureSpeciesRow &Species);
    static const FMythicCreatureSpeciesRow *PickWildSpecies(TConstArrayView<const FMythicCreatureSpeciesRow *> Eligible,
        TConstArrayView<FMythicWildSpeciesCount> Population, float Carrion, const FRandomStream &Stream);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    FMassEntityQuery ExistingCreatureQuery;

    float TimeSinceLastTick = 0.0f;

    uint32 SpawnCounter = 0;
    uint32 WildlifeRefillSequence = 0;
    int32 NextLivestockAnchor = 0;
};
