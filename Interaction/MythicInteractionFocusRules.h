#pragma once

#include "Math/Vector.h"

namespace MythicInteractionFocusRules {
inline constexpr float IncumbentBonus = 0.04f;

inline float Score(const FVector &Anchor, const FVector &PawnLocation, const FVector &PawnForward,
                   const FVector &EyeLocation, const FVector &EyeForward, float InteractionRange) {
    if (Anchor.ContainsNaN() || PawnLocation.ContainsNaN() || EyeLocation.ContainsNaN()
        || !FMath::IsFinite(InteractionRange) || InteractionRange <= 0.0f) {
        return -1.0f;
    }

    const FVector ToAnchorFromEye = (Anchor - EyeLocation).GetSafeNormal();
    const double ViewAlignment = FVector::DotProduct(EyeForward, ToAnchorFromEye);
    if (!(ViewAlignment > 0.0)) {
        return -1.0f;
    }
    const double AimError = FMath::Sqrt(FMath::Max(0.0, 2.0 * (1.0 - ViewAlignment)));
    const double Aim = 1.0 - FMath::Clamp(AimError, 0.0, 1.0);
    const FVector ToAnchorFromPawn = Anchor - PawnLocation;
    const double Proximity = 1.0 - FMath::Clamp(ToAnchorFromPawn.Size2D() / InteractionRange, 0.0, 1.0);
    const double Facing = 0.5 + 0.5 * FVector::DotProduct(PawnForward.GetSafeNormal2D(), ToAnchorFromPawn.GetSafeNormal2D());
    return static_cast<float>(0.78 * Aim + 0.14 * Proximity + 0.08 * Facing);
}
}
