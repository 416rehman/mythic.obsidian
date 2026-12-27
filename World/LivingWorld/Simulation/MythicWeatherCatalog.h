#pragma once

#include "CoreMinimal.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicWeatherCatalog.generated.h"

struct FMythicWeatherEntry {
    FGameplayTag Tag;
    float MinDurationInMinutes;
    float MaxDurationInMinutes;
    float Haze;
    float Drowns;
    bool bGeneratesWorldNews;
    float WorldNewsSignificance;
};

USTRUCT()
struct MYTHIC_API FMythicWeatherCatalog {
    GENERATED_BODY()

    bool Initialize();
    const TArray<TObjectPtr<UWeatherType>> &GetAssets() const { return Assets; }
    UWeatherType *GetAsset(int32 Index) const;
    int32 FindAsset(const UWeatherType *Asset) const;
    int32 FindTag(FGameplayTag Tag) const;

    // The simulation reads only immutable values. Distinct fronts can share one gameplay tag.
    int32 Num() const { return Entries.Num(); }
    const FMythicWeatherEntry &GetEntry(int32 Index) const { return Entries[Index]; }
    int32 Choose(int32 From, ESeason Season, FRandomStream &Random) const;
    int32 NextToward(int32 From, int32 Target) const;

private:
    UPROPERTY(Transient)
    TArray<TObjectPtr<UWeatherType>> Assets;

    TArray<FMythicWeatherEntry> Entries;
    TArray<double> CumulativeWeights;
    TArray<int32> NextHops;
};
