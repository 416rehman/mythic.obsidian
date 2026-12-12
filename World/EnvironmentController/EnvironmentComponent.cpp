#include "EnvironmentComponent.h"

#include "Engine/GameInstance.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

void FMythicEnvironmentEvents::BroadcastCalendar(FTimespan Previous, FTimespan Current, FOnHourChangedSignature &Hour,
                                                FOnDayTimeChangedSignature &Phase, FOnDayChangedSignature &Day,
                                                FOnMonthChangedSignature &Month, FOnYearChangedSignature &Year) {
    const bool bNewDay = Previous.GetDays() != Current.GetDays();
    if (!bNewDay && Previous.GetHours() == Current.GetHours()) {
        return;
    }

    const auto *Settings = GetDefault<UMythicClockSettings>();
    if (Previous.GetHours() != Current.GetHours()) {
        Hour.Broadcast(Previous.GetHours(), Current.GetHours());
        const EDayTime OldPhase = Settings->GetDayPhase(Previous.GetHours());
        const EDayTime NewPhase = Settings->GetDayPhase(Current.GetHours());
        if (OldPhase != NewPhase) {
            Phase.Broadcast(OldPhase, NewPhase);
        }
    }
    if (bNewDay) {
        const FDateTime PrevDate = Settings->GetDateTime(Previous);
        const FDateTime NewDate = Settings->GetDateTime(Current);
        Day.Broadcast(PrevDate.GetDay(), NewDate.GetDay());
        if (PrevDate.GetMonth() != NewDate.GetMonth()) {
            Month.Broadcast(PrevDate.GetMonth(), NewDate.GetMonth(), Settings->GetSeason(Previous), Settings->GetSeason(Current));
        }
        if (PrevDate.GetYear() != NewDate.GetYear()) {
            Year.Broadcast(PrevDate.GetYear(), NewDate.GetYear());
        }
    }
}

FMythicWeatherChange FMythicEnvironmentEvents::ReadWeather(const UMythicLivingWorldSubsystem &Simulation) {
    const auto &State = Simulation.WeatherProjection;
    const auto &Catalog = Simulation.WeatherCatalog;
    FMythicWeatherChange Change{
        Catalog.GetAsset(CurrentFront), Catalog.GetAsset(State.Current), Catalog.GetAsset(State.Next),
        CurrentFront != State.Current || CurrentSeed != State.CurrentSeed,
        NextFront != State.Next || NextSeed != State.NextSeed,
        Goal != INDEX_NONE && Goal == State.Current && Goal != State.Goal
    };
    CurrentFront = State.Current;
    NextFront = State.Next;
    Goal = State.Goal;
    CurrentSeed = State.CurrentSeed;
    NextSeed = State.NextSeed;
    return Change;
}

void FMythicWeatherChange::Broadcast(FOnWeatherChangeSignature &Changed, FOnWeatherChangeStartSignature &Started,
                                     FOnTargetWeatherReachedSignature &Reached) const {
    if (!Current) {
        return;
    }
    if (bReachedGoal) {
        Reached.Broadcast(Current->Tag);
    }
    if (bCurrentChanged) {
        Changed.Broadcast(Previous ? Previous->Tag : Current->Tag, Current->Tag);
    }
    if (Next && bNextChanged) {
        Started.Broadcast(Current->Tag, Next->Tag, GetDefault<UMythicWorldSimulationSettings>()->TransitionDurationInMins);
    }
}

void UEnvironmentComponent::BeginPlay() {
    Super::BeginPlay();
    UWorld *World = GetWorld();
    if (auto *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnCalendarChanged.AddUObject(this, &ThisClass::HandleCalendarChanged);
        const EDayTime Phase = Clock->GetDayPhase();
        OnDaytimeChanged.Broadcast(Phase, Phase);
    }
    const UGameInstance *GI = World->GetGameInstance();
    if (auto *LivingWorld = GI ? GI->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr) {
        Simulation = LivingWorld;
        LivingWorld->OnWeatherChanged.AddUObject(this, &ThisClass::HandleWeatherChanged);
        HandleWeatherChanged();
    }
}

void UEnvironmentComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnCalendarChanged.RemoveAll(this);
    }
    if (auto *LivingWorld = Simulation.Get()) {
        LivingWorld->OnWeatherChanged.RemoveAll(this);
        Simulation.Reset();
    }
    Events = {};
    Super::EndPlay(EndPlayReason);
}

void UEnvironmentComponent::HandleCalendarChanged(FTimespan Previous, FTimespan Current) {
    Events.BroadcastCalendar(Previous, Current, OnHourChanged, OnDaytimeChanged, OnDayChanged, OnMonthChanged, OnYearChanged);
}

void UEnvironmentComponent::HandleWeatherChanged() {
    if (const auto *LivingWorld = Simulation.Get()) {
        Events.ReadWeather(*LivingWorld).Broadcast(OnWeatherChanged, OnWeatherChangeStarted, OnTargetWeatherReached);
    }
}
