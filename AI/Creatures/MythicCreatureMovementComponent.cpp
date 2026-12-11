#include "AI/Creatures/MythicCreatureMovementComponent.h"

#include "GameFramework/Character.h"

namespace {
constexpr double TurnAlignment = 0.94;
constexpr double PivotSpeed = 8.0;
}

void UMythicCreatureMovementComponent::CalcVelocity(float DeltaTime, float Friction, bool bFluid,
    float BrakingDeceleration) {
    bBrakingForTurn = false;
    if (bOrientRotationToMovement && IsMovingOnGround() && CharacterOwner && CharacterOwner->HasAuthority()
        && UpdatedComponent && !HasAnimRootMotion()) {
        FVector Direction = Acceleration.GetSafeNormal2D();
        if (Direction.IsNearlyZero() && bHasRequestedVelocity) {
            Direction = RequestedVelocity.GetSafeNormal2D();
        }
        bBrakingForTurn = !Direction.IsNearlyZero()
            && FVector::DotProduct(UpdatedComponent->GetForwardVector(), Direction) < TurnAlignment;
    }

    if (bBrakingForTurn) {
        // Keep the goal for PhysicsRotation while walking friction slows the old heading.
        const FVector PathAcceleration = Acceleration;
        const bool bPathRequestedVelocity = bHasRequestedVelocity;
        Acceleration = FVector::ZeroVector;
        bHasRequestedVelocity = false;
        Super::CalcVelocity(DeltaTime, Friction, bFluid, BrakingDeceleration);
        Acceleration = PathAcceleration;
        bHasRequestedVelocity = bPathRequestedVelocity;
        return;
    }

    Super::CalcVelocity(DeltaTime, Friction, bFluid, BrakingDeceleration);
}

FRotator UMythicCreatureMovementComponent::ComputeOrientToMovementRotation(const FRotator &CurrentRotation,
    float DeltaTime, FRotator &DeltaRotation) const {
    if (bBrakingForTurn && Velocity.SizeSquared2D() > FMath::Square(PivotSpeed)) {
        return FVector(Velocity.X, Velocity.Y, 0.0).Rotation();
    }
    return Super::ComputeOrientToMovementRotation(CurrentRotation, DeltaTime, DeltaRotation);
}
