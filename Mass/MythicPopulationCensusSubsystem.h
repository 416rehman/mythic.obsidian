#pragma once

#include "CoreMinimal.h"
#include "HierarchicalHashGrid2D.h"
#include "Mass/EntityHandle.h"
#include "MassEntityQuery.h"
#include "MassObserverProcessor.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicPopulationCensusSubsystem.generated.h"

struct FMassEntityManager;
struct FMassEntityHandle;

/** Authority index of live Mass identities. Movement changes spatial interest without freeing a place at home. */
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

    struct FPatrol {
        int32 Soldiers = 0;
        int32 Passersby = 0;
    };

    FPatrol PatrolAt(FMythicCellCoord Cell, FMythicFactionId Faction) const;
    /** A solo member has pack zero. Only a missing identity needs a new projection. */
    const uint64 *FindLivePack(const FMythicEntityId &Id) const { return LivePacks.Find(Id); }

    /** The Mass entity of somebody alive, near a player or not. */
    FMassEntityHandle FindBody(const FMythicEntityId &Id) const { return Bodies.FindRef(Id); }

    /** Append all tracked live entities whose Chebyshev cell distance from Center is within RadiusCells. */
    void QueryCellRange(FMythicCellCoord Center, int32 RadiusCells, TArray<FMassEntityHandle> &OutEntities) const;

    int32 GetTrackedEntityCount() const { return Tracked.Num(); }

private:
    enum class EPost : uint8 { None, Soldier, Passerby };
    using FPostKey = TPair<FMythicCellCoord, FMythicFactionId>;
    struct FTrackedEntity {
        FMythicEntityId Id;
        FMythicEntityId Member;
        FMythicCellCoord Cell;
        uint64 PackId = 0;
        bool bInSpatialGrid = false;
        EPost Post = EPost::None;
        FMythicFactionId Faction;
    };

    void ApplyTransition(FMassEntityHandle Entity, const FTrackedEntity &Previous, const FTrackedEntity &Next);
    void ResetAll();

    using FSpatialGrid = THierarchicalHashGrid2D<3, 4, FMassEntityHandle>;
    FSpatialGrid SpatialGrid{1.0f};

    TMap<FMassEntityHandle, FTrackedEntity> Tracked;
    TMap<FPostKey, FPatrol> Patrols;
    TMap<FMythicEntityId, uint64> LivePacks;
    TMap<FMythicEntityId, FMassEntityHandle> Bodies;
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
