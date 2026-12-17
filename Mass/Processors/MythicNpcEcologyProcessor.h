
#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "MythicNpcEcologyProcessor.generated.h"

struct FMythicHabitatFragment;

struct FMythicNpcCellPressure {
    struct FEntry {
        FMythicKindId Kind;
        int32 Next;
        float Threat = 0.f;
        float Competition = 0.f;
    };

    void Reset();
    void Add(const FMythicCellCoord &Cell, FMythicKindId Kind, const FMythicKindRelations &Relations);
    const FEntry *Find(const FMythicCellCoord &Cell, FMythicKindId Kind) const;
    int32 Num() const { return Entries.Num(); }

private:
    TMap<FMythicCellCoord, int32> Heads;
    TArray<FEntry> Entries;
};

UCLASS()
class MYTHIC_API UMythicNpcEcologyProcessor : public UMassProcessor {
    GENERATED_BODY()

public:
    UMythicNpcEcologyProcessor();

    static float ComputeTerritorialAggression(float BaseAggression, bool bNearDen, float TerritorialBoost);
    static bool IsNearDen(const FMythicHabitatFragment &Habitat, const FMythicCellCoord &Cell);

protected:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

private:
    struct FThreatByCell {
        FMythicCellCoord Cell;
        float Threat;
        int32 Next;
    };

    FMythicNpcCellPressure Pressure;
    TMap<uint64, int32> GroupHeads;
    TArray<FThreatByCell> Threats;
    FMassEntityQuery HabitatQuery;

    FMassEntityQuery HydratedHabitatQuery;

    double LastRunTime = -1.0;
};
