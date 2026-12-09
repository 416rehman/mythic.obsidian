#pragma once

#include "Math/UnrealMathUtility.h"

namespace MythicInteractionPromptTransition {
inline constexpr float DurationSeconds = 0.14f;

inline float Progress(double NowSeconds, double StartSeconds, bool bReducedMotion) {
    return bReducedMotion ? 1.0f : FMath::SmoothStep(
        0.0f, DurationSeconds, static_cast<float>(NowSeconds - StartSeconds));
}

inline float Scale(float Progress) {
    return FMath::Lerp(0.86f, 1.0f, Progress);
}
}
