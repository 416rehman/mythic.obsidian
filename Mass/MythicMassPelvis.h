#pragma once

#include "Math/MathFwd.h"

class UAnimSequence;
class UBlendSpace;
class USkeletalMeshComponent;

namespace MythicMassPelvis {
bool SampleOffset(const USkeletalMeshComponent& RichHead, const UAnimSequence& Idle, const UBlendSpace& Gait,
                  FVector2f BlendInput, float IdlePhase, float GaitPhase, float GaitWeight, const FTransform& NativeBasis,
                  float& OutOffsetZ);
}
