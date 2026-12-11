#pragma once

#include "CoreMinimal.h"

class UAnimInstance;
class UAnimSequence;
class UBlendSpace;

struct FMythicMassGroundPose {
    float IdlePhase = 0.f;
    float GaitPhase = 0.f;
    float GaitWeight = 0.f;
    FVector2f BlendInput = FVector2f::ZeroVector;
    float GaitRate = 1.f;
};

namespace MythicMassGroundPose {
    float CycleLength(const UBlendSpace& Space, FVector2f Input);
    float Phase(float Seconds, float Length);
    bool Read(UAnimInstance& Anim, const UAnimSequence& Idle, const UBlendSpace& Gait, FMythicMassGroundPose& Out);
    bool ApplyToReturningClient(UAnimInstance& Anim, const UAnimSequence& Idle, const UBlendSpace& Gait,
        const FMythicMassGroundPose& Pose);
}
