#pragma once

#include "CoreMinimal.h"

struct FCollisionQueryParams;

/**
 * Asks whether walls and doors leave a clear view. Other threads look while the game goes on, and every answer is there one
 * frame later.
 */
class MYTHIC_API FMythicSightLines {
public:
    /** Returns the number to read the answer with. */
    int32 Add(UWorld& World, const FVector& Eye, const FVector& Aim, const FCollisionQueryParams& Query);
    /** The same with the answer right away. The game waits for the trace, so this is for tools. */
    int32 AddNow(const UWorld& World, const FVector& Eye, const FVector& Aim, const FCollisionQueryParams& Query);
    bool AreReady() const { return Answers->Open == 0; }
    /** Only once the answers are ready. */
    bool IsClear(int32 Line) const { return Answers->Clear[Line]; }

private:
    struct FAnswers {
        TBitArray<> Clear;
        int32 Open = 0;
    };

    /** The world still answers into this after somebody stopped waiting for it. */
    TSharedRef<FAnswers> Answers = MakeShared<FAnswers>();
};
