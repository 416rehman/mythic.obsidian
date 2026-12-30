// Copyright Stellar Games. All Rights Reserved.

#include "MythicWorldClockWidget.h"
#include "Engine/World.h"

#include "Animation/WidgetAnimation.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicHUDLayout.h"
#include "UI/Settings/MythicUserSettings.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"

#define LOCTEXT_NAMESPACE "Mythic"

namespace {
bool UseStillSky() {
    const auto *Settings = UMythicUserSettings::Get();
    return Settings && Settings->GetReducedInterfaceMotion();
}

FText SeasonText(ESeason Season) {
    switch (Season) {
        case ESeason::Spring:
            return LOCTEXT("SeasonSpring", "Spring");
        case ESeason::Summer:
            return LOCTEXT("SeasonSummer", "Summer");
        case ESeason::Autumn:
            return LOCTEXT("SeasonAutumn", "Autumn");
        case ESeason::Winter:
            return LOCTEXT("SeasonWinter", "Winter");
        default:
            return FText::GetEmpty();
    }
}

}


FText UMythicWorldClockWidget::FormatClockTime(int32 Hour, int32 Minute) {
    FNumberFormattingOptions Digits = FNumberFormattingOptions::DefaultNoGrouping();
    Digits.SetMinimumIntegralDigits(2);
    return FText::Format(LOCTEXT("SkyTime", "{0}:{1}"),
        FText::AsNumber(FMath::Clamp(Hour, 0, 23), &Digits), FText::AsNumber(FMath::Clamp(Minute, 0, 59), &Digits));
}

void UMythicWorldClockWidget::NativeConstruct() {
    Super::NativeConstruct();

    FaceMID = Img_Face->GetDynamicMaterial();
    if (FaceMID) {
        FaceMID->SetScalarParameterValue(FMythicUIStyle::Get().SkyReadyParameter, 0.f);
        if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->WatchWind(*FaceMID);
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::ApplyMotionPreference);
    }
    ApplyMotionPreference();
    Txt_Phase->SetRenderOpacity(0.f);
    Img_Face->SetVisibility(ESlateVisibility::Collapsed);
    Txt_Time->SetVisibility(ESlateVisibility::Collapsed);
    Txt_Phase->SetVisibility(ESlateVisibility::Collapsed);
    bChildrenShown = false;
    bRevealed = false;
    bCaptionVisible = false;

    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) {
        Layout->OnHUDRevealChanged.AddUObject(this, &ThisClass::HandleRevealChanged);
        HandleRevealChanged(Layout->IsHUDRevealed());
    }
    if (auto *LivingWorld = UWorld::GetSubsystem<UMythicWeatherViewSubsystem>(GetWorld())) {
        Simulation = LivingWorld;
        LivingWorld->OnEnvironmentControllerRegisterDelegate.AddDynamic(this, &ThisClass::HandleSkyReady);
        LivingWorld->OnWeatherChanged.AddUObject(this, &ThisClass::RefreshWeather);
    }
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) {
        Clock->OnCalendarChanged.AddUObject(this, &ThisClass::HandleCalendarChanged);
        RefreshWeather();
    }
}

void UMythicWorldClockWidget::ApplyMotionPreference() {
    const bool bStill = UseStillSky();
    if (FaceMID) {
        FaceMID->SetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter, bStill ? 1.f : 0.f);
    }
    if (!bStill) return;
    if (Anim_PhaseLine) StopAnimation(Anim_PhaseLine);
    Txt_Phase->SetRenderOpacity(bCaptionVisible ? 1.f : 0.f);
}

void UMythicWorldClockWidget::NativeDestruct() {
    if (FaceMID) {
        if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->ReleaseWind(*FaceMID);
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.RemoveAll(this);
    }
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) {
        Clock->OnCalendarChanged.RemoveAll(this);
    }
    if (auto *LivingWorld = Simulation.Get()) {
        LivingWorld->OnEnvironmentControllerRegisterDelegate.RemoveDynamic(this, &ThisClass::HandleSkyReady);
        LivingWorld->OnWeatherChanged.RemoveAll(this);
        Simulation.Reset();
    }
    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) {
        Layout->OnHUDRevealChanged.RemoveAll(this);
    }
    Super::NativeDestruct();
}

void UMythicWorldClockWidget::HandleSkyReady(AMythicEnvironmentController *Sky) {
    RefreshWeather();
}

void UMythicWorldClockWidget::RefreshWeather() {
    // The collection defaults include both rain and snow until the sky has applied the first projection.
    const auto *View = Simulation.Get();
    const bool bReady = View && View->GetEnvironmentController() && View->GetProjection().Current != INDEX_NONE;
    if (FaceMID) FaceMID->SetScalarParameterValue(FMythicUIStyle::Get().SkyReadyParameter, bReady ? 1.f : 0.f);
    if (const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) {
        const FTimespan Calendar = Clock->GetTimespan();
        RefreshCalendar(Calendar);
        RefreshPhaseLine(Calendar);
    }
}

void UMythicWorldClockWidget::HandleCalendarChanged(FTimespan Previous, FTimespan Current) {
    if (Previous.GetTicks() / ETimespan::TicksPerMinute == Current.GetTicks() / ETimespan::TicksPerMinute) {
        return;
    }
    RefreshCalendar(Current);
    const auto *Settings = GetDefault<UMythicClockSettings>();
    if (Settings->GetSeason(Previous) != Settings->GetSeason(Current)
        || (bShowDayCount && Previous.GetDays() != Current.GetDays())) {
        RefreshPhaseLine(Current);
    }
}

void UMythicWorldClockWidget::RefreshCalendar(FTimespan Calendar) {
    if (!bChildrenShown) {
        bChildrenShown = true;
        Img_Face->SetVisibility(ESlateVisibility::HitTestInvisible);
        Txt_Time->SetVisibility(ESlateVisibility::HitTestInvisible);
        Txt_Phase->SetVisibility(ESlateVisibility::HitTestInvisible);
    }

    if (FaceMID) {
        const auto &Style = FMythicUIStyle::Get();
        const auto *Settings = GetDefault<UMythicClockSettings>();
        if (const auto *Sky = Simulation.IsValid() ? Simulation->GetEnvironmentController() : nullptr) {
            FaceMID->SetScalarParameterValue(Style.SkyPitchParameter, Sky->GetSunPositionForCurrentTime());
        }
        const float SeasonFraction = static_cast<float>(FMath::Frac(Calendar.GetTotalDays() / Settings->GetSeasonLength().GetTotalDays()));
        FaceMID->SetScalarParameterValue(Style.SkyMoonParameter, Settings->GetMoonPhase(Calendar));
        FaceMID->SetScalarParameterValue(Style.SkySeasonParameter, static_cast<float>(Settings->GetSeason(Calendar)) + SeasonFraction);
    }
    Txt_Time->SetText(FormatClockTime(Calendar.GetHours(), Calendar.GetMinutes()));
}

void UMythicWorldClockWidget::RefreshPhaseLine(FTimespan Calendar) {
    const auto *Settings = GetDefault<UMythicClockSettings>();
    FText Date = SeasonText(Settings->GetSeason(Calendar));
    if (bShowDayCount) {
        Date = FText::Format(LOCTEXT("SkyDate", "{0} {1}"), Date, FText::AsNumber(Settings->GetDateTime(Calendar).GetDay()));
    }
    const auto &Rows = GetDefault<UMythicWorldSimulationSettings>()->WeatherTypes;
    const int32 Current = Simulation.IsValid() ? Simulation->GetProjection().Current : INDEX_NONE;
    const FText Sky = Rows.IsValidIndex(Current) ? Rows[Current].SkyName : FText::GetEmpty();
    Txt_Phase->SetText(Sky.IsEmpty() ? Date : FText::Format(LOCTEXT("SkyAndSeason", "{0}\n{1}"), Date, Sky));
}

void UMythicWorldClockWidget::HandleRevealChanged(bool bShow) {
    const auto *Settings = UMythicUserSettings::Get();
    const auto Mode = Settings ? Settings->HUDMode(EMythicHUDGroup::Clock) : EMythicHUDMode::Contextual;
    bShow = Mode == EMythicHUDMode::Always || (bShow && Mode != EMythicHUDMode::Off);
    if (FaceMID && bShow && !bRevealed) {
        FaceMID->SetScalarParameterValue(FMythicUIStyle::Get().ClothFocusParameter, float(FPlatformTime::Seconds() - GStartTime));
    }
    bRevealed = bShow;
    const bool bShowCaption = bShow && Settings && Settings->GetNavigationLabels();
    if (bShowCaption == bCaptionVisible) return;
    bCaptionVisible = bShowCaption;

    if (!Anim_PhaseLine || UseStillSky()) {
        Txt_Phase->SetRenderOpacity(bShowCaption ? 1.f : 0.f);
    } else if (bShowCaption) {
        PlayAnimationForward(Anim_PhaseLine);
    } else {
        PlayAnimationReverse(Anim_PhaseLine);
    }
}

#undef LOCTEXT_NAMESPACE
