#include "MythicSurvivalComponent.h"

#include "SurvivalCore.h"
#include "SurvivalTags.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Settings/MythicValuesSettings.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "GAS/MythicTags_GAS.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Knowledge/MythicCodexComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTagComponent.h"

namespace {
TConstArrayView<FGameplayTag> ExposureTags() {
    static const FGameplayTag Tags[] = {TAG_Status_Warm, TAG_Status_Sheltered, GAS_STATE_DEAD};
    return Tags;
}
}

UMythicSurvivalComponent::UMythicSurvivalComponent() {
    PrimaryComponentTick.bCanEverTick = false;
}

void UMythicSurvivalComponent::ClassifyWeather(const FGameplayTag &WeatherTag, bool &bOutCold, bool &bOutWet) {
    bOutCold = FMythicWeatherState::MatchesWeather(WeatherTag, Environment_Weather_Snow);
    bOutWet = bOutCold || FMythicWeatherState::MatchesWeather(WeatherTag, Environment_Weather_Rain);
}

void UMythicSurvivalComponent::StartRates(UMythicAbilitySystemComponent &ASC) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || ASC.GetOwnerActor() != GetOwner() || HandlesOwnerASC.IsValid()) return;
    HandlesOwnerASC = &ASC;
    for (const auto &Tag : ExposureTags()) {
        UMythicTagComponent::OnHeld(ASC, Tag).AddUObject(this, &ThisClass::OnExposureTag);
    }
    if (auto *View = UWorld::GetSubsystem<UMythicWeatherViewSubsystem>(GetWorld())) {
        View->OnWeatherChanged.AddUObject(this, &ThisClass::RefreshExposure);
    }
}

void UMythicSurvivalComponent::StopRates() {
    auto *ASC = HandlesOwnerASC.Get();
    if (!ASC) return;
    ExposureAt = 0.;
    if (auto *View = UWorld::GetSubsystem<UMythicWeatherViewSubsystem>(GetWorld())) {
        View->OnWeatherChanged.RemoveAll(this);
    }
    for (const auto &Tag : ExposureTags()) UMythicTagComponent::OnHeld(*ASC, Tag).RemoveAll(this);
    ASC->ClearSurvivalStates();
    HandlesOwnerASC.Reset();
}

void UMythicSurvivalComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    StopRates();
    Super::EndPlay(EndPlayReason);
}

void UMythicSurvivalComponent::OnExposureTag(FGameplayTag, int32) {
    RefreshExposure();
}

void UMythicSurvivalComponent::RefreshExposure() {
    auto *ASC = HandlesOwnerASC.Get();
    auto *Owner = ASC ? ASC->VitalOwner.Get() : nullptr;
    if (!Owner || ASC->bChangingSurvival) return;
    ASC->UpdateNeeds(Owner->GetSurvivalValues().Read(UMythicClockSubsystem::Now(*GetWorld())), false, true);
}

FMythicExposureFlow UMythicSurvivalComponent::EvaluateExposure(float Warmth, float Wetness, float MaxWarmth, float MaxWetness) const {
    const auto *ASC = HandlesOwnerASC.Get();
    if (!ASC || UMythicTagComponent::Has(ASC, GAS_STATE_DEAD)) return {};
    bool bCold = false, bWet = false;
    if (auto *View = UWorld::GetSubsystem<UMythicWeatherViewSubsystem>(GetWorld())) {
        ClassifyWeather(View->GetWeather().Tag, bCold, bWet);
    }
    const FWarmthWetnessRates Rates(UMythicValuesSettings::Get(), MaxWarmth, MaxWetness);
    return FMythicSurvivalCore::Exposure(UMythicTagComponent::Has(ASC, TAG_Status_Warm),
        UMythicTagComponent::Has(ASC, TAG_Status_Sheltered), bCold, bWet, Warmth, Wetness, Rates);
}

void UMythicSurvivalComponent::ScheduleExposure(const FMythicSurvivalValues &Sample) {
    ExposureAt = 0.;
    const auto *ASC = HandlesOwnerASC.Get();
    if (!ASC) return;
    const float Heat = Sample.Warmth.PerSecond, Moisture = Sample.Wetness.PerSecond;
    if (Heat == 0.f && Moisture == 0.f) return;
    const auto &Settings = UMythicValuesSettings::Get();
    const float Warmth = Sample.Warmth.Value, Wetness = Sample.Wetness.Value;
    const float MaxWarmth = Sample.Warmth.Maximum, MaxWetness = Sample.Wetness.Maximum;
    double Delay = 0.;
    const auto Consider = [&](double Seconds) {
        if (Seconds > 0. && FMath::IsFinite(Seconds) && (!Delay || Seconds < Delay)) Delay = Seconds;
    };
    if (Heat != 0.f) Consider((static_cast<double>(Sample.WarmthGoal) - Warmth) / Heat);
    if (Moisture != 0.f) Consider(((Moisture > 0.f ? static_cast<double>(MaxWetness) : 0.) - Wetness) / Moisture);
    // The wet chill term is sampled at the authored interval only while snow is still changing it.
    if (Moisture > 0.f && Heat < 0.f && Sample.WarmthGoal == 0.f && Settings.WetChillWarmthPerSecond > 0.f) {
        Consider(Settings.SurvivalTickInterval);
    }
    if (MaxWarmth > 0.f && MaxWetness > 0.f) {
        const uint8 ActiveStatusMask = ASC->ActiveSurvivalMask;
        const auto Thresholds = FSurvivalThresholds(Settings);
        if ((ActiveStatusMask & ESSB_Overheated) && Heat < 0.f) Consider((Thresholds.OverheatedExit * MaxWarmth - Warmth) / Heat);
        if (!(ActiveStatusMask & ESSB_Overheated) && Heat > 0.f) {
            Consider((std::nextafter(Thresholds.OverheatedEnter, 1.f) * MaxWarmth - Warmth) / Heat);
        }
        const bool bCold = (ActiveStatusMask & ESSB_Cold) != 0;
        const float Offset = Warmth / MaxWarmth - Wetness / MaxWetness * Thresholds.WetColdAggravation;
        const float Speed = Heat / MaxWarmth - Moisture / MaxWetness * Thresholds.WetColdAggravation;
        if (bCold && Speed > 0.f) Consider((Thresholds.ColdExit - Offset) / Speed);
        if (!bCold && Speed < 0.f) Consider((std::nextafter(Thresholds.ColdEnter, 0.f) - Offset) / Speed);
    }
    if (Delay > 0.) {
        ExposureAt = UMythicClockSubsystem::Now(*GetWorld()) + Delay;
    }
}

void UMythicSurvivalComponent::NotifyStatus(const FMythicMappedSurvivalStatus &Status, bool bOnset) const {
    const auto *Player = Cast<AMythicPlayerState>(GetOwner());
    if (!Player) return;
    if (auto *PC = Cast<AMythicPlayerController>(Player->GetPlayerController())) {
        PC->ClientNotifyEnvironmentHazard(Status.Name, bOnset);
    }
    if (bOnset && Status.TermTag.IsValid()) {
        if (auto *Codex = Player->GetCodexComponent()) Codex->ServerDiscoverTerm(Status.TermTag);
    }
}
