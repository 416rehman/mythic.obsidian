#include "Mass/MythicPopulationCensusSubsystem.h"

#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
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

void DecrementNpcCell(TMap<FMythicCellCoord, int32> &Counts, FMythicCellCoord Cell) {
    if (int32 *Found = Counts.Find(Cell)) {
        if (--(*Found) <= 0) {
            Counts.Remove(Cell);
        }
    }
}

void DecrementWildCell(TMap<FMythicCellCoord, FMythicWildCellPopulation> &Populations, FMythicCellCoord Cell, uint8 SpeciesId) {
    if (FMythicWildCellPopulation *Pop = Populations.Find(Cell)) {
        Pop->Remove(SpeciesId);
        if (Pop->Count <= 0) {
            Populations.Remove(Cell);
        }
    }
}

void DecrementDomesticCount(TMap<FVector, TMap<uint8, FMythicLivestockCount>> &Counts, const FVector &Anchor, uint8 SpeciesId) {
    if (TMap<uint8, FMythicLivestockCount> *BySpecies = Counts.Find(Anchor)) {
        if (FMythicLivestockCount *Stock = BySpecies->Find(SpeciesId)) {
            if (--Stock->Count <= 0) {
                BySpecies->Remove(SpeciesId);
            }
        }
        if (BySpecies->IsEmpty()) {
            Counts.Remove(Anchor);
        }
    }
}
}

void FMythicWildCellPopulation::Add(uint8 SpeciesId) {
    ++Count;
    if (FMythicWildSpeciesCount *Entry = Species.FindByPredicate([SpeciesId](const FMythicWildSpeciesCount &Value) {
            return Value.SpeciesId == SpeciesId;
        })) {
        ++Entry->Count;
    } else {
        Species.Add({SpeciesId, 1});
    }
}

void FMythicWildCellPopulation::Remove(uint8 SpeciesId) {
    if (Count > 0) {
        --Count;
    }
    for (int32 Index = 0; Index < Species.Num(); ++Index) {
        if (Species[Index].SpeciesId == SpeciesId) {
            if (--Species[Index].Count <= 0) {
                Species.RemoveAtSwap(Index);
            }
            break;
        }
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
    PatrolAndGroupNpcCellCounts.Reset();
    WildCreatureCellPopulations.Reset();
    DomesticLivestockCounts.Reset();
    DomesticCreatureEntities.Reset();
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
    const bool bHasDebugTag = !RemovedTypes.Contains(FMythicDebugPedTag::StaticStruct())
        && EntityManager.DoesEntityHaveElement<FMythicDebugPedTag>(Entity);
    const bool bHasCreatureTag = !RemovedTypes.Contains(FMythicCreatureTag::StaticStruct())
        && EntityManager.DoesEntityHaveElement<FMythicCreatureTag>(Entity);
    const FMythicCreatureFragment *Creature = RemovedTypes.Contains(FMythicCreatureFragment::StaticStruct())
        ? nullptr
        : EntityManager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);

    FTrackedEntity Next;
    Next.Cell = Identity->Cell;
    Next.bInSpatialGrid = true;
    Next.bCountedNpc = bHasSignificance && bHasNPCTag && !bHasEncounterTag;
    if (!bHasDebugTag && bHasCreatureTag && Creature && !Creature->bPlayerOwned) {
        Next.SpeciesId = Creature->SpeciesId;
        Next.PackId = Creature->PackId;
        if (Creature->IsDomestic()) {
            Next.bDomesticCreature = true;
            Next.AnchorPos = Identity->SpawnOverridePos;
        } else {
            Next.bWildCreature = true;
        }
    }

    FTrackedEntity *Existing = Tracked.Find(Entity);
    const FTrackedEntity Previous = Existing ? *Existing : FTrackedEntity{};
    if (Existing && Previous.bInSpatialGrid == Next.bInSpatialGrid
        && Previous.Cell == Next.Cell
        && Previous.bCountedNpc == Next.bCountedNpc
        && Previous.bWildCreature == Next.bWildCreature
        && Previous.bDomesticCreature == Next.bDomesticCreature
        && Previous.SpeciesId == Next.SpeciesId
        && Previous.PackId == Next.PackId
        && Previous.AnchorPos == Next.AnchorPos) {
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

void UMythicPopulationCensusSubsystem::ApplyTransition(FMassEntityHandle Entity, const FTrackedEntity &Previous, FTrackedEntity &Next) {
    if (Previous.bInSpatialGrid != Next.bInSpatialGrid || (Previous.bInSpatialGrid && Previous.Cell != Next.Cell)) {
        if (Previous.bInSpatialGrid) {
            SpatialGrid.Remove(Entity, FSpatialGrid::FCellLocation(Previous.Cell.X, Previous.Cell.Y, 0));
        }
        if (Next.bInSpatialGrid) {
            SpatialGrid.Add(Entity, FSpatialGrid::FCellLocation(Next.Cell.X, Next.Cell.Y, 0));
        }
    }

    if (Previous.bCountedNpc != Next.bCountedNpc || (Previous.bCountedNpc && Previous.Cell != Next.Cell)) {
        if (Previous.bCountedNpc) {
            DecrementNpcCell(PatrolAndGroupNpcCellCounts, Previous.Cell);
        }
        if (Next.bCountedNpc) {
            ++PatrolAndGroupNpcCellCounts.FindOrAdd(Next.Cell);
        }
    }

    // A walk changes the spatial bucket. Only retirement frees a place in the habitat that supplied this NPC.
    if (Next.bWildCreature) Next.Habitat = Previous.bWildCreature ? Previous.Habitat : Next.Cell;
    if (Previous.bWildCreature != Next.bWildCreature || (Previous.bWildCreature && Previous.SpeciesId != Next.SpeciesId)) {
        if (Previous.bWildCreature) {
            DecrementWildCell(WildCreatureCellPopulations, Previous.Habitat, Previous.SpeciesId);
        }
        if (Next.bWildCreature) {
            WildCreatureCellPopulations.FindOrAdd(Next.Habitat).Add(Next.SpeciesId);
        }
    }

    if (Previous.bDomesticCreature && Next.bDomesticCreature) {
        Next.DomesticSlot = Previous.DomesticSlot;
        if (Previous.AnchorPos != Next.AnchorPos || Previous.SpeciesId != Next.SpeciesId || Previous.PackId != Next.PackId) {
            DecrementDomesticCount(DomesticLivestockCounts, Previous.AnchorPos, Previous.SpeciesId);
            FMythicLivestockCount &Stock = DomesticLivestockCounts.FindOrAdd(Next.AnchorPos).FindOrAdd(Next.SpeciesId);
            ++Stock.Count;
            if (Next.PackId != 0) {
                Stock.PackId = Next.PackId;
            }
        }
    } else if (Previous.bDomesticCreature) {
        DecrementDomesticCount(DomesticLivestockCounts, Previous.AnchorPos, Previous.SpeciesId);
        const int32 Slot = Previous.DomesticSlot;
        if (DomesticCreatureEntities.IsValidIndex(Slot)) {
            DomesticCreatureEntities.RemoveAtSwap(Slot, 1, EAllowShrinking::No);
            if (DomesticCreatureEntities.IsValidIndex(Slot)) {
                if (FTrackedEntity *Moved = Tracked.Find(DomesticCreatureEntities[Slot])) {
                    Moved->DomesticSlot = Slot;
                }
            }
        }
        Next.DomesticSlot = INDEX_NONE;
    } else if (Next.bDomesticCreature) {
        FMythicLivestockCount &Stock = DomesticLivestockCounts.FindOrAdd(Next.AnchorPos).FindOrAdd(Next.SpeciesId);
        ++Stock.Count;
        if (Next.PackId != 0) {
            Stock.PackId = Next.PackId;
        }
        Next.DomesticSlot = DomesticCreatureEntities.Add(Entity);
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

int32 UMythicPopulationCensusSubsystem::GetNpcCountAtCell(FMythicCellCoord Cell) const {
    return PatrolAndGroupNpcCellCounts.FindRef(Cell);
}

const FMythicWildCellPopulation *UMythicPopulationCensusSubsystem::FindWildCellPopulation(FMythicCellCoord Cell) const {
    return WildCreatureCellPopulations.Find(Cell);
}

const TMap<uint8, FMythicLivestockCount> *UMythicPopulationCensusSubsystem::FindLivestockAnchorCounts(const FVector &Anchor) const {
    return DomesticLivestockCounts.Find(Anchor);
}

const FMythicLivestockCount *UMythicPopulationCensusSubsystem::FindLivestockCount(const FVector &Anchor, uint8 SpeciesId) const {
    if (const TMap<uint8, FMythicLivestockCount> *BySpecies = DomesticLivestockCounts.Find(Anchor)) {
        return BySpecies->Find(SpeciesId);
    }
    return nullptr;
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
        FMythicCreatureFragment::StaticStruct(),
        FMythicDeadTag::StaticStruct(),
        FMythicNPCTag::StaticStruct(),
        FMythicCreatureTag::StaticStruct(),
        FMythicDebugPedTag::StaticStruct(),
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
