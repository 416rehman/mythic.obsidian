#include "GAS/MythicAbilitySystemComponent.h"

#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Survival/MythicSurvivalComponent.h"
#include "World/Survival/SurvivalCore.h"

void UMythicAbilitySystemComponent::StartVitalRates(UMythicLifeComponent &Owner) {
    if (!IsOwnerActorAuthoritative() || VitalOwner.Get() == &Owner) return;
    if (const auto *Previous = VitalOwner.Get()) StopVitalRates(*Previous);
    VitalOwner = &Owner;
    const auto Bind = [this](const UMythicAttributeSet *Set, EMythicVital Vital) {
        if (!Set) return;
        const_cast<UMythicAttributeSet *>(Set)->VitalOwner = this;
        RefreshVital(Vital, true);
    };
    if (HasMatchingGameplayTag(GAS_STATE_SPRINTING) && Owner.GetOwner()) {
        const float Threshold = GetDefault<UMythicCombatSettings>()->MovingSpeedThresholdCmPerSec;
        bMovingForSprint = Owner.GetOwner()->GetVelocity().SizeSquared2D() > FMath::Square(Threshold);
    }
    Bind(GetSet<UMythicAttributeSet_Life>(), EMythicVital::Health);
    Bind(GetSet<UMythicAttributeSet_Defense>(), EMythicVital::Shield);
    Bind(GetSet<UMythicAttributeSet_Utility>(), EMythicVital::Stamina);
    if (const auto *Set = GetSet<UMythicAttributeSet_Survival>()) {
        Bind(Set, EMythicVital::Nourishment);
        RefreshVital(EMythicVital::Hydration, true);
        const auto *Player = Cast<AMythicPlayerState>(GetOwnerActor());
        if (Player && Player->GetSurvivalComponent() && UMythicValuesSettings::Get().bSurvivalNeedsEnabled) {
            bSurvivalBound = true;
            PlayerSurvival = Player->GetSurvivalComponent();
            PlayerSurvival->StartRates(*this, *Set);
        }
    }
}

void UMythicAbilitySystemComponent::StopVitalRates(const UMythicLifeComponent &Owner) {
    if (VitalOwner.Get() != &Owner) return;
    VitalOwner.Reset();
    if (auto *Needs = PlayerSurvival.Get()) {
        PlayerSurvival.Reset();
        Needs->StopRates();
    } else {
        ClearSurvivalStates();
    }
    bMovingForSprint = false;
    if (VitalDeadlineHandle) {
        if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) Clock->Cancel(VitalDeadlineHandle);
        VitalDeadlineHandle = 0;
    }
    for (auto &Crossing : VitalCrossing) Crossing = {};
    const auto Unbind = []<typename T>(const T *Set) {
        if (!Set) return;
        auto *Mutable = const_cast<T *>(Set);
        Mutable->VitalOwner.Reset();
        Mutable->VitalRate = {};
    };
    Unbind(GetSet<UMythicAttributeSet_Life>());
    Unbind(GetSet<UMythicAttributeSet_Defense>());
    Unbind(GetSet<UMythicAttributeSet_Utility>());
    if (auto *Set = const_cast<UMythicAttributeSet_Survival *>(GetSet<UMythicAttributeSet_Survival>())) {
        Set->VitalOwner.Reset();
        Set->FoodRate = {};
        Set->WaterRate = {};
        Set->HeatRate = {};
        Set->MoistureRate = {};
    }
}

void UMythicAbilitySystemComponent::SetSprintMovement(bool bMoving) {
    if (bMoving == bMovingForSprint || !VitalOwner.IsValid() || !UMythicValuesSettings::Get().bStaminaGatedSprint) return;
    bMovingForSprint = bMoving;
    RefreshVital(EMythicVital::Stamina, false);
}

UMythicAbilitySystemComponent::FVitalGauge UMythicAbilitySystemComponent::ReadVital(EMythicVital Vital) const {
    switch (Vital) {
    case EMythicVital::Health:
        if (auto *Set = const_cast<UMythicAttributeSet_Life *>(GetSet<UMythicAttributeSet_Life>())) {
            const auto *Defense = GetSet<UMythicAttributeSet_Defense>();
            return {&Set->VitalRate, &Set->GetHealthAttribute(), Set->Health.GetCurrentValue(), Set->GetMaxHealth(),
                    Defense ? Defense->GetHealthRegenRate() : 0.f};
        }
        break;
    case EMythicVital::Shield:
        if (auto *Set = const_cast<UMythicAttributeSet_Defense *>(GetSet<UMythicAttributeSet_Defense>())) {
            return {&Set->VitalRate, &Set->GetShieldAttribute(), Set->Shield.GetCurrentValue(), Set->GetMaxShield(), Set->GetShieldRegenRate()};
        }
        break;
    case EMythicVital::Stamina:
        if (auto *Set = const_cast<UMythicAttributeSet_Utility *>(GetSet<UMythicAttributeSet_Utility>())) {
            return {&Set->VitalRate, &Set->GetCurrentStaminaAttribute(), Set->CurrentStamina.GetCurrentValue(),
                    Set->GetMaxStamina(), Set->GetStaminaRegenRate()};
        }
        break;
    case EMythicVital::Nourishment:
    case EMythicVital::Hydration:
        if (auto *Set = const_cast<UMythicAttributeSet_Survival *>(GetSet<UMythicAttributeSet_Survival>())) {
            if (Vital == EMythicVital::Nourishment) {
                return {&Set->FoodRate, &Set->GetNourishmentAttribute(), Set->Nourishment.GetCurrentValue(),
                        Set->GetMaxNourishment(), -Set->GetNourishmentDecayRate()};
            }
            return {&Set->WaterRate, &Set->GetHydrationAttribute(), Set->Hydration.GetCurrentValue(),
                    Set->GetMaxHydration(), -Set->GetHydrationDecayRate()};
        }
        break;
    default: break;
    }
    return {};
}

bool UMythicAbilitySystemComponent::HasActiveVitalRates() const {
    const auto Active = [](const auto *Set) { return Set && Set->GetVitalRate().PerSecond != 0.f; };
    return Active(GetSet<UMythicAttributeSet_Life>()) || Active(GetSet<UMythicAttributeSet_Defense>())
        || Active(GetSet<UMythicAttributeSet_Utility>());
}

void UMythicAbilitySystemComponent::RefreshVital(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum) {
    auto *Owner = VitalOwner.Get();
    if (!Owner) return;
    const auto Gauge = ReadVital(Vital);
    if (!Gauge.Stamp) return;
    auto &Stamp = *Gauge.Stamp;
    if (!bSample && Stamp.PerSecond != 0.f) {
        // The old segment ends at the change, even if the new maximum is higher.
        const float Projected = FMath::Min(Stamp.Read(*this, Gauge.Sample, PreviousMaximum.Get(Gauge.Maximum)), Gauge.Maximum);
        if (Projected != Gauge.Sample) {
            FGameplayEffectSpec Spec(GetDefault<UMythicGE_VitalBoundary>(), MakeEffectContext(), 1.f);
            Spec.SetSetByCallerMagnitude(Gauge.Attribute->GetUProperty()->GetFName(), Projected);
            ApplyGameplayEffectSpecToSelf(Spec);
            return;
        }
    }

    const bool bMetabolism = Vital == EMythicVital::Nourishment || Vital == EMythicVital::Hydration;
    float Rate = bMetabolism ? FMath::Min(0.f, Gauge.Rate) : FMath::Max(0.f, Gauge.Rate);
    float Target = bMetabolism ? 0.f : Gauge.Maximum;
    if (bMetabolism && UMythicValuesSettings::Get().bSurvivalNeedsEnabled) {
        Target = FSurvivalThresholds().NextDrainBoundary(Vital == EMythicVital::Nourishment, Gauge.Sample, Gauge.Maximum);
    } else if (Vital == EMythicVital::Health) {
        if (Gauge.Sample <= 0.f) Rate = 0.f;
        if (Rate > 0.f && Gauge.Sample < Target) {
            Target = FMythicHealthBandRules::NextRecoveryBoundary(GetDefault<UMythicCombatSettings>()->HealthBands.Bands,
                                                                  Gauge.Sample, Gauge.Maximum);
        }
    } else if (Vital == EMythicVital::Stamina && Gauge.Maximum > 0.f) {
        const auto &Settings = UMythicValuesSettings::Get();
        if (Settings.bStaminaGatedSprint) {
            const bool bExhausted = HasMatchingGameplayTag(GAS_STATE_EXHAUSTED);
            const bool bCanSprint = bMovingForSprint && Rate > 0.f && Settings.SprintStaminaDrainPerSecond > 0.f;
            const bool bRest = bExhausted
                ? !Owner->ShouldRecoverFromExhaustion(Gauge.Sample, Gauge.Maximum, Settings.SprintRecoverStaminaFraction)
                : bCanSprint && Gauge.Sample <= 0.f;
            if (bExhausted != bRest) {
                Owner->SetSprintExhausted(bRest);
                if (VitalOwner.Get() != Owner) return;
            }
            if (!bRest && bCanSprint && Gauge.Sample > 0.f) {
                Rate = -Settings.SprintStaminaDrainPerSecond;
                Target = 0.f;
            } else if (bRest) {
                const float Recovery = Gauge.Maximum * FMath::Clamp(Settings.SprintRecoverStaminaFraction, 0.f, 1.f);
                if (Recovery > Gauge.Sample) Target = Recovery;
            }
        }
    }
    if ((Target - Gauge.Sample) * Rate <= 0.f || !FMath::IsFinite(Rate)) Rate = 0.f;
    const bool bChanged = Stamp.PerSecond != Rate;
    auto &Crossing = VitalCrossing[static_cast<int32>(Vital)];
    if (Rate != 0.f) {
        Stamp.WrittenAt = UMythicClockSubsystem::Now(*GetWorld());
        Stamp.PerSecond = Rate;
        const double Delay = (static_cast<double>(Target) - Gauge.Sample) / Rate;
        Crossing = {Stamp.WrittenAt + Delay, Target};
    } else {
        Stamp = {};
        Crossing = {};
    }
    if (!bCommittingVitals) ArmVitalDeadline();
    if (bChanged && !bMetabolism) OnVitalRateChanged.Broadcast();
}

void UMythicAbilitySystemComponent::ArmVitalDeadline() {
    double Due = PlayerSurvival.IsValid() ? PlayerSurvival->ExposureAt : 0.;
    for (const auto &Crossing : VitalCrossing) {
        if (Crossing.At > 0. && (Due == 0. || Crossing.At < Due)) Due = Crossing.At;
    }
    // Moving a deadline later reuses the pending wake, so repeated hits never search the Clock heap.
    if (!Due || (VitalDeadlineHandle && VitalDeadline <= Due)) return;
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) {
        if (VitalDeadlineHandle) Clock->Cancel(VitalDeadlineHandle);
        VitalDeadline = Due;
        VitalDeadlineHandle = Clock->ScheduleAt(Due, FSimpleDelegate::CreateUObject(this, &ThisClass::CommitVitalCrossings));
    }
}

void UMythicAbilitySystemComponent::SettleDepartingCondition() {
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    if (!Clock || !IsOwnerActorAuthoritative() || IsConditionTransitionActive()) return;
    // Logout is the last opportunity to drain a due boundary before its target leaves the authority.
    if (VitalDeadlineHandle && VitalDeadline <= Clock->GetWorldTime()) {
        Clock->Cancel(VitalDeadlineHandle);
        CommitVitalCrossings();
    }
    if (IsValid(this)) ExecuteDueStatusPulses();
}

void UMythicAbilitySystemComponent::CommitVitalCrossings() {
    VitalDeadlineHandle = 0;
    if (!VitalOwner.IsValid() || !IsOwnerActorAuthoritative() || !GetWorld()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicASC_CommitVitalCrossings);
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    TOptional<FGameplayEffectSpec> Spec;
    double FirstNeed = Now;
    for (int32 Index = 0; Index < static_cast<int32>(EMythicVital::Count); ++Index) {
        auto &Crossing = VitalCrossing[Index];
        if (Crossing.At <= 0. || Crossing.At > Now) continue;
        const auto Gauge = ReadVital(static_cast<EMythicVital>(Index));
        if (Index == static_cast<int32>(EMythicVital::Nourishment) || Index == static_cast<int32>(EMythicVital::Hydration)) {
            FirstNeed = FMath::Min(FirstNeed, Crossing.At);
        }
        if (Gauge.Stamp) {
            // A late Clock dispatch includes all elapsed recovery without stepping through intermediate frames.
            const float Value = Gauge.Stamp->Read(*this, Gauge.Sample, Gauge.Maximum);
            if (!Spec) Spec.Emplace(GetDefault<UMythicGE_VitalBoundary>(), MakeEffectContext(), 1.f);
            Spec->SetSetByCallerMagnitude(Gauge.Attribute->GetUProperty()->GetFName(),
                Gauge.Stamp->PerSecond > 0.f ? FMath::Max(Crossing.Target, Value) : FMath::Min(Crossing.Target, Value));
        }
        Crossing = {};
    }
    auto *Needs = PlayerSurvival.Get();
    const bool bExposureDue = Needs && Needs->ExposureAt > 0. && Needs->ExposureAt <= Now;
    if (bExposureDue) {
        if (!Spec) Spec.Emplace(GetDefault<UMythicGE_VitalBoundary>(), MakeEffectContext(), 1.f);
        Needs->AppendExposure(Spec.GetValue());
    }
    if (Spec) {
        TGuardValue<bool> Committing(bCommittingVitals, true);
        if (bSurvivalBound && FirstNeed < Now) AdjustRecovery(Spec.GetValue(), FirstNeed, Now);
        ApplyGameplayEffectSpecToSelf(Spec.GetValue());
        if (bExposureDue && PlayerSurvival.Get() == Needs) Needs->ScheduleExposure();
        else if (bSurvivalBound) RefreshSurvivalStates();
    }
    ArmVitalDeadline();
}
