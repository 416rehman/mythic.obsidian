

#include "MythicEnvironmentSubsystem.h"

#include "Mythic.h"
#include "EnvironmentTags.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

void UMythicEnvironmentSubsystem::SetEnvironmentController(AMythicEnvironmentController *Controller) {
    this->EnvironmentController = Controller;
    if (this->EnvironmentController) {
        UE_LOG(Myth_Environment, Log, TEXT("EnvironmentController set to %s"), *Controller->GetName());
        this->OnEnvironmentControllerRegisterDelegate.Broadcast(Controller);
    }
    else {
        UE_LOG(Myth_Environment, Log, TEXT("EnvironmentController set to nullptr"));
    }
}

AMythicEnvironmentController *UMythicEnvironmentSubsystem::GetEnvironmentController() const {
    return this->EnvironmentController;
}

FDateTime UMythicEnvironmentSubsystem::GetCurrentTime() const {
    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    return Settings->GetDateTime(Clock ? Clock->GetTimespan() : Settings->CalendarStart);
}

FGameplayTag UMythicEnvironmentSubsystem::GetWeather() const {
    check(IsInGameThread());
    const UWorld *World = GetWorld();
    if (World && World->GetNetMode() != NM_Client) {
        const UMythicLivingWorldSubsystem *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>();
        return LivingWorld ? LivingWorld->Weather.Tag : FGameplayTag();
    }
    const UWeatherType *Weather = EnvironmentController ? EnvironmentController->GetCurrentWeather() : nullptr;
    return Weather ? Weather->Tag : FGameplayTag();
}

void UMythicEnvironmentSubsystem::AppendWorldTags(FGameplayTagContainer &Tags) const {
    const FGameplayTag Weather = GetWeather();
    if (Weather.IsValid()) {
        Tags.AddTag(Weather);
    }
    Tags.AddTag(GetDayTimeTag());
    Tags.AddTag(GetSeasonTag());
}

ESeason UMythicEnvironmentSubsystem::GetSeason() const {
    if (const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
        return Clock->GetSeason();
    }
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    return Settings->GetSeason(Settings->CalendarStart);
}

EDayTime UMythicEnvironmentSubsystem::GetDayTime() const {
    if (const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
        return Clock->GetDayPhase();
    }
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    return Settings->GetDayPhase(Settings->CalendarStart.GetHours());
}

FGameplayTag UMythicEnvironmentSubsystem::GetDayTimeTag() const {
    switch (GetDayTime()) {
    case EDayTime::Morning:
        return Environment_Time_Morning;
    case EDayTime::Afternoon:
        return Environment_Time_Afternoon;
    case EDayTime::Evening:
        return Environment_Time_Evening;
    case EDayTime::Night:
        return Environment_Time_Night;
    default:
        return FGameplayTag::EmptyTag;
    }
}

FGameplayTag UMythicEnvironmentSubsystem::GetSeasonTag() const {
    switch (GetSeason()) {
    case ESeason::Spring:
        return Environment_Season_Spring;
    case ESeason::Summer:
        return Environment_Season_Summer;
    case ESeason::Autumn:
        return Environment_Season_Autumn;
    case ESeason::Winter:
        return Environment_Season_Winter;
    default:
        return FGameplayTag::EmptyTag;
    }
}

UWeatherType *UMythicEnvironmentSubsystem::GetWeatherTypeByTag(FGameplayTag Tag) {
    if (!this->EnvironmentController) {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentController is not set!"));
        return nullptr;
    }

    return this->EnvironmentController->GetWeatherTypeByTag(Tag);
}

bool UMythicEnvironmentSubsystem::IsWeatherPaused() {
    if (!this->EnvironmentController) {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentController is not set!"));
        return false;
    }

    return this->EnvironmentController->IsWeatherPaused();
}

void UMythicEnvironmentSubsystem::SetTargetWeather(FGameplayTag TargetWeather) {
    if (!this->EnvironmentController) {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentController is not set!"));
        return;
    }

    this->EnvironmentController->SetGuaranteedTargetWeather(TargetWeather);
}

void UMythicEnvironmentSubsystem::SetWeatherInstantly(FGameplayTag Weather) {
    if (!this->EnvironmentController) {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentController is not set!"));
        return;
    }

    auto TargetWeather = this->EnvironmentController->WeatherTypes.FindByPredicate([&Weather](UWeatherType *WeatherType) {
        return WeatherType->Tag.MatchesTag(Weather);
    });

    if (!TargetWeather) {
        UE_LOG(Myth_Environment, Error, TEXT("The EnvironmentController does not have a weather type with the tag %s"), *Weather.ToString());
        return;
    }

    bool bSetInstantly = true;
    auto WeatherTransition = FWeatherCycleInfo(*TargetWeather, this->EnvironmentController->GetTimespan(), bSetInstantly);

    this->EnvironmentController->SetWeatherTransition(WeatherTransition);
}

void UMythicEnvironmentSubsystem::PauseWeather() {
    if (!this->EnvironmentController) {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentController is not set!"));
        return;
    }

    return this->EnvironmentController->PauseWeather();
}

void UMythicEnvironmentSubsystem::ResumeWeather() {
    if (!this->EnvironmentController) {
        UE_LOG(Myth_Environment, Error, TEXT("EnvironmentController is not set!"));
        return;
    }

    return this->EnvironmentController->ResumeWeather();
}
