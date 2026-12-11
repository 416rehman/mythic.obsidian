#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "MythicCreatureMovementComponent.generated.h"

UCLASS()
class UMythicCreatureMovementComponent : public UCharacterMovementComponent {
    GENERATED_BODY()

private:
    virtual void CalcVelocity(float DeltaTime, float Friction, bool bFluid, float BrakingDeceleration) override;
    virtual FRotator ComputeOrientToMovementRotation(const FRotator &CurrentRotation, float DeltaTime,
        FRotator &DeltaRotation) const override;

    bool bBrakingForTurn = false;
};
