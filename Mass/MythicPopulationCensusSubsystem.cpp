#include "Mass/MythicPopulationCensusSubsystem.h"

#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassObserverNotificationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPopulationCensusSubsystem)

namespace {
FBox MakeCellQueryBounds(FMythicCellCoord Center, int32 RadiusCells) {
    const double MinX = static_cast<double>(Center.X - RadiusCells) + 0.5;
    const double MinY = static_cast<double>(Center.Y - RadiusCells) + 0.5;
    const double MaxX = static_cast<double>(Center.X + RadiusCells) + 0.5;
    const double MaxY = static_cast<double>(Center.Y + RadiusCells) + 0.5;
    return FBox(FVector(MinX, MinY, -1.0), FVector(MaxX, MaxY, 1.0));
}
}

void UMythicPopulationCensusSubsystem::OnWorldEndPlay(UWorld &InWorld) {
    ResetAll();
    Super::OnWorldEndPlay(InWorld);
}

void UMythicPopulationCensusSubsystem::Deinitialize() {
    ResetAll();
    Super::Deinitialize();
}

void UMythicPopulationCensusSubsystem::ResetAll() {
    SpatialGrid.Reset();
    Tracked.Reset();
    Patrols.Reset();
    LivePacks.Reset();
    Bodies.Reset();
    QueryScratch.Reset();
}

void UMythicPopulationCensusSubsystem::SyncEntity(const FMassEntityManager &EntityManager, FMassEntityHandle Entity,
                                                  TConstArrayView<const UScriptStruct *> RemovedTypes) {
    if (!Entity.IsSet() || !EntityManager.IsEntityValid(Entity)) {
        RemoveEntity(Entity);
        return;
    }

    const bool bIdentityRemoved = RemovedTypes.Contains(StaticStruct<FMythicIdentityFragment>());
    const bool bHasDead = !RemovedTypes.Contains(FMythicDeadTag::StaticStruct())
        && EntityManager.DoesEntityHaveElement<FMythicDeadTag>(Entity);
    const FMythicIdentityFragment *Identity = bIdentityRemoved
        ? nullptr
        : EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    if (!Identity || bHasDead) {
        RemoveEntity(Entity);
        return;
    }

    const bool bHasSignificance = !RemovedTypes.Contains(FMythicSignificanceFragment::StaticStruct())
        && EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(Entity) != nullptr;
    const bool bHasNPCTag = !RemovedTypes.Contains(FMythicNPCTag::StaticStruct())
        && EntityManager.DoesEntityHaveElement<FMythicNPCTag>(Entity);
    const bool bHasEncounterTag = !RemovedTypes.Contains(FMythicEncounterEntityTag::StaticStruct())
        && EntityManager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Entity);
    const bool bHasDebugTag = !RemovedTypes.Contains(FMythicDebugNpcTag::StaticStruct())
        && EntityManager.DoesEntityHaveElement<FMythicDebugNpcTag>(Entity);
    const FMythicHabitatFragment *Habitat = RemovedTypes.Contains(FMythicHabitatFragment::StaticStruct())
        ? nullptr
        : EntityManager.GetFragmentDataPtr<FMythicHabitatFragment>(Entity);

    FTrackedEntity Next;
    Next.Id = Identity->GetEntityId();
    Next.Cell = Identity->Cell;
    Next.bInSpatialGrid = true;
    if (bHasSignificance && bHasNPCTag && !bHasDebugTag && !bHasEncounterTag) {
        if (!RemovedTypes.Contains(FMythicSoldierTag::StaticStruct()) && EntityManager.DoesEntityHaveElement<FMythicSoldierTag>(Entity)) {
            Next.Post = EPost::Soldier;
        } else if (!RemovedTypes.Contains(FMythicTravelerTag::StaticStruct()) && EntityManager.DoesEntityHaveElement<FMythicTravelerTag>(Entity)
            && (RemovedTypes.Contains(FMythicTravelerFragment::StaticStruct()) || !EntityManager.DoesEntityHaveElement<FMythicTravelerFragment>(Entity))) {
            Next.Post = EPost::Passerby;
        }
        if (Next.Post != EPost::None) Next.Faction = Identity->GetFaction();
    }
    if (!bHasDebugTag && !bHasEncounterTag && bHasNPCTag && Habitat && !Habitat->bPlayerOwned) {
        Next.Member = Identity->GetEntityId();
        Next.PackId = Habitat->PackId;
    }

    FTrackedEntity *Existing = Tracked.Find(Entity);
    const FTrackedEntity Previous = Existing ? *Existing : FTrackedEntity{};
    if (Existing && Previous.bInSpatialGrid == Next.bInSpatialGrid
        && Previous.Id == Next.Id && Previous.Cell == Next.Cell
        && Previous.Post == Next.Post && Previous.Faction == Next.Faction
        && Previous.Member == Next.Member && Previous.PackId == Next.PackId) {
        return;
    }

    ApplyTransition(Entity, Previous, Next);
    Tracked.Add(Entity, Next);
}

void UMythicPopulationCensusSubsystem::RemoveEntity(FMassEntityHandle Entity) {
    FTrackedEntity Previous;
    if (!Tracked.RemoveAndCopyValue(Entity, Previous)) {
        return;
    }
    FTrackedEntity Empty;
    ApplyTransition(Entity, Previous, Empty);
}

void UMythicPopulationCensusSubsystem::ApplyTransition(FMassEntityHandle Entity, const FTrackedEntity &Previous, const FTrackedEntity &Next) {
    if (Previous.bInSpatialGrid != Next.bInSpatialGrid || (Previous.bInSpatialGrid && Previous.Cell != Next.Cell)) {
        if (Previous.bInSpatialGrid) {
            SpatialGrid.Remove(Entity, FSpatialGrid::FCellLocation(Previous.Cell.X, Previous.Cell.Y, 0));
        }
        if (Next.bInSpatialGrid) {
            SpatialGrid.Add(Entity, FSpatialGrid::FCellLocation(Next.Cell.X, Next.Cell.Y, 0));
        }
    }

    if (Previous.Post != Next.Post || Previous.Cell != Next.Cell || Previous.Faction != Next.Faction) {
        if (Previous.Post != EPost::None) {
            const FPostKey Key(Previous.Cell, Previous.Faction);
            auto& Patrol = Patrols.FindChecked(Key);
            if (Previous.Post == EPost::Soldier) --Patrol.Soldiers;
            else --Patrol.Passersby;
            if (!Patrol.Soldiers && !Patrol.Passersby) Patrols.Remove(Key);
        }
        if (Next.Post != EPost::None) {
            auto& Patrol = Patrols.FindOrAdd(FPostKey(Next.Cell, Next.Faction));
            if (Next.Post == EPost::Soldier) ++Patrol.Soldiers;
            else ++Patrol.Passersby;
        }
    }

    if (Previous.Id != Next.Id) {
        if (Bodies.FindRef(Previous.Id) == Entity) Bodies.Remove(Previous.Id);
        if (Next.Id.IsValid()) Bodies.Add(Next.Id, Entity);
    }
    if (Previous.Member != Next.Member || Previous.PackId != Next.PackId) {
        if (Previous.Member.IsValid()) LivePacks.Remove(Previous.Member);
        if (Next.Member.IsValid()) LivePacks.Add(Next.Member, Next.PackId);
    }
}

void UMythicPopulationCensusSubsystem::NotifyEntityMoved(FMassEntityHandle Entity, FMythicCellCoord NewCell) {
    FTrackedEntity *Existing = Tracked.Find(Entity);
    if (!Existing) {
        if (const UWorld *World = GetWorld()) {
            if (const UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>()) {
                SyncEntity(Mass->GetEntityManager(), Entity);
            }
        }
        return;
    }
    if (Existing->Cell == NewCell) {
        return;
    }

    const FTrackedEntity Previous = *Existing;
    FTrackedEntity Next = *Existing;
    Next.Cell = NewCell;
    ApplyTransition(Entity, Previous, Next);
    *Existing = Next;
}

UMythicPopulationCensusSubsystem::FPatrol UMythicPopulationCensusSubsystem::PatrolAt(
    FMythicCellCoord Cell, FMythicFactionId Faction) const {
    return Patrols.FindRef(FPostKey(Cell, Faction));
}

void UMythicPopulationCensusSubsystem::QueryCellRange(FMythicCellCoord Center, int32 RadiusCells,
                                                      TArray<FMassEntityHandle> &OutEntities) const {
    if (RadiusCells < 0 || Tracked.IsEmpty()) {
        return;
    }

    QueryScratch.Reset();
    const FBox Bounds = MakeCellQueryBounds(Center, RadiusCells);
    if (2 * RadiusCells + 1 <= FSpatialGrid::LevelRatio) {
        SpatialGrid.QuerySmall(Bounds, QueryScratch);
    } else {
        SpatialGrid.Query(Bounds, QueryScratch);
    }

    OutEntities.Reserve(OutEntities.Num() + QueryScratch.Num());
    for (const FMassEntityHandle Candidate : QueryScratch) {
        if (const FTrackedEntity *Entry = Tracked.Find(Candidate)) {
            if (FMath::Abs(Entry->Cell.X - Center.X) <= RadiusCells
                && FMath::Abs(Entry->Cell.Y - Center.Y) <= RadiusCells) {
                OutEntities.Add(Candidate);
            }
        }
    }
}

UMythicPopulationCensusObserver::UMythicPopulationCensusObserver() : ObservedQuery(*this) {
    ObservedTypes = {
        FMythicIdentityFragment::StaticStruct(),
        FMythicConditionFragment::StaticStruct(),
        FMythicSignificanceFragment::StaticStruct(),
        FMythicHabitatFragment::StaticStruct(),
        FMythicDeadTag::StaticStruct(),
        FMythicNPCTag::StaticStruct(),
        FMythicSoldierTag::StaticStruct(),
        FMythicTravelerTag::StaticStruct(),
        FMythicTravelerFragment::StaticStruct(),
        FMythicDebugNpcTag::StaticStruct(),
        FMythicEncounterEntityTag::StaticStruct()
    };
    ObservedOperations = EMassObservedOperationFlags::Add | EMassObservedOperationFlags::Remove;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
}

void UMythicPopulationCensusObserver::ConfigureQueries(const TSharedRef<FMassEntityManager> &) {
    ObservedQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

void UMythicPopulationCensusObserver::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    UWorld *World = EntityManager.GetWorld();
    const FMassObserverExecutionContext *Event = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>();
    if (!World || !Event) {
        return;
    }

    UMythicPopulationCensusSubsystem *Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>();
    if (!Census) {
        return;
    }

    const EMassObservedOperation ObservedOperation = Event->GetOperationType();
    const TConstArrayView<const UScriptStruct *> ChangedTypes = Event->GetTypesInOperation();
    const bool bDestroy = ObservedOperation == EMassObservedOperation::DestroyEntity;
    const bool bIdentityRemoved = ObservedOperation == EMassObservedOperation::RemoveElement
        && ChangedTypes.Contains(StaticStruct<FMythicIdentityFragment>());

    if (bDestroy || bIdentityRemoved) {
        ObservedQuery.ForEachEntityChunk(Context, [Census](FMassExecutionContext &Chunk) {
            for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
                Census->RemoveEntity(Chunk.GetEntity(Index));
            }
        });
        return;
    }

    const TConstArrayView<const UScriptStruct *> RemovedTypes = (ObservedOperation == EMassObservedOperation::RemoveElement)
        ? ChangedTypes
        : TConstArrayView<const UScriptStruct *>();

    ObservedQuery.ForEachEntityChunk(Context, [&EntityManager, Census, RemovedTypes](FMassExecutionContext &Chunk) {
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            Census->SyncEntity(EntityManager, Chunk.GetEntity(Index), RemovedTypes);
        }
    });
}
