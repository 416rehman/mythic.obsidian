#pragma once

#include "CoreMinimal.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicHabitat.h"
#include "MythicHabitatProcessor.generated.h"

class FMythicMassViewers;
class UMythicLivingWorldSubsystem;
class UMythicPopulationCensusSubsystem;
struct FMythicSpawnPoint;

struct MYTHIC_API FMythicHomeDraw {
    uint32 Seed = 0;
    int32 Size = 0;
    bool bAvailable = false;

    static FMythicHomeDraw ForCell(const FMythicCreatureSpeciesRow &Kind, FMythicCellCoord Cell, uint32 WorldSeed, float Carrion);
};

UCLASS()
class MYTHIC_API UMythicHabitatProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicHabitatProcessor();

    static bool IsLivestockEligible(const FMythicSpawnPoint &Anchor, const FMythicCreatureSpeciesRow &Kind);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    void Gather(UMythicLivingWorldSubsystem &Living, const UMythicPopulationCensusSubsystem &Census,
                const FMythicMassViewers &Viewers, double Now);
    void Retire(UMythicLivingWorldSubsystem &Living, const FMythicMassViewers &Viewers,
                FMassExecutionContext &Context, int32 Budget);

    FMassEntityQuery Members;
    TSet<FMythicCellCoord> Visited;
    TSet<FVector> Anchors;
    TMap<FMythicCellCoord, float> CarrionByCell;
    TArray<FMythicHabitatAdmission> Pending;
    uint64 SimulationRun = 0;
    int32 NextMember = 0;
    double LastRunTime = -1.;
};
