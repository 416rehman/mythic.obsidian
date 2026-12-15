#include "Debug/MythicDebugPopulation.h"

#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "MassNavigationFragments.h"

FMythicPopulationSample FMythicPopulationSample::Read(FMassEntityManager& Manager, TMap<FMassEntityHandle, FVector>* Previous) {
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Query.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FMythicNpcAnimationFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);

    FMythicPopulationSample Result;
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
        const bool bInGrid = Chunk.DoesArchetypeHaveTag<FMassInNavigationObstacleGridTag>();
        if (bInGrid) Result.Obstacles += Count;
        if (Chunk.DoesArchetypeHaveTag<FMythicCognitiveTag>()) {
            Result.Bodies += Count;
            return;
        }
        if (!bInGrid) return;
        Result.ActiveWithoutBody += Count;
        const auto Animation = Chunk.GetFragmentView<FMythicNpcAnimationFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        for (int32 i = 0; i < Count; ++i) {
            Result.Resting += Animation[i].Activity == EMythicSchedulePhase::Rest;
            Result.Pending += Agents[i].Request != 0;
            Result.Queued += Agents[i].bQueued;
            if (!Previous) {
                Result.MovingWithoutBody += Animation[i].bMoving;
                continue;
            }
            const auto Entity = Chunk.GetEntity(i);
            const FVector Position = Transforms[i].GetTransform().GetLocation();
            Current.Add(Entity, Position);
            if (const FVector* Last = Previous->Find(Entity)) {
                const double Distance = FVector::Dist2D(*Last, Position);
                Result.DistanceMeters += Distance / 100.;
                Result.MovingWithoutBody += Animation[i].bMoving && Distance > 0.;
            }
        }
    });
    if (Previous) *Previous = MoveTemp(Current);
    return Result;
}
