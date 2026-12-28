// Copyright Stellar Games. All Rights Reserved.

#include "MythicWorldClockWidget.h"
#include "Engine/World.h"

#include "Animation/WidgetAnimation.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TimerManager.h"
#include "UI/MythicHUDLayout.h"
#include "UI/Settings/MythicUserSettings.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"

#define LOCTEXT_NAMESPACE "Mythic"

namespace {
const FName Clock_HourFrac(TEXT("HourFrac"));
const FName Clock_Weather(TEXT("Weather"));
const FName Clock_PrevWeather(TEXT("PrevWeather"));
const FName Clock_Transition(TEXT("Transition"));
const FName Clock_MoonPhase(TEXT("MoonPhase"));
const FName Clock_Season(TEXT("Season"));
const FName Clock_Sunrise(TEXT("Sunrise"));
const FName Clock_Sunset(TEXT("Sunset"));
const FName Clock_FacePx(TEXT("FacePx"));
bool UseStillSky() {
    const auto *Settings = UMythicUserSettings::Get();
    return Settings && Settings->GetReducedInterfaceMotion();
}

constexpr float Clock_EaseInterval = 1.0f / 30.0f;

constexpr float Clock_DimTint = 0.60f;

FText DayTimeText(EDayTime DayTime) {
    switch (DayTime) {
        case EDayTime::Morning:
            return LOCTEXT("DayMorning", "Morning");
        case EDayTime::Afternoon:
            return LOCTEXT("DayAfternoon", "Afternoon");
        case EDayTime::Evening:
            return LOCTEXT("DayEvening", "Evening");
        case EDayTime::Night:
            return LOCTEXT("DayNight", "Night");
        default:
            return FText::GetEmpty();
    }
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
    return FText::FromString(FString::Printf(TEXT("%02d:%02d"), FMath::Clamp(Hour, 0, 23), FMath::Clamp(Minute, 0, 59)));
}

FText UMythicWorldClockWidget::FormatDayLine(uint8 DayTime, uint8 Season) {
    return FormatPhaseLine(DayTime, Season, -1);
}

FText UMythicWorldClockWidget::FormatPhaseLine(uint8 DayTime, uint8 Season, int32 DayOfMonth) {
    const FText Phase = DayTimeText(static_cast<EDayTime>(DayTime));
    const FText Seas = SeasonText(static_cast<ESeason>(Season));

    FText Line;
    if (Phase.IsEmpty()) {
        Line = Seas;
    }
    else if (Seas.IsEmpty()) {
        Line = Phase;
    }
    else {
        Line = FText::Format(LOCTEXT("ClockPhaseLine", "{0} · {1}"), Phase, Seas);
    }
    if (DayOfMonth >= 0) {
        Line = FText::Format(LOCTEXT("ClockPhaseLineDay", "Day {0} · {1}"), FText::AsNumber(DayOfMonth), Line);
    }
    return Line;
}

void UMythicWorldClockWidget::NativeConstruct() {
    Super::NativeConstruct();

    FaceMID = Img_Face ? Img_Face->GetDynamicMaterial() : nullptr;
    if (FaceMID) {
        const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
        FaceMID->SetScalarParameterValue(Clock_Sunrise, Settings->DawnHour);
        FaceMID->SetScalarParameterValue(Clock_Sunset, Settings->NightHour);
        FaceMID->SetScalarParameterValue(Clock_FacePx, Img_Face->GetBrush().GetImageSize().X);
        FaceMID->SetScalarParameterValue(Clock_Transition, 1.0f);
        FaceMID->SetScalarParameterValue(Clock_Weather, 0.0f);
        FaceMID->SetScalarParameterValue(Clock_PrevWeather, 0.0f);
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::ApplyMotionPreference);
    }
    ApplyMotionPreference();
    if (Txt_Phase) {
        Txt_Phase->SetRenderOpacity(0.0f);
    }
    SkyIndex = INDEX_NONE;

    const auto Collapse = [](UWidget *W) {
        if (W) {
            W->SetVisibility(ESlateVisibility::Collapsed);
        }
    };
    Collapse(Img_Face);
    Collapse(Txt_Time);
    Collapse(Txt_Phase);
    bChildrenShown = false;
    bPhaseWordShown = false;
    CurrentKind.Reset();

    if (UWorld *World = GetWorld()) {
        TWeakObjectPtr<UMythicWorldClockWidget> WeakThis(this);
        LayoutTimer = World->GetTimerManager().SetTimerForNextTick([WeakThis]() {
            UMythicWorldClockWidget *Self = WeakThis.Get();
            UMythicHUDLayout *Layout = Self ? Self->FindLayout() : nullptr;
            if (!Layout) {
                return;
            }
            Layout->SetElementDimTint(Self, Clock_DimTint);
            Layout->OnHUDRevealChanged.AddUObject(Self, &UMythicWorldClockWidget::HandleRevealChanged);
            Self->HandleRevealChanged(Layout->IsHUDRevealed());
        });
    }

    if (UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
        Clock->OnCalendarChanged.AddUObject(this, &ThisClass::HandleCalendarChanged);
        RefreshCalendar(Clock->GetTimespan());
        RefreshPhaseLine();
    }
    if (auto *LivingWorld = UWorld::GetSubsystem<UMythicWeatherViewSubsystem>(GetWorld())) {
        Simulation = LivingWorld;
        LivingWorld->OnWeatherChanged.AddUObject(this, &ThisClass::RefreshWeather);
        RefreshWeather();
    }
}

void UMythicWorldClockWidget::ApplyMotionPreference() {
    const bool bStill = UseStillSky();
    if (FaceMID) {
        FaceMID->SetScalarParameterValue(TEXT("ReducedMotion"), bStill ? 1.f : 0.f);
    }
    if (!bStill) return;
    if (Anim_PhaseLine) StopAnimation(Anim_PhaseLine);
    if (Txt_Phase) Txt_Phase->SetRenderOpacity(bPhaseWordShown ? 1.f : 0.f);
    if (UWorld *World = GetWorld()) World->GetTimerManager().ClearTimer(TransitionTimer);
    if (FaceMID) FaceMID->SetScalarParameterValue(Clock_Transition, 1.f);
}

void UMythicWorldClockWidget::NativeDestruct() {
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnInterfaceChanged.RemoveAll(this);
    }
    if (const UWorld *World = GetWorld()) {
        FTimerManager &Timers = World->GetTimerManager();
        if (UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
            Clock->OnCalendarChanged.RemoveAll(this);
        }
        Timers.ClearTimer(LayoutTimer);
        Timers.ClearTimer(TransitionTimer);
    }
    if (auto *LivingWorld = Simulation.Get()) {
        LivingWorld->OnWeatherChanged.RemoveAll(this);
        Simulation.Reset();
    }
    if (UMythicHUDLayout *Layout = FindLayout()) {
        Layout->OnHUDRevealChanged.RemoveAll(this);
    }
    Super::NativeDestruct();
}

UMythicHUDLayout *UMythicWorldClockWidget::FindLayout() const {
    return GetTypedOuter<UMythicHUDLayout>();
}

void UMythicWorldClockWidget::RefreshWeather() {
    const auto *LivingWorld = Simulation.Get();
    if (!LivingWorld) {
        return;
    }

    // The face leads the sky. Two distinct fronts can share a gameplay tag.
    const auto &Weather = LivingWorld->GetProjection();
    const int32 Front = Weather.Next != INDEX_NONE ? Weather.Next : Weather.Current;
    const auto &Rows = GetDefault<UMythicWorldSimulationSettings>()->WeatherTypes;
    if (!Rows.IsValidIndex(Front)) {
        return;
    }
    if (Front == SkyIndex) return;
    SkyIndex = Front;
    const uint8 Kind = Rows[Front].SkyFaceIndex;
    if (!CurrentKind.IsSet()) {
        // A late join sees the active front without replaying a change from clear skies.
        CurrentKind = Kind;
        RefreshPhaseLine();
        if (FaceMID) {
            FaceMID->SetScalarParameterValue(Clock_Weather, Kind);
            FaceMID->SetScalarParameterValue(Clock_PrevWeather, Kind);
        }
        return;
    }
    if (CurrentKind.GetValue() != Kind) {
        BeginWeatherEase(CurrentKind.GetValue(), Kind);
    }
    RefreshPhaseLine();
}

void UMythicWorldClockWidget::HandleCalendarChanged(FTimespan Previous, FTimespan Current) {
    if (Previous.GetTicks() / ETimespan::TicksPerMinute == Current.GetTicks() / ETimespan::TicksPerMinute) {
        return;
    }
    RefreshCalendar(Current);
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    if (Settings->GetDayPhase(Previous.GetHours()) != Settings->GetDayPhase(Current.GetHours())
        || Settings->GetSeason(Previous) != Settings->GetSeason(Current)) {
        RefreshPhaseLine();
    } else if (bShowDayCount && Previous.GetDays() != Current.GetDays()) {
        RefreshPhaseLine();
    }
}

void UMythicWorldClockWidget::RefreshCalendar(FTimespan Calendar) {
    if (!bChildrenShown) {
        bChildrenShown = true;
        const auto Show = [](UWidget *W) {
            if (W) {
                W->SetVisibility(ESlateVisibility::HitTestInvisible);
            }
        };
        Show(Img_Face);
        Show(Txt_Time);
        Show(Txt_Phase);
    }

    if (FaceMID) {
        const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
        const float DayFraction = static_cast<float>(FMath::Frac(Calendar.GetTotalDays()));
        const float SeasonFraction = static_cast<float>(FMath::Frac(Calendar.GetTotalDays() / Settings->GetSeasonLength().GetTotalDays()));
        FaceMID->SetScalarParameterValue(Clock_HourFrac, DayFraction);
        FaceMID->SetScalarParameterValue(Clock_MoonPhase, Settings->GetMoonPhase(Calendar));
        FaceMID->SetScalarParameterValue(Clock_Season, static_cast<float>(Settings->GetSeason(Calendar)) + SeasonFraction);
    }
    if (Txt_Time) {
        Txt_Time->SetText(FormatClockTime(Calendar.GetHours(), Calendar.GetMinutes()));
    }
}

void UMythicWorldClockWidget::BeginWeatherEase(uint8 FromKind, uint8 ToKind) {
    CurrentKind = ToKind;
    TransitionT = 0.0f;
    if (FaceMID) {
        FaceMID->SetScalarParameterValue(Clock_PrevWeather, static_cast<float>(FromKind));
        FaceMID->SetScalarParameterValue(Clock_Weather, static_cast<float>(ToKind));
        FaceMID->SetScalarParameterValue(Clock_Transition, 0.0f);
    }
    if (UseStillSky()) {
        ApplyMotionPreference();
        return;
    }
    if (UWorld *World = GetWorld()) {
        if (!World->GetTimerManager().IsTimerActive(TransitionTimer)) {
            World->GetTimerManager().SetTimer(TransitionTimer,
                                              FTimerDelegate::CreateWeakLambda(this, [this]() { TickWeatherEase(); }),
                                              Clock_EaseInterval, true);
        }
    }
}

void UMythicWorldClockWidget::TickWeatherEase() {
    TransitionT += Clock_EaseInterval / FMath::Max(WeatherEaseSeconds, 0.01f);
    const float K = FMath::Clamp(TransitionT, 0.0f, 1.0f);
    if (FaceMID) {
        FaceMID->SetScalarParameterValue(Clock_Transition, K * K * (3.0f - 2.0f * K));
    }
    if (TransitionT >= 1.0f) {
        TransitionT = 1.0f;
        if (FaceMID) {
            FaceMID->SetScalarParameterValue(Clock_Transition, 1.0f);
        }
        if (const UWorld *World = GetWorld()) {
            World->GetTimerManager().ClearTimer(TransitionTimer);
        }
    }
}

void UMythicWorldClockWidget::RefreshPhaseLine() {
    const UWorld *World = GetWorld();
    const auto *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!Txt_Phase || !Clock) {
        return;
    }
    const auto *Settings = GetDefault<UMythicClockSettings>();
    const FTimespan Calendar = Clock->GetTimespan();
    const int32 DayOfMonth = bShowDayCount ? Settings->GetDateTime(Calendar).GetDay() : INDEX_NONE;
    const FText Phase = FormatPhaseLine(static_cast<uint8>(Settings->GetDayPhase(Calendar.GetHours())),
                                        static_cast<uint8>(Settings->GetSeason(Calendar)), DayOfMonth);
    const auto &Rows = GetDefault<UMythicWorldSimulationSettings>()->WeatherTypes;
    const FText Sky = Rows.IsValidIndex(SkyIndex) ? Rows[SkyIndex].SkyName : FText::GetEmpty();
    Txt_Phase->SetText(Sky.IsEmpty() ? Phase : FText::Format(LOCTEXT("SkyAndCalendar", "{0}\n{1}"), Phase, Sky));
}

void UMythicWorldClockWidget::ShowPhaseWord() {
    RefreshPhaseLine();
    if (!bPhaseWordShown) {
        bPhaseWordShown = true;
        if (Anim_PhaseLine && !UseStillSky()) {
            PlayAnimationForward(Anim_PhaseLine);
        }
        else if (Txt_Phase) {
            Txt_Phase->SetRenderOpacity(1.0f);
        }
    }
}

void UMythicWorldClockWidget::HidePhaseWord() {
    if (!bPhaseWordShown) {
        return;
    }
    bPhaseWordShown = false;
    if (Anim_PhaseLine && !UseStillSky()) {
        PlayAnimationReverse(Anim_PhaseLine);
    }
    else if (Txt_Phase) {
        Txt_Phase->SetRenderOpacity(0.0f);
    }
}

void UMythicWorldClockWidget::HandleRevealChanged(bool bRevealed) {
    if (bRevealed) {
        ShowPhaseWord();
    } else {
        HidePhaseWord();
    }
}

#undef LOCTEXT_NAMESPACE
