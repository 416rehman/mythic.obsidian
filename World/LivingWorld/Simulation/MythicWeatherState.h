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
    bool bImpairsPerception = false;

    static bool MatchesWeather(FGameplayTag Current, FGameplayTag Required) {
        return Current.IsValid() && Required.IsValid() && Current.MatchesTag(Required);
    }

    static bool MatchesWeather(const FGameplayTagContainer &CurrentTags, FGameplayTag Required) {
        return Required.IsValid() && CurrentTags.HasTag(Required);
    }
};
