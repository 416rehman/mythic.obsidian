
#pragma once

#include "CoreMinimal.h"
#include "EnvironmentComponent.h"
#include "Mythic.h"
#include "Engine/DirectionalLight.h"
#include "GameFramework/Info.h"
#include "MythicEnvironmentController.generated.h"

class UMythicWeatherViewSubsystem;
class UMaterialParameterCollectionInstance;
class UExponentialHeightFogComponent;
class USkyAtmosphereComponent;
class ASkyAtmosphere;
class AExponentialHeightFog;

UCLASS(Blueprintable, BlueprintType)
class MYTHIC_API AMythicEnvironmentController : public AInfo {
    GENERATED_BODY()

#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicFoliageWindTest;
#endif

    uint64 WeatherHandle = 0;
    FMythicEnvironmentEvents Events;
    bool bApplyingWeather = false;

    FWeatherCycleInfo Visuals;

    UPROPERTY()
    UExponentialHeightFogComponent *FogComponent = nullptr;

    UPROPERTY()
    USkyAtmosphereComponent *SkyAtmosphereComponent = nullptr;

    void HandleCalendarChanged(FTimespan Previous, FTimespan Current);
    void UpdateLighting(FTimespan Calendar, bool bNewDay) const;
    UMythicWeatherViewSubsystem *GetWeatherView() const;
    void HandleWeatherChanged();
    void ApplyWeatherVisuals();

    float NightLightIntensity = 0.f;

public:
    AMythicEnvironmentController();

    virtual void OnConstruction(const FTransform &Transform) override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    // Bool to update the directional lights
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time of Day Controller")
    bool bUpdateDirectionalLights = true;

    // Directional light that will act as the sun
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time of Day Controller", meta = (EditCondition = "bUpdateDirectionalLights"))
    ADirectionalLight *DaytimeDirectionalLight;

    // Night time directional light that will act as the moon
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time of Day Controller", meta = (EditCondition = "bUpdateDirectionalLights"))
    ADirectionalLight *NighttimeDirectionalLight;

    /** The rendering world's shared weather collection. */
    UPROPERTY(Transient, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    TObjectPtr<UMaterialParameterCollection> WeatherMPC;

    // The exponential height fog actor
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    AExponentialHeightFog *ExponentialHeightFog;

    // The sky atmosphere actor in the scene
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    ASkyAtmosphere *SkyAtmosphere;

private:
    TWeakObjectPtr<UMaterialParameterCollectionInstance> WindCollection;

    void BindWindCollection();
    void UpdateFoliageWind() const;

public:
    UFUNCTION(BlueprintPure, Category = "Time of Day Controller")
    FTimespan GetTimespan() const;

    UFUNCTION(BlueprintPure, Category = "Time of Day Controller")
    FDateTime GetDateTime() const;

    bool IsWeatherPaused() const;

    UFUNCTION(BlueprintCallable, Category = "Time of Day Controller")
    UWeatherType *GetCurrentWeather() const;

    UWeatherType *GetGuaranteedTargetWeather() const;
    void GetWeatherTransitionInfo(bool &bActive, FGameplayTag &TargetTag, float &Progress, double &ElapsedMinutes, float &LengthMinutes) const;

    const TArray<TObjectPtr<UWeatherType>> &GetWeatherTypes() const;

    UWeatherType *GetWeatherTypeByTag(FGameplayTag Tag) const;

    float GetSunPositionForCurrentTime() const;

    UWeatherType *GetNextWeatherTypeToReachTargetWeather(UWeatherType *FromWeather, UWeatherType *TargetWeather);

    static float ComputeWeatherTransitionProgress(bool bSetInstantly, double ElapsedMinutes, float DurationMinutes) {
        if (bSetInstantly || DurationMinutes <= 0.0f) {
            return 1.0f;
        }
        return FMath::Clamp(static_cast<float>(ElapsedMinutes / DurationMinutes), 0.0f, 1.0f);
    }

    /// DELEGATES ---------------------------------------------------------------
    // Called when the time of day changes - Morning, Afternoon, Evening, Night
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnDayTimeChangedSignature DayTimeChangeDelegate;

    // Called when the hour changes - 0-23
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnHourChangedSignature HourChangeDelegate;

    // One-based day within the current season.
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnDayChangedSignature DayChangeDelegate;

    // Each season occupies one calendar month.
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnMonthChangedSignature MonthChangeDelegate;

    // Called when the year changes - 1 - Infinite
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnYearChangedSignature YearChangeDelegate;

    // Called when the weather transition begins - FromWeather, ToWeather, TransitionDuration
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnWeatherChangeStartSignature WeatherTransitionDelegate;

    // Called when the weather has fully transitioned - PreviousWeather, NewWeather
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnWeatherChangeSignature WeatherChangeDelegate;

    // Called when the target weather has been reached. Can be set via SetTargetWeather.
    UPROPERTY(BlueprintAssignable, Category = "Time of Day Controller")
    FOnTargetWeatherReachedSignature TargetWeatherReachedDelegate;
};
