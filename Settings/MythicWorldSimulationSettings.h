#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "World/Death/MythicCemeteryRules.h"
#include "World/Death/MythicCorpseHazard.h"
#include "World/Death/MythicEpitaph.h"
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
    /** Food reserves in supply units below which a faction enters famine, zero or less. Raise to warn sooner or lower to tolerate a deeper shortage before World Record informs local NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Economy", meta = (ClampMax = "0"))
    float FamineFoodThreshold;

    /** Maximum nominations, settlement transfers and permanent deaths applied per simulation step, at least one. Raise it for faster succession or lower it to spread large battles across more steps. */
    UPROPERTY(Config, EditAnywhere, Category = "Population", meta = (ClampMin = "1"))
    int32 MaxPopulationCommandsPerTick;

    /** NPC roles whose deaths cost military supplies as well as population. Add a role to include it in the faction's arms loss. */
    UPROPERTY(Config, EditAnywhere, Category = "Population", meta = (Categories = "NPC.Role"))
    TArray<FGameplayTag> ArmedRoles;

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

    /** Sets the cost and strength of corpse disease, settlement sanitation and carrion attraction.
     * Raise budgets to cover more bodies or lower them to reduce server work. */
    UPROPERTY(Config, EditAnywhere, Category = "Corpse Hazards")
    FMythicCorpseHazardConfig CorpseHazards;

    /** Required authority Clock cadence ID. Shorter intervals refresh disease sooner at higher server cost.
     * Longer intervals reduce overlap work and lengthen the resulting disease effects. */
    UPROPERTY(Config, EditAnywhere, Category = "Corpse Hazards")
    FName CorpseHazardCadenceId;

    /** Status applied to nearby bodies when a corpse becomes contagious. Select a world exposure whose GAS curves use disease severity as their input. */
    UPROPERTY(Config, EditAnywhere, Category = "Corpse Hazards", meta = (Categories = "Status.Type"))
    FGameplayTag DiseaseStatus;

    /** Rules controlling which deaths warrant graves in settlement or wild Cemeteries and how grave yards are spaced and capped. Raise thresholds to reserve memorials for major figures or lower them to record more fallen townsfolk. */
    UPROPERTY(Config, EditAnywhere, Category = "Cemetery")
    FMythicCemeteryConfig Cemetery;

    /** Authored epitaph templates matched by role and faction specificity whenever the Cemetery inscribes a new grave. Edit, add, or reorder entries to customize memorial lines stamped using Clock days and persisted grave identities. */
    UPROPERTY(Config, EditAnywhere, Category = "Cemetery")
    TArray<FMythicEpitaphTemplate> EpitaphTemplates;

    virtual FName GetCategoryName() const override { return FName("Game"); }

    bool LoadWeatherTypes(TArray<TObjectPtr<UWeatherType>> &OutAssets) const;
};
