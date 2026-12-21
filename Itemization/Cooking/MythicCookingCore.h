
#pragma once

#include "CoreMinimal.h"

struct FMythicCookingCore {
    static constexpr float PotencyStep = 0.01f;

    static float QuantizePotency(float Potency, float Step = PotencyStep) {
        if (Step <= 0.0f) {
            return Potency;
        }
        return static_cast<float>(FMath::RoundToDouble(static_cast<double>(Potency) / Step) * Step);
    }

    static float FreshnessPotencyFactor(float FreshFraction, float MinFactor = 0.75f) {
        const float Min = FMath::Clamp(MinFactor, 0.0f, 1.0f);
        return FMath::Lerp(Min, 1.0f, FMath::Clamp(FreshFraction, 0.0f, 1.0f));
    }

    static float ComputePotency(float QualityPotencyMult, float FreshnessFactor, int32 CookingLevel, float PotencyPerLevel,
                                float RecipeMaximum = 0.f) {
        const float Quality = FMath::Max(0.0f, QualityPotencyMult);
        const float Freshness = FMath::Max(0.0f, FreshnessFactor);
        const float LevelScale = 1.0f + static_cast<float>(FMath::Max(0, CookingLevel)) * FMath::Max(0.0f, PotencyPerLevel);
        const float Potency = QuantizePotency(Quality * Freshness * LevelScale);
        return RecipeMaximum > 0.f ? FMath::Min(RecipeMaximum, Potency) : Potency;
    }

    static float PortionCritChance(int32 CookingLevel, float BaseChance, float ChancePerLevel, float MaxChance) {
        const float Chance = FMath::Max(0.0f, BaseChance) + static_cast<float>(FMath::Max(0, CookingLevel)) * FMath::Max(0.0f, ChancePerLevel);
        return FMath::Clamp(Chance, 0.0f, FMath::Clamp(MaxChance, 0.0f, 1.0f));
    }
};
