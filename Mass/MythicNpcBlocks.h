#pragma once

#include "MassEntityHandle.h"

struct FMassEntityQuery;
struct FMassExecutionContext;

/** Shares a crowd between threads in blocks of about the same size. Mass hands out whole chunks, and everybody waits for the thread
 * that got the fullest one. */
class FMythicNpcBlocks {
public:
    /** Takes the chunks that pass the filter of the query. */
    FMythicNpcBlocks(FMassEntityQuery& Query, FMassExecutionContext& InContext);

    int32 Num() const { return Blocks.Num(); }
    /** Work gets a context that holds only the NPCs of its block. */
    void ForEach(const TCHAR* Name, TFunctionRef<void(FMassExecutionContext& Block, int32 Index)> Work) const;
    /** Runs Work for everybody in Query like ForEachEntityChunk does, on many threads at once. */
    static void ForEachChunk(const TCHAR* Name, FMassEntityQuery& Query, FMassExecutionContext& InContext,
        TFunctionRef<void(FMassExecutionContext& Chunk)> Work);

private:
    FMassExecutionContext& Context;
    TArray<TConstArrayView<FMassEntityHandle>, TInlineAllocator<64>> Blocks;
};
