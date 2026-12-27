#include "World/LivingWorld/Senses/MythicSightLines.h"

#include "Engine/World.h"

int32 FMythicSightLines::Add(UWorld& World, const FVector& Eye, const FVector& Aim, const FCollisionQueryParams& Query) {
    const int32 Line = Answers->Clear.Add(false);
    ++Answers->Open;
    const auto Answered = FTraceDelegate::CreateLambda([Answers = Answers, Line](const FTraceHandle&, FTraceDatum& Data) {
        Answers->Clear[Line] = Data.OutHits.IsEmpty();
        --Answers->Open;
    });
    World.AsyncLineTraceByChannel(EAsyncTraceType::Test, Eye, Aim, ECC_Visibility, Query, FCollisionResponseParams::DefaultResponseParam, &Answered);
    return Line;
}

int32 FMythicSightLines::AddNow(const UWorld& World, const FVector& Eye, const FVector& Aim, const FCollisionQueryParams& Query) {
    return Answers->Clear.Add(!World.LineTraceTestByChannel(Eye, Aim, ECC_Visibility, Query));
}
