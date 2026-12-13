
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "MythicSurvivalComponent.generated.h"

struct FMythicMappedSurvivalStatus;
class UMythicAttributeSet_Survival;
class UMythicAbilitySystemComponent;
struct FGameplayEffectSpec;
struct FOnAttributeChangeData;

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
    void StartRates(UMythicAbilitySystemComponent &ASC, const UMythicAttributeSet_Survival &Set);
    void StopRates();
    void OnExposureTag(FGameplayTag Tag, int32 Count);
    void OnGaugeChanged(const FOnAttributeChangeData &Change);
    void RefreshExposure();
    void AppendExposure(FGameplayEffectSpec &Spec);
    void ScheduleExposure();
    void NotifyStatus(const FMythicMappedSurvivalStatus &Status, bool bOnset) const;

    double ExposureAt = 0.;
    bool bApplyingExposure = false;
    TWeakObjectPtr<const UMythicAttributeSet_Survival> SurvivalSet;

    TWeakObjectPtr<UMythicAbilitySystemComponent> HandlesOwnerASC;
};
