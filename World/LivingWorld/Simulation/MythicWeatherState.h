#pragma once

#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicWeatherState.generated.h"

USTRUCT()
struct MYTHIC_API FMythicWeatherProjection {
    GENERATED_BODY()

    UPROPERTY()
    int32 Current = INDEX_NONE;

    UPROPERTY()
    int32 Next = INDEX_NONE;

    UPROPERTY()
    int32 Goal = INDEX_NONE;

    UPROPERTY()
    int32 CurrentSeed = 0;

    UPROPERTY()
    int32 NextSeed = 0;

    UPROPERTY()
    double BlendStartedAt = 0;

    UPROPERTY()
    double PausedAt = -1;

    UPROPERTY()
    FMythicWindTarget Wind;
};

struct FMythicWeatherState {
    FGameplayTag Tag;
    /** From 0 in clear air to 1. */
    float Haze = 0.f;
    /** Share of every noise that is lost. */
    float Drowns = 0.f;

    static bool MatchesWeather(FGameplayTag Current, FGameplayTag Required) {
        return Current.IsValid() && Required.IsValid() && Current.MatchesTag(Required);
    }

    static bool MatchesWeather(const FGameplayTagContainer &CurrentTags, FGameplayTag Required) {
        return Required.IsValid() && CurrentTags.HasTag(Required);
    }
};
