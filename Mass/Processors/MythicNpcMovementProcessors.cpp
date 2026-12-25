#include "Mass/Processors/MythicNpcMovementProcessors.h"

#include "Engine/World.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassLODTypes.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassSimulationLOD.h"
#include "MassNavigationSubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "SmoothOrientation/MassSmoothOrientationFragments.h"
#include "Steering/MassSteeringFragments.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
constexpr auto Authority = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);

// Steering and avoidance work in XY. Recover distance along the previous slope before accelerating again.
FVector PlanarStride(const FVector& Velocity) {
    return Velocity.Z == 0. ? Velocity : Velocity.GetSafeNormal2D() * Velocity.Size();
}

using FNearbyObstacles = TArray<FMassNavigationObstacleItem, TInlineAllocator<32>>;

void AdjustForNeighbours(const FMassEntityManager& Manager, const FNavigationObstacleHashGrid2D& Grid, FNearbyObstacles& Nearby,
    FMassEntityHandle Self, const FVector& Point, float Radius, float Speed, float Response, float LookAheadTime,
    bool bSeparate, FVector& Goal) {
    const float Horizon = Goal.IsNearlyZero() ? 0.f : FMath::Max(LookAheadTime, Response);
    Nearby.Reset();
    Grid.QuerySmall(FBox::BuildAABB(Point, FVector(Speed * Horizon + Radius)), Nearby);
    float Passing = 0.f;
    FVector Separation = FVector::ZeroVector;
    for (const auto& Item : Nearby) {
        if (Item.Entity == Self || !Manager.IsEntityActive(Item.Entity)) continue;
        const auto* Other = Manager.GetFragmentDataPtr<FAgentRadiusFragment>(Item.Entity);
        if (!Other) continue;
        const auto Delta = Manager.GetFragmentDataChecked<FTransformFragment>(Item.Entity).GetTransform().GetLocation() - Point;
        const float Width = Other->Radius + Radius;
        if (FMath::Abs(Delta.Z) > Width + Speed * Horizon || Delta.SizeSquared2D() > FMath::Square(Speed * Horizon + Width)) continue;
        if (bSeparate && FMath::Abs(Delta.Z) < Width && Delta.SizeSquared2D() < FMath::Square(Width)) {
            const auto Offset = MythicNpcSpawner::SeparationOffset(Delta, Width, Other->Radius, Self.Index < Item.Entity.Index);
            if (Offset.SizeSquared() > Separation.SizeSquared()) Separation = Offset;
        }
        if (Horizon == 0.f) continue;
        const auto* Motion = Manager.GetFragmentDataPtr<FMassVelocityFragment>(Item.Entity);
        const float Shift = MythicNpcSpawner::PassingOffset(Goal, Delta, Motion ? Motion->Value : FVector::ZeroVector, Width, Horizon);
        if (FMath::Abs(Shift) > FMath::Abs(Passing)) Passing = Shift;
    }
    if (Passing != 0.f) {
        const auto Right = FVector::CrossProduct(FVector::UpVector, Goal.GetSafeNormal2D());
        Goal = (Goal + Right * (Passing / Response)).GetClampedToMaxSize(Goal.Size());
    }
    if (!Separation.IsNearlyZero()) {
        const FVector Away = Separation.GetSafeNormal2D();
        const double Inward = FMath::Min(0., FVector::DotProduct(Goal, Away));
        Goal = (Goal - Away * Inward + Separation / Response).GetClampedToMaxSize(Speed);
    }
}

void ConfigureMovement(FMassEntityQuery& Agents) {
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMassOffLODTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMassForceFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassSimulationVariableTickFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddConstSharedRequirement<FMassMovementParameters>();
    Agents.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
    Agents.SetChunkFilter(FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame);
    Agents.SetParallelCommandBufferEnabled(false);
}
}

// Only high detail gets stock Mass avoidance. Elsewhere, the smaller body yields more of the gap.
FVector MythicNpcSpawner::SeparationOffset(const FVector& Delta, float CombinedRadius, float OtherRadius, bool bFirst) {
    const double Depth = CombinedRadius - Delta.Size2D();
    if (Depth <= 0.) return FVector::ZeroVector;
    const FVector Toward = Delta.GetSafeNormal2D(UE_SMALL_NUMBER, bFirst ? FVector::RightVector : -FVector::RightVector);
    return -Toward * (Depth * OtherRadius / CombinedRadius);
}

// Bias the desired route before Mass applies separation and edge forces. Opposing agents each prefer their own right.
float MythicNpcSpawner::PassingOffset(const FVector& Goal, const FVector& Delta, const FVector& OtherVelocity,
    float CombinedRadius, float Horizon) {
    const FVector Relative(Goal.X - OtherVelocity.X, Goal.Y - OtherVelocity.Y, 0.);
    const double Closing = FVector::DotProduct(Delta, Relative);
    if (Closing <= 0. || FVector::DotProduct(Delta, Goal) <= 0.) return 0.f;
    const double Time = FMath::Min<double>(Horizon, Closing / Relative.SizeSquared2D());
    const FVector Nearest = Delta - Relative * Time;
    if (Nearest.SizeSquared2D() >= FMath::Square(CombinedRadius)) return 0.f;
    const double Side = FVector::CrossProduct(Goal.GetSafeNormal2D(), Nearest).Z;
    const float Clearance = CombinedRadius - static_cast<float>(FMath::Abs(Side));
    return Side > UE_KINDA_SMALL_NUMBER ? -Clearance : Clearance;
}

FVector MythicNpcSpawner::IntegrateStride(const FMassMovementParameters& Gait, const FMythicNpcAgentFragment& Agent,
    const FVector& Previous, const FVector& Force, float Step, float Override) {
    const float Limit = FMath::Min(Agent.TopSpeed(), Override);
    if (Limit <= 0.f) return FVector::ZeroVector;
    FVector Velocity = PlanarStride(Previous) + Force * Step;
    Velocity.Z = 0.;
    const double SpeedSquared = Velocity.SizeSquared();
    if (SpeedSquared <= UE_DOUBLE_SMALL_NUMBER) return FVector::ZeroVector;
    const bool bBraking = SpeedSquared < Previous.SizeSquared();
    const float Threshold = (bBraking ? Gait.MinSpeed : Gait.MinSpeedAccelerating) * Agent.GaitScale();
    const bool bBelow = SpeedSquared < FMath::Square(Threshold);
    if (bBelow && bBraking) return FVector::ZeroVector;
    const double Speed = FMath::Sqrt(SpeedSquared);
    const double Stride = FMath::Min<double>(Limit, bBelow ? Threshold : Speed);
    const auto& Normal = Agent.Floor.Normal;
    if (Normal.Z < 1.f && Normal.Z > UE_SMALL_NUMBER) {
        Velocity.Z = -(Velocity.X * Normal.X + Velocity.Y * Normal.Y) / Normal.Z;
        return Velocity * (Stride / Velocity.Size());
    }
    return Velocity * (Stride / Speed);
}

UMythicNpcSteeringProcessor::UMythicNpcSteeringProcessor() : Agents(*this) {
    ExecutionFlags = Authority;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Tasks);
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Avoidance);
}

void UMythicNpcSteeringProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    ConfigureMovement(Agents);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassSteeringFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddConstSharedRequirement<FMassMovingSteeringParameters>();
    Agents.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassGhostLocationFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddConstSharedRequirement<FMassStandingSteeringParameters>();
    Agents.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcSteeringProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSteer);
    const float BlockedSeconds = UMythicPopulationSettings::Get().Agents.BlockedSeconds;
    Agents.ParallelForEachEntityChunk(Context, [&Manager, BlockedSeconds](FMassExecutionContext& Chunk) {
        const auto& Grid = Chunk.GetSubsystem<UMassNavigationSubsystem>()->GetObstacleGrid();
        FNearbyObstacles Nearby;
        const bool bHigh = Chunk.DoesArchetypeHaveTag<FMassHighLODTag>();
        const bool bMedium = Chunk.DoesArchetypeHaveTag<FMassMediumLODTag>();
        const auto& Steering = Chunk.GetConstSharedFragment<FMassMovingSteeringParameters>();
        const auto& Movement = Chunk.GetConstSharedFragment<FMassMovementParameters>();
        const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        auto Routes = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
        const auto Velocities = Chunk.GetFragmentView<FMassVelocityFragment>();
        const auto Ticks = Chunk.GetFragmentView<FMassSimulationVariableTickFragment>();
        auto Targets = Chunk.GetMutableFragmentView<FMassMoveTargetFragment>();
        auto Goals = Chunk.GetMutableFragmentView<FMassSteeringFragment>();
        auto Ghosts = Chunk.GetMutableFragmentView<FMassGhostLocationFragment>();
        const auto& Standing = Chunk.GetConstSharedFragment<FMassStandingSteeringParameters>();
        auto Forces = Chunk.GetMutableFragmentView<FMassForceFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Target = Targets[i];
            auto& Goal = Goals[i].DesiredVelocity;
            const float Response = FMath::Max3(Steering.ReactionTime, Ticks[i].DeltaTime, UE_SMALL_NUMBER);
            Goal = FVector::ZeroVector;
            if (Target.GetCurrentAction() == EMassMovementAction::Move) {
                const FVector Offset = Target.Center - Transforms[i].GetTransform().GetLocation();
                auto& Route = Routes[i];
                const float Speed = Route.RouteSpeed();
                const float LookAhead = FMath::Max(Target.SlackRadius, Steering.LookAheadTime * Speed);
                const double Lead = FMath::Min(LookAhead, Target.DistanceToGoal);
                const FVector Aim = Offset + Target.Forward * Lead;
                Goal = Aim.GetSafeNormal2D() * FMath::Min<double>(Speed, Aim.Size2D() / Response);
                Target.bSteeringFallingBehind = Target.EntityDistanceToGoal - Target.DistanceToGoal > LookAhead;
                Route.BlockedTime += Ticks[i].DeltaTime;
                if (Route.ProgressAt <= 0.f || Route.ProgressAt - Target.EntityDistanceToGoal >= FMath::Min(Target.SlackRadius, Speed * Response)) {
                    Route.ProgressAt = Target.EntityDistanceToGoal;
                    Route.BlockedTime = 0.f;
                } else if (Speed > 0.f && Route.BlockedTime >= BlockedSeconds) {
                    if (bHigh || bMedium) Route.RequestJump(true);
                    Route.bRefresh = true;
                    Route.BlockedTime = 0.f;
                }
            } else if (bHigh && Target.GetCurrentAction() == EMassMovementAction::Stand && Routes[i].RoamRadius > 0.f) {
                // Mass standing avoidance waits for steering to initialize the ghost for this action.
                auto& Ghost = Ghosts[i];
                if (!Ghost.IsValid(Target.GetCurrentActionID())) {
                    Ghost.Location = Target.Center;
                    Ghost.Velocity = FVector::ZeroVector;
                    Ghost.LastSeenActionID = Target.GetCurrentActionID();
                }
                const FVector Offset = Ghost.Location - Transforms[i].GetTransform().GetLocation();
                const double Distance = Offset.Size2D();
                if (Distance > Standing.DeadZoneRadius) {
                    Goal = Offset.GetSafeNormal2D() * FMath::Min<double>(Routes[i].RouteSpeed(), Distance / Response);
                }
            }
            const bool bSeparate = !bHigh && Routes[i].RoamRadius > 0.f;
            if (bSeparate || (Target.GetCurrentAction() == EMassMovementAction::Move && !Goal.IsNearlyZero())) {
                AdjustForNeighbours(Manager, Grid, Nearby, Chunk.GetEntity(i), Transforms[i].GetTransform().GetLocation(),
                    Radii[i].Radius, Routes[i].RouteSpeed(), Response, Steering.LookAheadTime, bSeparate, Goal);
            }
            const auto Delta = Goal - PlanarStride(Velocities[i].Value);
            Forces[i].Value = (Delta / Response).GetClampedToMaxSize(Movement.MaxAcceleration * Routes[i].GaitScale());
        }
    });
}

UMythicNpcMovementProcessor::UMythicNpcMovementProcessor() : Agents(*this) {
    ExecutionFlags = Authority;
    ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Movement;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Avoidance);
}

void UMythicNpcMovementProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    ConfigureMovement(Agents);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicNpcAnimationFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassDesiredMovementFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddConstSharedRequirement<FMassSmoothOrientationParameters>();
    Agents.AddRequirement<FMassSteeringFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcMovementProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcMove);
    const double Now = UMythicClockSubsystem::Now(*Manager.GetWorld());
    Agents.ParallelForEachEntityChunk(Context, [Now](FMassExecutionContext& Chunk) {
        const auto& Movement = Chunk.GetConstSharedFragment<FMassMovementParameters>();
        const auto& Facing = Chunk.GetConstSharedFragment<FMassSmoothOrientationParameters>();
        const auto Ticks = Chunk.GetFragmentView<FMassSimulationVariableTickFragment>();
        const auto Routes = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
        const auto Targets = Chunk.GetFragmentView<FMassMoveTargetFragment>();
        const auto Goals = Chunk.GetFragmentView<FMassSteeringFragment>();
        auto Forces = Chunk.GetMutableFragmentView<FMassForceFragment>();
        auto Transforms = Chunk.GetMutableFragmentView<FTransformFragment>();
        auto Velocities = Chunk.GetMutableFragmentView<FMassVelocityFragment>();
        auto Desired = Chunk.GetMutableFragmentView<FMassDesiredMovementFragment>();
        auto Animation = Chunk.GetMutableFragmentView<FMythicNpcAnimationFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Velocity = Velocities[i].Value;
            if (Routes[i].IsAirborne()) {
                Forces[i].Value = FVector::ZeroVector;
                continue;
            }
            const auto& Target = Targets[i];
            auto& Key = Animation[i];
            const bool bWalk = Target.GetCurrentAction() == EMassMovementAction::Move || !Goals[i].DesiredVelocity.IsNearlyZero();
            const bool bFaceTarget = Routes[i].bHold || (Routes[i].bConversing && Routes[i].CanPauseForTalk())
                || (!bWalk && Routes[i].RoamRadius <= 0.f && !Routes[i].bEscaping);
            if (!bWalk && !Key.bMoving && !bFaceTarget) continue;
            const float Step = Ticks[i].DeltaTime;
            auto& Transform = Transforms[i].GetMutableTransform();
            auto& Motion = Desired[i];
            Velocity = bWalk ? MythicNpcSpawner::IntegrateStride(Movement, Routes[i], Velocity, Forces[i].Value, Step,
                Motion.DesiredMaxSpeedOverride) : FVector::ZeroVector;
            Motion.DesiredVelocity = Velocity;
            Forces[i].Value = FVector::ZeroVector;
            Transform.AddToTranslation(Velocity * Step);
            const bool bMoving = !Velocity.IsNearlyZero();
            if (bMoving || bFaceTarget) {
                const FVector Direction = bFaceTarget ? Target.Forward : Velocity.GetSafeNormal2D() * Facing.Moving.VelocityWeight
                    + Target.Forward * Facing.Moving.MoveTargetWeight;
                Motion.DesiredFacing = Direction.ToOrientationQuat();
                const float Alpha = Step / FMath::Max(Step + Facing.OrientationSmoothingTime, UE_SMALL_NUMBER);
                Transform.SetRotation(FQuat::FastLerp(Transform.GetRotation(), Motion.DesiredFacing, Alpha).GetNormalized());
            }
            if (bMoving != Key.bMoving) {
                Key.bMoving = bMoving;
                Key.StartedAt = Now;
            }
        }
    });
}
