#pragma once

#include "CoreMinimal.h"
#include "HierarchicalHashGrid2D.h"
#include "MassEntityQuery.h"
#include "MassObserverProcessor.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicPopulationCensusSubsystem.generated.h"

struct FMassEntityManager;
struct FMassEntityHandle;

struct MYTHIC_API FMythicWildSpeciesCount {
    uint8 SpeciesId = 0;
    int32 Count = 0;
};

struct MYTHIC_API FMythicLivestockCount {
    int32 Count = 0;
    uint16 PackId = 0;
};

struct MYTHIC_API FMythicWildCellPopulation {
    int32 Count = 0;
    TArray<FMythicWildSpeciesCount, TInlineAllocator<4>> Species;

    void Add(uint8 SpeciesId);
    void Remove(uint8 SpeciesId);
};

/**
 * Authority census of live Mass population entities: maintains incremental per-cell counts by kind,
 * the live domestic livestock list, and one shared THierarchicalHashGrid2D updated on cell moves
 * and composition observers so spawners and spatial lookups avoid full-population walks.
 */
UCLASS()
class MYTHIC_API UMythicPopulationCensusSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void OnWorldEndPlay(UWorld &InWorld) override;
    virtual void Deinitialize() override;

    /** Reconcile one entity against the census, treating any pre-move RemovedTypes as absent. */
    void SyncEntity(const FMassEntityManager &EntityManager, FMassEntityHandle Entity,
                    TConstArrayView<const UScriptStruct *> RemovedTypes = {});

    /** Remove one entity from every census table and spatial bucket. */
    void RemoveEntity(FMassEntityHandle Entity);

    /** Incrementally move a tracked entity after updating its Identity.Cell. */
    void NotifyEntityMoved(FMassEntityHandle Entity, FMythicCellCoord NewCell);

    int32 GetNpcCountAtCell(FMythicCellCoord Cell) const;
    const FMythicWildCellPopulation *FindWildCellPopulation(FMythicCellCoord Cell) const;
    const TMap<uint8, FMythicLivestockCount> *FindLivestockAnchorCounts(const FVector &Anchor) const;
    const FMythicLivestockCount *FindLivestockCount(const FVector &Anchor, uint8 SpeciesId) const;
    TConstArrayView<FMassEntityHandle> GetDomesticCreatures() const { return DomesticCreatureEntities; }

    /** Append all tracked live entities whose Chebyshev cell distance from Center is within RadiusCells. */
    void QueryCellRange(FMythicCellCoord Center, int32 RadiusCells, TArray<FMassEntityHandle> &OutEntities) const;

    int32 GetTrackedEntityCount() const { return Tracked.Num(); }

private:
    struct FTrackedEntity {
        FVector AnchorPos = FVector::ZeroVector;
        FMythicCellCoord Cell;
        FMythicCellCoord Habitat;
        uint16 PackId = 0;
        uint8 SpeciesId = 0;
        int32 DomesticSlot = INDEX_NONE;
        bool bInSpatialGrid = false;
        bool bCountedNpc = false;
        bool bWildCreature = false;
        bool bDomesticCreature = false;
    };

    void ApplyTransition(FMassEntityHandle Entity, const FTrackedEntity &Previous, FTrackedEntity &Next);
    void ResetAll();

    using FSpatialGrid = THierarchicalHashGrid2D<3, 4, FMassEntityHandle>;
    FSpatialGrid SpatialGrid{1.0f};

    TMap<FMassEntityHandle, FTrackedEntity> Tracked;
    TMap<FMythicCellCoord, int32> PatrolAndGroupNpcCellCounts;
    TMap<FMythicCellCoord, FMythicWildCellPopulation> WildCreatureCellPopulations;
    TMap<FVector, TMap<uint8, FMythicLivestockCount>> DomesticLivestockCounts;
    TArray<FMassEntityHandle> DomesticCreatureEntities;
    mutable TArray<FMassEntityHandle> QueryScratch;
};

/** Observes Mass entity lifecycle and tag transitions to keep UMythicPopulationCensusSubsystem current. */
UCLASS()
class MYTHIC_API UMythicPopulationCensusObserver : public UMassObserverProcessor {
    GENERATED_BODY()

public:
    UMythicPopulationCensusObserver();

private:
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) override;
    virtual void Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) override;

    FMassEntityQuery ObservedQuery;
};
