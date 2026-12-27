#include "Mass/Processors/MythicNpcMovementProcessors.h"

#include "Avoidance/MassAvoidanceFragments.h"
#include "Avoidance/MassAvoidanceProcessors.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcBlocks.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassLODTypes.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationSubsystem.h"
#include "MassNavigationUtils.h"
#include "MassSimulationLOD.h"
#include "Settings/MythicPopulationSettings.h"
#include "SmoothOrientation/MassSmoothOrientationFragments.h"
#include "Steering/MassSteeringFragments.h"

namespace {
constexpr auto Authority = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);

// Steering and avoidance work in XY. Recover distance along the previous slope before accelerating again.
FVector PlanarStride(const FVector& Velocity) {
    return Velocity.Z == 0. ? Velocity : Velocity.GetSafeNormal2D() * Velocity.Size();
}

using FNearbyObstacles = TArray<FMassNavigationObstacleItem, TInlineAllocator<32>>;

/** One thread's view of the crowd. */
struct FSurroundings {
    const FMassEntityManager& Manager;
    const FNavigationObstacleHashGrid2D& Grid;
    const FMythicNpcStances& Stances;
    FNearbyObstacles Nearby;

    template <typename T>
    void Visit(const FBox& Area, FMassEntityHandle Self, T&& Visitor) {
        Nearby.Reset();
        Grid.QuerySmall(Area, Nearby);
        FMythicNpcStance Stranger;
        for (const auto& Item : Nearby) {
            if (Item.Entity == Self) continue;
            if (const auto* Other = Stances.Find(Manager, Item.Entity, Stranger)) Visitor(Item.Entity, *Other);
        }
    }
};

/** Somebody behind can only be in the way when they touch, so an NPC looks no further back than its own width. */
FBox AreaAhead(const FVector& Point, const FVector& Goal, double Reach, double Radius) {
    const FVector Way = Goal.GetSafeNormal2D();
    const FVector Far(Reach);
    const FVector Back(FMath::Max(Radius, Reach * FMath::Abs(Way.Y)), FMath::Max(Radius, Reach * FMath::Abs(Way.X)), Reach);
    const FVector Min(Way.X > 0. ? Back.X : Far.X, Way.Y > 0. ? Back.Y : Far.Y, Far.Z);
    const FVector Max(Way.X < 0. ? Back.X : Far.X, Way.Y < 0. ? Back.Y : Far.Y, Far.Z);
    return FBox(Point - Min, Point + Max);
}

void AdjustForNeighbours(FSurroundings& Around, FMassEntityHandle Self, const FVector& Point, float Radius, float Speed, float Response, float LookAheadTime,
    bool bSeparate, FVector& Goal) {
    const float Horizon = Goal.IsNearlyZero() ? 0.f : FMath::Max(LookAheadTime, Response);
    float Passing = 0.f;
    FVector Separation = FVector::ZeroVector;
    Around.Visit(AreaAhead(Point, Goal, Speed * Horizon + Radius, Radius), Self, [&](FMassEntityHandle Entity, const FMythicNpcStance& Other) {
        const FVector Delta = Other.Location - Point;
        const float Width = Other.Radius + Radius;
        if (FMath::Abs(Delta.Z) > Width + Speed * Horizon || Delta.SizeSquared2D() > FMath::Square(Speed * Horizon + Width)) return;
        if (bSeparate && FMath::Abs(Delta.Z) < Width && Delta.SizeSquared2D() < FMath::Square(Width)) {
            const auto Offset = MythicNpcSpawner::SeparationOffset(Delta, Width, Other.Radius, Self.Index < Entity.Index);
            if (Offset.SizeSquared() > Separation.SizeSquared()) Separation = Offset;
        }
        if (Horizon == 0.f) return;
        const float Shift = MythicNpcSpawner::PassingOffset(Goal, Delta, FVector(Other.Velocity.X, Other.Velocity.Y, 0.), Width, Horizon);
        if (FMath::Abs(Shift) > FMath::Abs(Passing)) Passing = Shift;
    });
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

/**
 * Keeps NPCs that stand close together apart by moving the point each one stands on. Follows Unreal's standing avoidance, which reads
 * the points it has just moved and so cannot run on several threads.
 */
void StandApart(FSurroundings& Around, FMassExecutionContext& Chunk) {
    const auto& Rules = Chunk.GetConstSharedFragment<FMassStandingAvoidanceParameters>();
    const auto Targets = Chunk.GetFragmentView<FMassMoveTargetFragment>();
    const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
    const auto Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
    const auto Ticks = Chunk.GetFragmentView<FMassSimulationVariableTickFragment>();
    auto Ghosts = Chunk.GetMutableFragmentView<FMassGhostLocationFragment>();
    struct FClose {
        FMythicNpcStance Stance;
        double DistanceSquared;
    };
    TArray<FClose, TInlineAllocator<32>> Close;
    for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
        const auto& Target = Targets[i];
        auto& Ghost = Ghosts[i];
        if (Target.GetCurrentAction() != EMassMovementAction::Stand || !Ghost.IsValid(Target.GetCurrentActionID())) continue;
        const FVector Home = (Target.Center - Ghost.Location) * FVector(1., 1., 0.);
        const double Distance = Home.Size();
        FVector Force = -Ghost.Velocity;
        if (Distance > 1.) {
            Force += Home / Distance * Rules.GhostMaxSpeed * FMath::Min(1., Distance / FMath::Max(Rules.GhostStandSlowdownRadius, UE_KINDA_SMALL_NUMBER));
        }
        Force /= Rules.GhostSteeringReactionTime;

        const FVector Body = Transforms[i].GetTransform().GetLocation();
        const double Range = Rules.GhostObstacleDetectionDistance;
        Close.Reset();
        Around.Visit(FBox(Body - FVector(Range, Range, 0.), Body + FVector(Range, Range, 0.)), Chunk.GetEntity(i),
            [&](FMassEntityHandle, const FMythicNpcStance& Other) {
                const double DistanceSquared = FVector::DistSquared(Body, Other.Location);
                if (DistanceSquared <= FMath::Square(Range)) Close.Add({Other, DistanceSquared});
            });
        Close.Sort([](const FClose& A, const FClose& B) { return A.DistanceSquared < B.DistanceSquared; });
        // Unreal looks at the six nearest as well. Those behind them have no room to touch this NPC.
        for (const auto& [Other, DistanceSquared] : TConstArrayView<FClose>(Close).Left(6)) {
            FVector Point;
            double Gap = Rules.GhostSeparationDistance;
            double Stiffness = Rules.GhostSeparationStiffness;
            if (Other.Stray >= 0.f) {
                // Give more room to somebody who was pushed away from their place.
                Point = Other.Location + FVector(Other.Post.X, Other.Post.Y, 0.);
                Stiffness *= FMath::Lerp(1., Rules.MovingObstacleAvoidanceScale, FMath::Min(1., Other.Stray / Rules.GhostToTargetMaxDeviation));
            } else {
                const FVector Toward = (Other.Location - Ghost.Location).GetSafeNormal();
                const double Ahead = FMath::Square(FMath::Max(0., FVector::DotProduct(Target.Forward, Toward)));
                const double Space = Other.Radius * Rules.MovingObstaclePersonalSpaceScale * FMath::Lerp(Rules.MovingObstacleDirectionalScale, 1., Ahead);
                Point = FMath::ClosestPointOnSegment(Ghost.Location, Other.Location,
                    Other.Location + FVector(Other.Forward.X, Other.Forward.Y, 0.) * Space);
                Gap *= Rules.MovingObstacleAvoidanceScale;
                Stiffness *= Rules.MovingObstacleAvoidanceScale;
            }
            const FVector Away = (Ghost.Location - Point) * FVector(1., 1., 0.);
            const double Room = Away.Size();
            const double Overlap = Radii[i].Radius * Rules.GhostSeparationRadiusScale + Other.Radius + Gap - Room;
            Force += (Room > 0. ? Away / Room : FVector::ForwardVector) * Stiffness
                * UE::MassNavigation::Smooth(FMath::Clamp(Overlap / FMath::Max(Gap, UE_KINDA_SMALL_NUMBER), 0., 1.));
        }

        const float Step = Ticks[i].DeltaTime;
        Force.Z = 0.;
        Ghost.Velocity += Force.GetClampedToMaxSize(Rules.GhostMaxAcceleration) * Step;
        Ghost.Velocity.Z = 0.;
        FMath::ExponentialSmoothingApprox(Ghost.Velocity, FVector::ZeroVector, Step, Rules.GhostVelocityDampingTime);
        Ghost.Location += Ghost.Velocity * Step;
        Ghost.Location = Target.Center + (Ghost.Location - Target.Center).GetClampedToMaxSize(Rules.GhostToTargetMaxDeviation);
    }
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

void MythicNpcSpawner::ConfigureMovement(FMassEntityQuery& Agents) {
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMythicRiddenTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassForceFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassDesiredMovementFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassSimulationVariableTickFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddConstSharedRequirement<FMassMovementParameters>();
    Agents.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
    Agents.SetChunkFilter(FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame);
}

void MythicNpcSpawner::MoveAgents(FMassExecutionContext& Chunk, double Now) {
    const auto& Movement = Chunk.GetConstSharedFragment<FMassMovementParameters>();
    const auto& Facing = Chunk.GetConstSharedFragment<FMassSmoothOrientationParameters>();
    const auto Ticks = Chunk.GetFragmentView<FMassSimulationVariableTickFragment>();
    const auto Routes = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
    const auto Targets = Chunk.GetFragmentView<FMassMoveTargetFragment>();
    const auto Goals = Chunk.GetFragmentView<FMassSteeringFragment>();
    auto Forces = Chunk.GetMutableFragmentView<FMassForceFragment>();
    auto Transforms = Chunk.GetMutableFragmentView<FTransformFragment>();
    if (Chunk.DoesArchetypeHaveTag<FMassOffLODTag>()) {
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) Transforms[i].GetMutableTransform().SetLocation(Targets[i].Center);
        return;
    }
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
            || (!bWalk && !Routes[i].bEscaping && (Routes[i].RoamRadius <= 0.f || Routes[i].IsWatching(Now)));
        if (!bWalk && !Key.bMoving && !bFaceTarget) continue;
        const float Step = Ticks[i].DeltaTime;
        auto& Transform = Transforms[i].GetMutableTransform();
        auto& Motion = Desired[i];
        Velocity = bWalk ? IntegrateStride(Movement, Routes[i], Velocity, Forces[i].Value, Step,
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
}

UMythicNpcSteeringProcessor::UMythicNpcSteeringProcessor() : Agents(*this), Everyone(*this) {
    ExecutionFlags = Authority;
    bRequiresGameThreadExecution = true;
    ExecutionOrder.ExecuteAfter.Add(UMythicNpcPathProcessor::StaticClass()->GetFName());
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UMythicNpcGroundProcessor::StaticClass()->GetFName());
}

void UMythicNpcSteeringProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    FMythicNpcStances::Configure(Everyone);
    MythicNpcSpawner::ConfigureMovement(Agents);
    Agents.AddTagRequirement<FMassOffLODTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassSteeringFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddConstSharedRequirement<FMassMovingSteeringParameters>();
    Agents.AddRequirement<FMassNavigationEdgesFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddConstSharedRequirement<FMassMovingAvoidanceParameters>();
    Agents.AddRequirement<FMassGhostLocationFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddConstSharedRequirement<FMassStandingSteeringParameters>();
    Agents.AddConstSharedRequirement<FMassStandingAvoidanceParameters>();
    Agents.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddIndirectFragmentRequirement<FMassGhostLocationFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcSteeringProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSteer);
    const float BlockedSeconds = UMythicPopulationSettings::Get().Agents.BlockedSeconds;
    const auto Steer = [BlockedSeconds](FSurroundings& Around, FMassExecutionContext& Chunk) {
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
                // An NPC that has just stopped stands on the place it was sent to.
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
                AdjustForNeighbours(Around, Chunk.GetEntity(i), Transforms[i].GetTransform().GetLocation(),
                    Radii[i].Radius, Routes[i].RouteSpeed(), Response, Steering.LookAheadTime, bSeparate, Goal);
            }
            const auto Delta = Goal - PlanarStride(Velocities[i].Value);
            Forces[i].Value = (Delta / Response).GetClampedToMaxSize(Movement.MaxAcceleration * Routes[i].GaitScale());
        }
    };
    const FMythicNpcBlocks Blocks(Agents, Context);
    while (Avoidance.Num() < Blocks.Num()) {
        auto* Step = NewObject<UMassMovingAvoidanceProcessor>(this);
        Step->CallInitialize(this, Manager.AsShared());
        Avoidance.Add(Step);
    }
    if (Blocks.Num() == 0) return;
    Stances.Capture(Everyone, Context);
    // No step changes what a neighbour reads, so one block never waits for another.
    Blocks.ForEach(TEXT("MythicNpcSteerPart"), [this, &Manager, &Steer](FMassExecutionContext& Block, int32 Index) {
        bool bClose = false;
        Agents.ForEachEntityChunk(Block, [this, &Manager, &Steer, &bClose](FMassExecutionContext& Chunk) {
            FSurroundings Around{Manager, Chunk.GetSubsystem<UMassNavigationSubsystem>()->GetObstacleGrid(), Stances};
            Steer(Around, Chunk);
            bClose = Chunk.DoesArchetypeHaveTag<FMassHighLODTag>();
            if (bClose) StandApart(Around, Chunk);
        });
        if (bClose) Avoidance[Index]->CallExecute(Manager, Block);
    });
}
