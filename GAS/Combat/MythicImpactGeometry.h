#pragma once

#include "Engine/HitResult.h"

namespace MythicCombat {

// Trace direction survives a projectile's source moving away before it lands.
inline FVector Travel(const FHitResult *Trace) {
    return Trace ? FVector(Trace->ImpactPoint - Trace->TraceStart) : FVector::ZeroVector;
}

// A reaction can ask where the owner is now, even if a projectile arrived from somewhere else.
inline TOptional<float> OtherFacingOwner(FVector OtherForward, FVector OtherToOwner) {
    if (OtherForward.ContainsNaN() || OtherToOwner.ContainsNaN()
        || !OtherForward.Normalize() || !OtherToOwner.Normalize()) return {};
    return float(FVector::DotProduct(OtherForward, OtherToOwner));
}

inline float IncomingFacing(const FVector &Direction, const FVector &Forward) {
    return FMath::Clamp(float(FVector::DotProduct(-Direction, Forward)), -1.f, 1.f);
}

}
