#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/Territory/MythicDanger.h"

namespace MythicCargoRisk {
    /** How much a cargo tempts raiders, from zero to one. */
    inline float ComputeRaidTemptation(float CargoValue, int32 DangerTier, float ValueReference, int32 MinDangerTier) {
        if (DangerTier < MinDangerTier || CargoValue <= 0.0f) {
            return 0.0f;
        }
        const int32 MaxTier = static_cast<int32>(EMythicDangerTier::Extreme);
        const float ValueTerm = FMath::Min(CargoValue / FMath::Max(ValueReference, 1.0f), 1.0f);
        const float TierTerm = static_cast<float>(FMath::Min(DangerTier, MaxTier) - MinDangerTier + 1) / static_cast<float>(MaxTier - MinDangerTier + 1);
        return ValueTerm * TierTerm;
    }
}
