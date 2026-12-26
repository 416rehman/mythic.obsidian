#include "Mass/MythicNpcBlocks.h"

#include "Async/ParallelFor.h"
#include "MassArchetypeTypes.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "Settings/MythicPopulationSettings.h"

FMythicNpcBlocks::FMythicNpcBlocks(FMassEntityQuery& Query, FMassExecutionContext& InContext) : Context(InContext) {
    const int32 Size = UMythicPopulationSettings::Get().Agents.BlockSize;
    Query.ForEachEntityChunk(Context, [this, Size](FMassExecutionContext& Chunk) {
        const auto Members = Chunk.GetEntities();
        for (int32 Start = 0; Start < Members.Num(); Start += Size) {
            Blocks.Add(Members.Slice(Start, FMath::Min(Size, Members.Num() - Start)));
        }
    });
}

void FMythicNpcBlocks::ForEach(const TCHAR* Name, TFunctionRef<void(FMassExecutionContext& Block, int32 Index)> Work) const {
    const auto& Manager = Context.GetEntityManagerChecked();
    ParallelFor(Name, Blocks.Num(), 1, [this, &Manager, &Work](int32 Index) {
        const auto Members = Blocks[Index];
        FMassExecutionContext Block(Context);
        Block.SetEntityCollection(FMassArchetypeEntityCollection(Manager.GetArchetypeForEntity(Members[0]), Members,
            FMassArchetypeEntityCollection::NoDuplicates));
        Work(Block, Index);
    });
}

void FMythicNpcBlocks::ForEachChunk(const TCHAR* Name, FMassEntityQuery& Query, FMassExecutionContext& InContext,
    TFunctionRef<void(FMassExecutionContext& Chunk)> Work) {
    FMythicNpcBlocks(Query, InContext).ForEach(Name, [&Query, &Work](FMassExecutionContext& Block, int32) {
        Query.ForEachEntityChunk(Block, [&Work](FMassExecutionContext& Chunk) { Work(Chunk); });
    });
}
