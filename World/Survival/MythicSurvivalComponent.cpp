#include "MythicSurvivalComponent.h"

#include "SurvivalCore.h"
#include "SurvivalTags.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "Settings/MythicValuesSettings.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "GAS/MythicTags_GAS.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Knowledge/MythicCodexComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"

namespace {
using FSurvivalSet = UMythicAttributeSet_Survival;

TConstArrayView<FGameplayTag> ExposureTags() {
    static const FGameplayTag Tags[] = {TAG_Status_Warm, TAG_Status_Sheltered, GAS_STATE_DEAD};
    return Tags;
}

TConstArrayView<FGameplayAttribute> SurvivalGauges() {
    static const FGameplayAttribute Gauges[] = {
        FSurvivalSet::GetNourishmentAttribute(), FSurvivalSet::GetHydrationAttribute(),
        FSurvivalSet::GetWarmthAttribute(), FSurvivalSet::GetWetnessAttribute(),
        FSurvivalSet::GetMaxNourishmentAttribute(), FSurvivalSet::GetMaxHydrationAttribute(),
        FSurvivalSet::GetMaxWarmthAttribute(), FSurvivalSet::GetMaxWetnessAttribute()
    };
    return Gauges;
}

void SetSurvivalGauge(FGameplayEffectSpec &Spec, const FGameplayAttribute &Attribute, float Value) {
    Spec.SetSetByCallerMagnitude(Attribute.GetUProperty()->GetFName(), Value);
}
}

UMythicSurvivalComponent::UMythicSurvivalComponent() {
    PrimaryComponentTick.bCanEverTick = false;
}

void UMythicSurvivalComponent::ClassifyWeather(const FGameplayTag &WeatherTag, bool &bOutCold, bool &bOutWet) {
    bOutCold = FMythicWeatherState::MatchesWeather(WeatherTag, Environment_Weather_Snow);
    bOutWet = bOutCold || FMythicWeatherState::MatchesWeather(WeatherTag, Environment_Weather_Rain);
}

void UMythicSurvivalComponent::StartRates(UMythicAbilitySystemComponent &ASC, const UMythicAttributeSet_Survival &Set) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || ASC.GetOwnerActor() != GetOwner() || HandlesOwnerASC.IsValid()) return;
    HandlesOwnerASC = &ASC;
    SurvivalSet = &Set;
    const auto &Settings = UMythicValuesSettings::Get();
    for (const auto &Gauge : SurvivalGauges()) {
        ASC.GetGameplayAttributeValueChangeDelegate(Gauge).AddUObject(this, &ThisClass::OnGaugeChanged);
    }
    for (const auto &Tag : ExposureTags()) {
        ASC.RegisterGameplayTagEvent(Tag).AddUObject(this, &ThisClass::OnExposureTag);
    }
    if (auto *Game = GetWorld()->GetGameInstance()) {
        if (auto *Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>()) {
            Living->OnWeatherChanged.AddUObject(this, &ThisClass::RefreshExposure);
        }
    }
    FGameplayEffectSpec Initial(GetDefault<UMythicGE_RestoreCondition>(), ASC.MakeEffectContext(), 1.f);
    SetSurvivalGauge(Initial, Set.GetNourishmentDecayRateAttribute(), Settings.NourishmentDecayPerSecond);
    SetSurvivalGauge(Initial, Set.GetHydrationDecayRateAttribute(), Settings.HydrationDecayPerSecond);
    AppendExposure(Initial);
    ASC.ApplyGameplayEffectSpecToSelf(Initial);
    ScheduleExposure();
}

void UMythicSurvivalComponent::StopRates() {
    auto *ASC = HandlesOwnerASC.Get();
    const auto *Set = SurvivalSet.Get();
    if (!ASC) return;
    ExposureAt = 0.;
    if (auto *Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr) {
        if (auto *Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>()) Living->OnWeatherChanged.RemoveAll(this);
    }
    for (const auto &Gauge : SurvivalGauges()) ASC->GetGameplayAttributeValueChangeDelegate(Gauge).RemoveAll(this);
    for (const auto &Tag : ExposureTags()) ASC->RegisterGameplayTagEvent(Tag).RemoveAll(this);
    // A PlayerState outlives its pawn. A stopped segment must not roll back to the last meal on respawn.
    if (Set && GetWorld() && !GetWorld()->bIsTearingDown) {
        FGameplayEffectSpec Last(GetDefault<UMythicGE_VitalBoundary>(), ASC->MakeEffectContext(), 1.f);
        SetSurvivalGauge(Last, Set->GetNourishmentAttribute(), Set->GetNourishment());
        SetSurvivalGauge(Last, Set->GetHydrationAttribute(), Set->GetHydration());
        SetSurvivalGauge(Last, Set->GetWarmthAttribute(), Set->GetWarmth());
        SetSurvivalGauge(Last, Set->GetWetnessAttribute(), Set->GetWetness());
        SetSurvivalGauge(Last, Set->GetWarmthPerSecondAttribute(), 0.f);
        SetSurvivalGauge(Last, Set->GetWetnessPerSecondAttribute(), 0.f);
        ASC->ApplyGameplayEffectSpecToSelf(Last);
    }
    ASC->ClearSurvivalStates();
    HandlesOwnerASC.Reset();
    SurvivalSet.Reset();
    bApplyingExposure = false;
}

void UMythicSurvivalComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    StopRates();
    Super::EndPlay(EndPlayReason);
}

void UMythicSurvivalComponent::OnExposureTag(FGameplayTag, int32) {
    RefreshExposure();
}

void UMythicSurvivalComponent::OnGaugeChanged(const FOnAttributeChangeData &Change) {
    if (bApplyingExposure) return;
    if (Change.Attribute == FSurvivalSet::GetWarmthAttribute() || Change.Attribute == FSurvivalSet::GetWetnessAttribute()
        || Change.Attribute == FSurvivalSet::GetMaxWarmthAttribute() || Change.Attribute == FSurvivalSet::GetMaxWetnessAttribute()) {
        RefreshExposure();
    } else {
        if (auto *ASC = HandlesOwnerASC.Get()) ASC->RefreshSurvivalStates();
    }
}

void UMythicSurvivalComponent::RefreshExposure() {
    auto *ASC = HandlesOwnerASC.Get();
    if (!ASC || !SurvivalSet.IsValid() || bApplyingExposure || ASC->HasMatchingGameplayTag(GAS_STATE_DEAD)) return;
    FGameplayEffectSpec Spec(GetDefault<UMythicGE_VitalBoundary>(), ASC->MakeEffectContext(), 1.f);
    AppendExposure(Spec);
    ASC->ApplyGameplayEffectSpecToSelf(Spec);
    ScheduleExposure();
}

void UMythicSurvivalComponent::AppendExposure(FGameplayEffectSpec &Spec) {
    auto *ASC = HandlesOwnerASC.Get();
    const auto *Set = SurvivalSet.Get();
    if (!ASC || !Set) return;
    bApplyingExposure = true;
    bool bCold = false, bWet = false;
    if (auto *Game = GetWorld()->GetGameInstance()) {
        if (const auto *Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>()) ClassifyWeather(Living->Weather.Tag, bCold, bWet);
    }
    const float Warmth = Set->GetWarmth(), Wetness = Set->GetWetness();
    const FWarmthWetnessRates Rates(UMythicValuesSettings::Get(), Set->GetMaxWarmth(), Set->GetMaxWetness());
    const auto Flow = FMythicSurvivalCore::Exposure(ASC->HasMatchingGameplayTag(TAG_Status_Warm),
        ASC->HasMatchingGameplayTag(TAG_Status_Sheltered), bCold, bWet, Warmth, Wetness, Rates);
    SetSurvivalGauge(Spec, Set->GetWarmthAttribute(), Warmth);
    SetSurvivalGauge(Spec, Set->GetWetnessAttribute(), Wetness);
    SetSurvivalGauge(Spec, Set->GetWarmthPerSecondAttribute(), Flow.Warmth);
    SetSurvivalGauge(Spec, Set->GetWetnessPerSecondAttribute(), Flow.Wetness);
    SetSurvivalGauge(Spec, Set->GetWarmthGoalAttribute(), Flow.Goal);
}

void UMythicSurvivalComponent::ScheduleExposure() {
    bApplyingExposure = false;
    ExposureAt = 0.;
    auto *ASC = HandlesOwnerASC.Get();
    if (ASC) ASC->RefreshSurvivalStates();
    const auto *Set = SurvivalSet.Get();
    if (!ASC || !Set) return;
    const float Heat = Set->GetWarmthPerSecond(), Moisture = Set->GetWetnessPerSecond();
    if (Heat == 0.f && Moisture == 0.f) return;
    const auto &Settings = UMythicValuesSettings::Get();
    const float Warmth = Set->GetWarmth(), Wetness = Set->GetWetness(), MaxWarmth = Set->GetMaxWarmth(), MaxWetness = Set->GetMaxWetness();
    double Delay = 0.;
    const auto Consider = [&](double Seconds) {
        if (Seconds > 0. && FMath::IsFinite(Seconds) && (!Delay || Seconds < Delay)) Delay = Seconds;
    };
    if (Heat != 0.f) Consider((static_cast<double>(Set->GetWarmthGoal()) - Warmth) / Heat);
    if (Moisture != 0.f) Consider(((Moisture > 0.f ? static_cast<double>(MaxWetness) : 0.) - Wetness) / Moisture);
    // The wet chill term is sampled at the authored interval only while snow is still changing it.
    if (Moisture > 0.f && Heat < 0.f && Set->GetWarmthGoal() == 0.f && Settings.WetChillWarmthPerSecond > 0.f) {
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
        ASC->ArmVitalDeadline();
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
