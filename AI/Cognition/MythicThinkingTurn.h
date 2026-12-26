#pragma once

#include "CoreMinimal.h"

/** Gives everybody a turn when one update can only take some of them. Next remembers who comes first in the next update. */
struct FMythicThinkingTurn {
    explicit FMythicThinkingTurn(int32& Next, int32 Budget)
        : Remaining(Budget), ResumeAt(Next), NextIndex(Next) {
        NextIndex = 0;
    }

    int32 BeginChunk(int32 Count) {
        ChunkStart = ChunkEnd;
        ChunkEnd += Count;
        return FMath::Clamp(ResumeAt - ChunkStart, 0, Count);
    }

    void Consume(int32 Index) {
        if (--Remaining == 0) {
            NextIndex = ChunkStart + Index + 1;
        }
    }

    void Finish() {
        if (NextIndex >= ChunkEnd) {
            NextIndex = 0;
        }
    }

    int32 Remaining;
private:
    int32 ResumeAt;
    int32& NextIndex;
    int32 ChunkStart = 0;
    int32 ChunkEnd = 0;
};
