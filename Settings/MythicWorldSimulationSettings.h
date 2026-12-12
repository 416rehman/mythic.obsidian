#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "MythicWorldSimulationSettings.generated.h"

USTRUCT()
struct FMythicSeasonalWeather {
    GENERATED_BODY()

    /** One distinct front. Its asset supplies the transition rules, lifetime, visibility, news and sky parameters. */
    UPROPERTY(EditAnywhere, Category = "Weather")
    TSoftObjectPtr<UWeatherType> Asset;

    /** Sky face shader row from 0 to 255. Choose the matching artwork for this front, including distinct skies that share a gameplay tag. */
    UPROPERTY(EditAnywhere, Category = "Weather")
    uint8 SkyFaceIndex = 0;

    /** Relative spring weight, zero or higher. Raise it for more frequent spring fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Spring = 0;

    /** Relative summer weight, zero or higher. Raise it for more frequent summer fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Summer = 0;

    /** Relative autumn weight, zero or higher. Raise it for more frequent autumn fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Autumn = 0;

    /** Relative winter weight, zero or higher. Raise it for more frequent winter fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Winter = 0;

    float Weight(ESeason Season) const;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic World Simulation"))
class MYTHIC_API UMythicWorldSimulationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    /** One row per weather asset. Order breaks ties between equally short routes and decides which front a shared gameplay tag requests. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (TitleProperty = "Asset"))
    TArray<FMythicSeasonalWeather> WeatherTypes;

    /** Collection for sky, precipitation and wind. Select the collection shared by the landscape and foliage materials. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather")
    TSoftObjectPtr<UMaterialParameterCollection> WeatherMPC;

    /** Scalar parameter for wind strength. A different name must match the collection and foliage materials. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather")
    FName WindSpeedName;

    /** Vector parameter for the wind target position. A different name must match the collection and foliage materials. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather")
    FName WindTargetName;

    /** Metres per second at full collection strength, zero or above. Raise to bend foliage more in wind or lower to calm it. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (ClampMin = "0", Units = "m/s"))
    float FullWindSpeedMetersPerSecond;

    /** Calendar minutes above zero for sky, fog and wind to blend. Raise it for slower changes or lower it for faster changes to gameplay weather. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (ClampMin = "0", Units = "min"))
    float TransitionDurationInMins;

    /** Season news significance from zero to one. Raise it for more prominent Chronicle entries, lower it for quieter entries or set it to zero to disable them. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (ClampMin = "0", ClampMax = "1"))
    float SeasonNewsSignificance;

    virtual FName GetCategoryName() const override { return FName("Game"); }

    bool LoadWeatherTypes(TArray<TObjectPtr<UWeatherType>> &OutAssets) const;
};
