
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "MythicSurvivalComponent.generated.h"

class UMythicAbilitySystemComponent;
struct FMythicExposureFlow;
struct FMythicSurvivalValues;
struct FMythicMappedSurvivalStatus;

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicSurvivalComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicSurvivalComponent();

    static void ClassifyWeather(const FGameplayTag &WeatherTag, bool &bOutCold, bool &bOutWet);

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    friend class UMythicAbilitySystemComponent;
    void StartRates(UMythicAbilitySystemComponent &ASC);
    void StopRates();
    void OnExposureTag(FGameplayTag Tag, int32 Count);
    void RefreshExposure();
    FMythicExposureFlow EvaluateExposure(float Warmth, float Wetness, float MaxWarmth, float MaxWetness) const;
    void ScheduleExposure(const FMythicSurvivalValues &Sample);
    void NotifyStatus(const FMythicMappedSurvivalStatus &Status, bool bOnset) const;

    double ExposureAt = 0.;
    TWeakObjectPtr<UMythicAbilitySystemComponent> HandlesOwnerASC;
};
