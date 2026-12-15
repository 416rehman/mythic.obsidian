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
#include "SmoothOrientation/MassSmoothOrientationFragments.h"
#include "Steering/MassSteeringFragments.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
constexpr auto Authority = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);

void ConfigureMovement(FMassEntityQuery& Agents) {
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::None);
    Agents.AddTagRequirement<FMassOffLODTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMassForceFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassSimulationVariableTickFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddConstSharedRequirement<FMassMovementParameters>();
    Agents.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly);
    Agents.SetChunkFilter(FMassSimulationVariableTickChunkFragment::ShouldTickChunkThisFrame);
    Agents.SetParallelCommandBufferEnabled(false);
}
}

UMythicNpcSteeringProcessor::UMythicNpcSteeringProcessor() : Agents(*this) {
    ExecutionFlags = Authority;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Tasks);
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Avoidance);
}

void UMythicNpcSteeringProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    ConfigureMovement(Agents);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassSteeringFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddConstSharedRequirement<FMassMovingSteeringParameters>();
}

void UMythicNpcSteeringProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSteer);
    Agents.ParallelForEachEntityChunk(Context, [](FMassExecutionContext& Chunk) {
        const auto& Steering = Chunk.GetConstSharedFragment<FMassMovingSteeringParameters>();
        const auto& Movement = Chunk.GetConstSharedFragment<FMassMovementParameters>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Velocities = Chunk.GetFragmentView<FMassVelocityFragment>();
        const auto Ticks = Chunk.GetFragmentView<FMassSimulationVariableTickFragment>();
        auto Targets = Chunk.GetMutableFragmentView<FMassMoveTargetFragment>();
        auto Goals = Chunk.GetMutableFragmentView<FMassSteeringFragment>();
        auto Forces = Chunk.GetMutableFragmentView<FMassForceFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Target = Targets[i];
            auto& Goal = Goals[i].DesiredVelocity;
            const float Response = FMath::Max3(Steering.ReactionTime, Ticks[i].DeltaTime, UE_SMALL_NUMBER);
            Goal = FVector::ZeroVector;
            if (Target.GetCurrentAction() == EMassMovementAction::Move) {
                const FVector Offset = Target.Center - Transforms[i].GetTransform().GetLocation();
                const float Speed = FMath::Min(Target.DesiredSpeed.Get(), Movement.MaxSpeed);
                const float LookAhead = FMath::Max(Target.SlackRadius, Steering.LookAheadTime * Speed);
                const double Lead = FMath::Min(LookAhead, Target.DistanceToGoal);
                const FVector Aim = Offset + Target.Forward * Lead;
                Goal = Aim.GetSafeNormal2D() * FMath::Min<double>(Speed, Aim.Size2D() / Response);
                Target.bSteeringFallingBehind = Target.EntityDistanceToGoal - Target.DistanceToGoal > LookAhead;
            }
            const auto Delta = Goal - Velocities[i].Value;
            Forces[i].Value = (Delta / Response).GetClampedToMaxSize(Movement.MaxAcceleration);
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
        auto Forces = Chunk.GetMutableFragmentView<FMassForceFragment>();
        auto Transforms = Chunk.GetMutableFragmentView<FTransformFragment>();
        auto Velocities = Chunk.GetMutableFragmentView<FMassVelocityFragment>();
        auto Desired = Chunk.GetMutableFragmentView<FMassDesiredMovementFragment>();
        auto Animation = Chunk.GetMutableFragmentView<FMythicNpcAnimationFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            auto& Velocity = Velocities[i].Value;
            const auto& Target = Targets[i];
            auto& Key = Animation[i];
            const bool bWalk = Target.GetCurrentAction() == EMassMovementAction::Move;
            const bool bFaceTarget = Routes[i].bHold;
            if (!bWalk && !Key.bMoving && !bFaceTarget) continue;
            const float Step = Ticks[i].DeltaTime;
            auto& Transform = Transforms[i].GetMutableTransform();
            auto& Motion = Desired[i];
            const float MaxSpeed = FMath::Min(Movement.MaxSpeed, Motion.DesiredMaxSpeedOverride);
            Velocity = bWalk ? (Velocity + Forces[i].Value * Step).GetClampedToMaxSize2D(MaxSpeed) : FVector::ZeroVector;
            Velocity.Z = 0.;
            Motion.DesiredVelocity = Velocity;
            Forces[i].Value = FVector::ZeroVector;
            FVector Location = Transform.GetLocation() + Velocity * Step;
            FMath::ExponentialSmoothingApprox(Location.Z, Target.Center.Z, Step, Movement.HeightSmoothingTime);
            Transform.SetLocation(Location);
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
