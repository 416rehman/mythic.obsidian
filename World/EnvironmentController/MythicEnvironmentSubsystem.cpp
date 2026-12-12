

#include "MythicEnvironmentSubsystem.h"

#include "Engine/GameInstance.h"
#include "EnvironmentTags.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

void UMythicEnvironmentSubsystem::SetEnvironmentController(AMythicEnvironmentController *Controller) {
    EnvironmentController = Controller;
    if (Controller) {
        OnEnvironmentControllerRegisterDelegate.Broadcast(Controller);
    }
}

AMythicEnvironmentController *UMythicEnvironmentSubsystem::GetEnvironmentController() const {
    return EnvironmentController.Get();
}

FDateTime UMythicEnvironmentSubsystem::GetCurrentTime() const {
    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    return Settings->GetDateTime(Clock ? Clock->GetTimespan() : Settings->CalendarStart);
}

FGameplayTag UMythicEnvironmentSubsystem::GetWeather() const {
    check(IsInGameThread());
    const auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>();
    return LivingWorld ? LivingWorld->Weather.Tag : FGameplayTag();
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
    const auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>();
    return LivingWorld ? LivingWorld->WeatherCatalog.GetAsset(LivingWorld->WeatherCatalog.FindTag(Tag)) : nullptr;
}

bool UMythicEnvironmentSubsystem::IsWeatherPaused() {
    const auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>();
    return LivingWorld && LivingWorld->WeatherProjection.PausedAt >= 0.0;
}

void UMythicEnvironmentSubsystem::SetTargetWeather(FGameplayTag TargetWeather) {
    if (auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld->RequestWeather(TargetWeather, false);
    }
}

void UMythicEnvironmentSubsystem::SetWeatherInstantly(FGameplayTag Weather) {
    if (auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld->RequestWeather(Weather, true);
    }
}

void UMythicEnvironmentSubsystem::SetWindTargetPosition(FVector WorldPosition) {
    if (auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>(); LivingWorld && !WorldPosition.ContainsNaN()) {
        LivingWorld->SetWindTarget(FLinearColor(WorldPosition));
    }
}

void UMythicEnvironmentSubsystem::PauseWeather() {
    if (auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld->SetWeatherPaused(true);
    }
}

void UMythicEnvironmentSubsystem::ResumeWeather() {
    if (auto *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld->SetWeatherPaused(false);
    }
}
