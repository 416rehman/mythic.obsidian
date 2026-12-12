
#pragma once

#include "CoreMinimal.h"
#include "EnvironmentTypes.h"
#include "Mythic.h"
#include "Engine/DirectionalLight.h"
#include "GameFramework/Actor.h"
#include "Mythic/Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "MythicEnvironmentController.generated.h"

class UMaterialParameterCollectionInstance;
class UExponentialHeightFogComponent;
class USkyAtmosphereComponent;
class ASkyAtmosphere;
class AExponentialHeightFog;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDayTimeChangedSignature, EDayTime, PrevDayTime, EDayTime, NewDayTime);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnHourChangedSignature, int32, PrevHour, int32, NewHour);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDayChangedSignature, int32, PrevDay, int32, NewDay);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FOnMonthChangedSignature, int32, PrevMonth, int32, NewMonth, ESeason, PrevSeason, ESeason, NewSeason);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnYearChangedSignature, int32, PrevYear, int32, NewYear);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnWeatherChangeStartSignature, FGameplayTag, FromWeather, FGameplayTag, ToWeather, float, TransitionLength);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnWeatherChangeSignature, FGameplayTag, PreviousWeather, FGameplayTag, NewWeather);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTargetWeatherReachedSignature, FGameplayTag, TargetWeather);


UCLASS(Blueprintable, BlueprintType)
class MYTHIC_API AMythicEnvironmentController : public AActor, public IMythicSaveableActor {
    GENERATED_BODY()

#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicFoliageWindTest;
#endif

    uint64 WeatherHandle = 0;
    bool bWeatherPaused = false;

    UPROPERTY()
    UExponentialHeightFogComponent *FogComponent = nullptr;

    UPROPERTY()
    USkyAtmosphereComponent *SkyAtmosphereComponent = nullptr;

    void HandleCalendarChanged(FTimespan Previous, FTimespan Current);
    void UpdateLighting(FTimespan Calendar, bool bNewDay) const;
    void PublishWeather() const;
    void WeatherTick();
    void HandleWeatherTransition();
    void CycleWeather();
    void SetWeatherTransition(const FWeatherCycleInfo &NewWeatherCycle);

    float NightLightIntensity;

public:
    AMythicEnvironmentController();

    virtual void OnConstruction(const FTransform &Transform) override;

    virtual void SerializeCustomData(TArray<uint8> &OutCustomData) override;
    virtual void DeserializeCustomData(const TArray<uint8> &InCustomData) override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    // Bool to update the directional lights
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time of Day Controller")
    bool bUpdateDirectionalLights = true;

    // Directional light that will act as the sun
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time of Day Controller", meta = (EditCondition = "bUpdateDirectionalLights"))
    ADirectionalLight *DaytimeDirectionalLight;

    // Night time directional light that will act as the moon
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Time of Day Controller", meta = (EditCondition = "bUpdateDirectionalLights"))
    ADirectionalLight *NighttimeDirectionalLight;

    // Weather types
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    TArray<TObjectPtr<UWeatherType>> WeatherTypes;

    // The Material Parameter Collection used by the weather system
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    UMaterialParameterCollection *WeatherMPC;

    // The in-game time it takes for a weather transition to complete
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather", meta = (ClampMin = "10"))
    float TransitionDurationInMins = 30.0f;

    // Significance of the World Chronicle beat posted when the calendar SEASON turns ("Winter descends"). Must be >= the
    // chronicle's MinSignificance (default 0.5) to surface; defaults slightly above a routine weather beat since a season
    // change is a bigger world event. 0 disables the beat. (Season changes always fire; only the news beat is gated here.)
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather", meta = (UIMin = "0.0"))
    float SeasonNewsSignificance = 0.6f;

    // The exponential height fog actor
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    AExponentialHeightFog *ExponentialHeightFog;

    // The sky atmosphere actor in the scene
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Time of Day Controller | Weather")
    ASkyAtmosphere *SkyAtmosphere;

private:
    UPROPERTY(Replicated, SaveGame)
    UWeatherType *GuaranteedTargetWeather;

    UPROPERTY(ReplicatedUsing=OnRep_WeatherTransition, SaveGame)
    FWeatherCycleInfo WeatherTransition;

    UPROPERTY(ReplicatedUsing=OnRep_CurrentWeather, SaveGame)
    UWeatherType *CurrentWeather;

    UPROPERTY(SaveGame)
    FTimespan WeatherChangedAt;

    UPROPERTY()
    TArray<FCollectionScalarParameter> TransitionFromScalarValues;

    UPROPERTY()
    TArray<FCollectionVectorParameter> TransitionFromVectorValues;

    float CachedFogHeightFalloff;

    float CachedFogDensity;

    FTimespan TransitionStartedAt;

    bool isCurrentWeatherExpired() const;

    UPROPERTY(ReplicatedUsing=OnRep_WindTarget, SaveGame)
    FMythicWindTarget WindTarget;

    // Dynamic Wind speed in m/s when the material collection's WindSpeed is one.
    UPROPERTY(EditAnywhere, Category = "Weather|Wind", meta = (ClampMin = "0.0"))
    float FullWindSpeedMetersPerSecond = 10.0f;

    TWeakObjectPtr<UMaterialParameterCollectionInstance> WindCollection;

    void BindWindCollection();
    void UpdateFoliageWind() const;

    UFUNCTION()
    void OnRep_WindTarget();

    void ApplyWeatherVisuals(const UWeatherType *Weather);

public:
    UFUNCTION()
    void OnRep_CurrentWeather(UWeatherType *PreviousWeather);

    UFUNCTION()
    void OnRep_WeatherTransition();

    UFUNCTION(BlueprintPure, Category = "Time of Day Controller")
    FTimespan GetTimespan() const;

    UFUNCTION(BlueprintPure, Category = "Time of Day Controller")
    FDateTime GetDateTime() const;

    bool IsWeatherPaused() const;

    UFUNCTION(BlueprintCallable, Category = "Time of Day Controller")
    UWeatherType *GetCurrentWeather() const { return this->CurrentWeather; }

    UWeatherType *GetGuaranteedTargetWeather() const { return this->GuaranteedTargetWeather; }

    void GetWeatherTransitionInfo(bool &bActive, FGameplayTag &TargetTag, float &Progress, double &ElapsedMinutes, float &LengthMinutes) const {
        bActive = !this->WeatherTransition.TransitionToWeather.IsNull();
        const UWeatherType *Target = this->WeatherTransition.TransitionToWeather.Get();
        TargetTag = (Target && Target->Tag.IsValid()) ? Target->Tag : FGameplayTag();
        ElapsedMinutes = (GetTimespan() - TransitionStartedAt).GetTotalMinutes();
        LengthMinutes = this->TransitionDurationInMins;
        Progress = ComputeWeatherTransitionProgress(this->WeatherTransition.bSetInstantly, ElapsedMinutes, LengthMinutes);
    }

    const TArray<TObjectPtr<UWeatherType>> &GetWeatherTypes() const { return WeatherTypes; }

    UWeatherType *GetWeatherTypeByTag(FGameplayTag Tag) const;

    float GetSunPositionForCurrentTime() const;

    UWeatherType *GetNextWeatherTypeToReachTargetWeather(UWeatherType *FromWeather, UWeatherType *TargetWeather);

    static float ComputeWeatherTransitionProgress(bool bSetInstantly, double ElapsedMinutes, float DurationMinutes) {
        if (bSetInstantly || DurationMinutes <= 0.0f) {
            return 1.0f;
        }
        return FMath::Clamp(static_cast<float>(ElapsedMinutes / DurationMinutes), 0.0f, 1.0f);
    }

    void SetGuaranteedTargetWeather(FGameplayTag TargetWeather);
    void PauseWeather();
    void ResumeWeather();

    void SetWindTargetPosition(const FLinearColor &Position);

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

private:
    friend class UMythicEnvironmentSubsystem;
};
