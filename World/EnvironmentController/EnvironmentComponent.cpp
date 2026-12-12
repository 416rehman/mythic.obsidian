#include "EnvironmentComponent.h"

#include "Mythic.h"
#include "MythicEnvironmentSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

UEnvironmentComponent::UEnvironmentComponent() {}

void UEnvironmentComponent::BeginPlay() {
    Super::BeginPlay();
    UGameInstance *GameInstance = GetWorld()->GetGameInstance();
    if (!GameInstance) {
        UE_LOG(Myth, Error, TEXT("UEnvironmentComponent::BeginPlay: GameInstance is null"));
        return;
    }
    UMythicEnvironmentSubsystem *EnvironmentSubsystem = GameInstance->GetSubsystem<UMythicEnvironmentSubsystem>();
    if (!EnvironmentSubsystem) {
        UE_LOG(Myth, Error, TEXT("UEnvironmentComponent::BeginPlay: EnvironmentSubsystem is null"));
        return;
    }
    if (auto Controller = EnvironmentSubsystem->GetEnvironmentController()) {
        OnEnvironmentControllerRegistered(Controller);
    }
    else {
        EnvironmentSubsystem->OnEnvironmentControllerRegisterDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::OnEnvironmentControllerRegistered);
    }
}

void UEnvironmentComponent::OnEnvironmentControllerRegistered(AMythicEnvironmentController *EnvironmentController) {
    if (!EnvironmentController) {
        UE_LOG(Myth, Error, TEXT("UEnvironmentComponent::OnEnvironmentControllerRegistered: EnvironmentController is null"));
        return;
    }

    EnvironmentController->HourChangeDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnHourChanged);
    EnvironmentController->DayTimeChangeDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnDaytimeChanged);
    EnvironmentController->DayChangeDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnDayChanged);
    EnvironmentController->MonthChangeDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnMonthChanged);
    EnvironmentController->YearChangeDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnYearChanged);
    EnvironmentController->WeatherTransitionDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnWeatherChangeStarted);
    EnvironmentController->WeatherChangeDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnWeatherChanged);
    EnvironmentController->TargetWeatherReachedDelegate.AddUniqueDynamic(this, &UEnvironmentComponent::CallOnTargetWeatherReached);

    if (const UMythicClockSubsystem *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        const EDayTime DayPhase = Clock->GetDayPhase();
        CallOnDaytimeChanged(DayPhase, DayPhase);
    }

    if (auto CurrentWeather = EnvironmentController->GetCurrentWeather()) {
        this->CallOnWeatherChanged(CurrentWeather->Tag, CurrentWeather->Tag);
    }
}
