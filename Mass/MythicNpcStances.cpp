#include "Mass/MythicNpcStances.h"

#include "Mass/MythicNpcBlocks.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassLODTypes.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace {
void ReadStance(const FTransform& Pose, float Radius, const FMassVelocityFragment* Motion, const FMassMoveTargetFragment* Target,
    const FMassGhostLocationFragment* Ghost, FMythicNpcStance& Out) {
    Out.Location = Pose.GetLocation();
    Out.Radius = Radius;
    Out.Forward = FVector2f(FVector2D(Pose.GetRotation().GetForwardVector()));
    Out.Velocity = Motion ? FVector2f(FVector2D(Motion->Value)) : FVector2f::ZeroVector;
    const bool bStands = Target && Ghost && Target->GetCurrentAction() == EMassMovementAction::Stand
        && Ghost->IsValid(Target->GetCurrentActionID());
    Out.Post = bStands ? FVector2f(FVector2D(Ghost->Location - Out.Location)) : FVector2f::ZeroVector;
    Out.Stray = bStands ? FVector::Distance(Ghost->Location, Target->Center) : -1.f;
}
}

void FMythicNpcStances::Configure(FMassEntityQuery& Everyone) {
    Everyone.AddTagRequirement<FMassOffLODTag>(EMassFragmentPresence::None);
    Everyone.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Everyone.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Everyone.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Everyone.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly);
    Everyone.AddRequirement<FMassGhostLocationFragment>(EMassFragmentAccess::ReadOnly);
}

void FMythicNpcStances::Capture(FMassEntityQuery& Everyone, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcStances);
    int32 Limit = Rows.Num();
    Everyone.ForEachEntityChunk(Context, [&Limit](FMassExecutionContext& Chunk) {
        for (const auto Entity : Chunk.GetEntities()) Limit = FMath::Max(Limit, Entity.Index + 1);
    });
    Rows.SetNum(Limit);
    ++Pass;
    FMythicNpcBlocks::ForEachChunk(TEXT("MythicNpcStances"), Everyone, Context, [this](FMassExecutionContext& Chunk) {
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        const auto Velocities = Chunk.GetFragmentView<FMassVelocityFragment>();
        const auto Targets = Chunk.GetFragmentView<FMassMoveTargetFragment>();
        const auto Ghosts = Chunk.GetFragmentView<FMassGhostLocationFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            const auto Entity = Chunk.GetEntity(i);
            auto& Row = Rows[Entity.Index];
            ReadStance(Transforms[i].GetTransform(), Radii[i].Radius, &Velocities[i], &Targets[i], &Ghosts[i], Row);
            Row.Serial = Entity.SerialNumber;
            Row.Pass = Pass;
        }
    });
}

const FMythicNpcStance* FMythicNpcStances::Find(const FMassEntityManager& Manager, FMassEntityHandle Entity, FMythicNpcStance& Other) const {
    if (Rows.IsValidIndex(Entity.Index)) {
        const auto& Row = Rows[Entity.Index];
        if (Row.Pass == Pass && Row.Serial == Entity.SerialNumber) return &Row;
    }
    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
    const auto* Body = View.IsSet() ? View.GetFragmentDataPtr<FAgentRadiusFragment>() : nullptr;
    const auto* Place = Body ? View.GetFragmentDataPtr<FTransformFragment>() : nullptr;
    if (!Place) return nullptr;
    ReadStance(Place->GetTransform(), Body->Radius, View.GetFragmentDataPtr<FMassVelocityFragment>(),
        View.GetFragmentDataPtr<FMassMoveTargetFragment>(), View.GetFragmentDataPtr<FMassGhostLocationFragment>(), Other);
    return &Other;
}
