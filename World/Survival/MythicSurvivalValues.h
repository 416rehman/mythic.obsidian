#pragma once

#include "CoreMinimal.h"
#include "MassAbilityResourceSample.h"
#include "MythicSurvivalValues.generated.h"

struct FMythicNeedLevels {
    float Nourishment = 0.f;
    float Hydration = 0.f;
    float Warmth = 0.f;
    float Wetness = 0.f;
};

USTRUCT()
struct MYTHIC_API FMythicSurvivalValues {
    GENERATED_BODY()

    UPROPERTY() FMassAbilityResourceSample Nourishment;
    UPROPERTY() FMassAbilityResourceSample Hydration;
    UPROPERTY() FMassAbilityResourceSample Warmth;
    UPROPERTY() FMassAbilityResourceSample Wetness;
    UPROPERTY() float WarmthGoal = 0.f;

    FMythicNeedLevels Read(double Now) const {
        float Heat = Warmth.Read(Now);
        if (Warmth.PerSecond > 0.f) Heat = FMath::Min(Heat, WarmthGoal);
        if (Warmth.PerSecond < 0.f) Heat = FMath::Max(Heat, WarmthGoal);
        return {Nourishment.Read(Now), Hydration.Read(Now), Heat, Wetness.Read(Now)};
    }

    bool Adjust(double Now, const FMythicNeedLevels &Change, FMythicNeedLevels &Result) const {
        Result = Read(Now);
        const auto Apply = [](float &Value, float Delta, float Maximum) {
            UE::MassAbilities::FResourceBalance Balance{Value};
            if (!Balance.Adjust(Delta, Maximum)) return false;
            Value = Balance.Value;
            return true;
        };
        return Apply(Result.Nourishment, Change.Nourishment, Nourishment.Maximum)
            && Apply(Result.Hydration, Change.Hydration, Hydration.Maximum)
            && Apply(Result.Warmth, Change.Warmth, Warmth.Maximum)
            && Apply(Result.Wetness, Change.Wetness, Wetness.Maximum);
    }

    bool operator==(const FMythicSurvivalValues &) const = default;
};
