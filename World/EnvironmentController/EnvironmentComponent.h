
#pragma once

#include "CoreMinimal.h"
#include "EnvironmentTypes.h"
#include "Components/ActorComponent.h"
#include "EnvironmentComponent.generated.h"

class UMythicWeatherViewSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDayTimeChangedSignature, EDayTime, PrevDayTime, EDayTime, NewDayTime);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnHourChangedSignature, int32, PrevHour, int32, NewHour);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDayChangedSignature, int32, PrevDay, int32, NewDay);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FOnMonthChangedSignature, int32, PrevMonth, int32, NewMonth, ESeason, PrevSeason, ESeason, NewSeason);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnYearChangedSignature, int32, PrevYear, int32, NewYear);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnWeatherChangeStartSignature, FGameplayTag, FromWeather, FGameplayTag, ToWeather, float, TransitionLength);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnWeatherChangeSignature, FGameplayTag, PreviousWeather, FGameplayTag, NewWeather);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTargetWeatherReachedSignature, FGameplayTag, TargetWeather);

struct FMythicWeatherChange {
    const UWeatherType *Previous;
    UWeatherType *Current;
    UWeatherType *Next;
    bool bCurrentChanged;
    bool bNextChanged;
    bool bReachedGoal;

    void Broadcast(FOnWeatherChangeSignature &Changed, FOnWeatherChangeStartSignature &Started,
                   FOnTargetWeatherReachedSignature &Reached) const;
};

// Each Blueprint listener remembers its own last observation, including listeners created mid-blend.
struct FMythicEnvironmentEvents {
    static void BroadcastCalendar(FTimespan Previous, FTimespan Current, FOnHourChangedSignature &Hour,
                                  FOnDayTimeChangedSignature &Phase, FOnDayChangedSignature &Day,
                                  FOnMonthChangedSignature &Month, FOnYearChangedSignature &Year);
    FMythicWeatherChange ReadWeather(const UMythicWeatherViewSubsystem &Simulation);

private:
    int32 CurrentFront = INDEX_NONE;
    int32 NextFront = INDEX_NONE;
    int32 Goal = INDEX_NONE;
    int32 CurrentSeed = 0;
    int32 NextSeed = 0;
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UEnvironmentComponent : public UActorComponent {
    GENERATED_BODY()

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void HandleCalendarChanged(FTimespan Previous, FTimespan Current);
    void HandleWeatherChanged();

    TWeakObjectPtr<UMythicWeatherViewSubsystem> Simulation;
    FMythicEnvironmentEvents Events;

public:
    // When the hour changes. 0-23
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnHourChangedSignature OnHourChanged;

    // When the daytime changes. Morning, afternoon, evening, night
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnDayTimeChangedSignature OnDaytimeChanged;

    // When the day changes. 1-31
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnDayChangedSignature OnDayChanged;

    // When the month changes. 1-12
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnMonthChangedSignature OnMonthChanged;

    // When the year changes.
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnYearChangedSignature OnYearChanged;

    // When the weather change starts
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnWeatherChangeStartSignature OnWeatherChangeStarted;

    // When the weather changes
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnWeatherChangeSignature OnWeatherChanged;

    // When the target weather is reached
    UPROPERTY(BlueprintAssignable, Category = "Environment")
    FOnTargetWeatherReachedSignature OnTargetWeatherReached;
};
