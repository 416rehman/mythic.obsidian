#pragma once

#include "GameplayTagContainer.h"

struct FMythicWeatherState {
    FGameplayTag Tag;
    bool bImpairsPerception = false;

    static bool MatchesWeather(FGameplayTag Current, FGameplayTag Required) {
        return Current.IsValid() && Required.IsValid() && Current.MatchesTag(Required);
    }
};
