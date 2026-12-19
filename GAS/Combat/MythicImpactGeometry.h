#pragma once

#include "Engine/HitResult.h"

namespace MythicCombat {

// Trace direction survives a projectile's source moving away before it lands.
inline FVector Travel(const FHitResult *Trace) {
    return Trace ? FVector(Trace->ImpactPoint - Trace->TraceStart) : FVector::ZeroVector;
}

inline float IncomingFacing(const FVector &Direction, const FVector &Forward) {
    return FMath::Clamp(float(FVector::DotProduct(-Direction, Forward)), -1.f, 1.f);
}

}
