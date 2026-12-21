#include "Debug/MythicDebugPopulation.h"

#include "AI/Mounts/MythicRiddenPawn.h"
#include "EngineUtils.h"
#include "GameFramework/SpectatorPawn.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "MassNavigationFragments.h"
#include "Player/MythicCharacter_Player.h"

bool FMythicPopulationSample::IsNpcPawn(const AActor& Actor) {
    return Actor.IsA<APawn>() && !Actor.IsA<AMythicCharacter_Player>() && !Actor.IsA<AMythicRiddenPawn>()
        && !Actor.IsA<ASpectatorPawn>();
}

int32 FMythicPopulationSample::CountNpcPawns(UWorld& World) {
    int32 Count = 0;
    for (TActorIterator<APawn> It(&World); It; ++It) Count += IsNpcPawn(**It);
    return Count;
}

FMythicPopulationSample FMythicPopulationSample::Read(FMassEntityManager& Manager, TMap<FMassEntityHandle, FVector>* Previous) {
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Query.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FMythicNpcAnimationFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);

    FMythicPopulationSample Result;
    if (UWorld* World = Manager.GetWorld()) {
        Result.NpcPawns = CountNpcPawns(*World);
    }
    TMap<FMassEntityHandle, FVector> Current;
    if (Previous) Current.Reserve(Previous->Num());
    FMassExecutionContext Context(Manager);
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const int32 Count = Chunk.GetNumEntities();
        Result.Records += Count;
        if (Chunk.DoesArchetypeHaveTag<FMythicHydratedTag>()) Result.Hydrated += Count;
        const auto Agents = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
        if (Agents.IsEmpty()) return;
        Result.Agents += Count;
        if (!Chunk.DoesArchetypeHaveTag<FMassInNavigationObstacleGridTag>()) return;
        Result.Obstacles += Count;
        const auto Animation = Chunk.GetFragmentView<FMythicNpcAnimationFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        for (int32 i = 0; i < Count; ++i) {
            Result.Resting += Animation[i].Activity == EMythicSchedulePhase::Rest;
            Result.Pending += Agents[i].Request != 0;
            Result.Queued += Agents[i].bQueued;
            if (!Previous) {
                Result.Moving += Animation[i].bMoving;
                continue;
            }
            const auto Entity = Chunk.GetEntity(i);
            const FVector Position = Transforms[i].GetTransform().GetLocation();
            Current.Add(Entity, Position);
            if (const FVector* Last = Previous->Find(Entity)) {
                const double Distance = FVector::Dist2D(*Last, Position);
                Result.DistanceMeters += Distance / 100.;
                Result.Moving += Animation[i].bMoving && Distance > 0.;
            }
        }
    });
    if (Previous) *Previous = MoveTemp(Current);
    return Result;
}
