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
    auto *Bound = VitalOwner.Get();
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
    if (auto *Set = const_cast<UMythicAttributeSet_Life *>(GetSet<UMythicAttributeSet_Life>())) {
        Set->VitalOwner.Reset();
        const auto Final = Bound->GetHealthSample();
        if (Final.PerSecond != 0.f) Bound->PublishHealth({0., Bound->GetHealth(), 0.f, Final.Maximum});
    }
    if (auto *Set = const_cast<UMythicAttributeSet_Defense *>(GetSet<UMythicAttributeSet_Defense>())) {
        Set->VitalOwner.Reset();
        const auto Final = Bound->GetShieldSample();
        if (Final.PerSecond != 0.f) Bound->PublishShield({0., Set->GetShield(), 0.f, Final.Maximum});
    }
    if (auto *Set = const_cast<UMythicAttributeSet_Utility *>(GetSet<UMythicAttributeSet_Utility>())) {
        Set->VitalOwner.Reset();
        const auto Final = Bound->GetStaminaSample();
        if (Final.PerSecond != 0.f) Bound->PublishStamina({0., Bound->GetCurrentStamina(), 0.f, Final.Maximum});
    }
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
        if (const auto *Set = GetSet<UMythicAttributeSet_Life>()) {
            const auto *Defense = GetSet<UMythicAttributeSet_Defense>();
            auto Sample = Set->GetHealthSample();
            Sample.Maximum = Set->GetMaxHealth();
            return {Sample, Defense ? Defense->GetHealthRegenRate() : 0.f};
        }
        break;
    case EMythicVital::Shield:
        if (const auto *Set = GetSet<UMythicAttributeSet_Defense>()) {
            auto Sample = Set->GetShieldSample();
            Sample.Maximum = Set->GetMaxShield();
            return {Sample, Set->GetShieldRegenRate()};
        }
        break;
    case EMythicVital::Stamina:
        if (const auto *Set = GetSet<UMythicAttributeSet_Utility>()) {
            const auto *Owner = VitalOwner.Get();
            if (!Owner) return {};
            auto Sample = Owner->GetStaminaSample();
            Sample.Maximum = Set->GetMaxStamina();
            return {Sample, Set->GetStaminaRegenRate()};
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
    const auto *Owner = VitalOwner.Get();
    if (Owner) {
        return Owner->GetHealthSample().PerSecond != 0.f || Owner->GetShieldSample().PerSecond != 0.f
            || Owner->GetStaminaSample().PerSecond != 0.f;
    }
    const auto *Defense = GetSet<UMythicAttributeSet_Defense>();
    return Defense && Defense->GetShieldSample().PerSecond != 0.f;
}

void UMythicAbilitySystemComponent::RefreshVital(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum,
                                                  TOptional<float> Replacement, const FGameplayEffectContextHandle &Context) {
    auto *Owner = VitalOwner.Get();
    if (!Owner || !IsOwnerActorAuthoritative()) return;
    auto Gauge = ReadVital(Vital);
    if (!Gauge.bSet) return;
    auto &Balance = Gauge.Balance;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    if (Replacement) {
        Balance.Value = FMath::Clamp(Replacement.GetValue(), 0.f, Balance.Maximum);
    } else if (!bSample) {
        // A capacity increase cannot grant recovery for time spent at the old limit.
        auto Previous = Balance;
        Previous.Maximum = PreviousMaximum.Get(Balance.Maximum);
        const float Projected = FMath::Min(Previous.Read(Now), Balance.Maximum);
        if (Gauge.Attribute && Projected != Balance.Value) {
            FGameplayEffectSpec Spec(GetDefault<UMythicGE_VitalBoundary>(), MakeEffectContext(), 1.f);
            Spec.SetSetByCallerMagnitude(Gauge.Attribute->GetUProperty()->GetFName(), Projected);
            ApplyGameplayEffectSpecToSelf(Spec);
            return;
        }
        Balance.Value = Projected;
    }

    const bool bMetabolism = Vital == EMythicVital::Nourishment || Vital == EMythicVital::Hydration;
    float Rate = bMetabolism ? FMath::Min(0.f, Gauge.Rate) : FMath::Max(0.f, Gauge.Rate);
    float Target = bMetabolism ? 0.f : Balance.Maximum;
    if (bMetabolism && UMythicValuesSettings::Get().bSurvivalNeedsEnabled) {
        Target = FSurvivalThresholds().NextDrainBoundary(Vital == EMythicVital::Nourishment, Balance.Value, Balance.Maximum);
    } else if (Vital == EMythicVital::Health) {
        if (Balance.Value <= 0.f) Rate = 0.f;
        if (Rate > 0.f && Balance.Value < Target) {
            Target = FMythicHealthBandRules::NextRecoveryBoundary(GetDefault<UMythicCombatSettings>()->HealthBands.Bands,
                                                                  Balance.Value, Balance.Maximum);
        }
    } else if (Vital == EMythicVital::Stamina && Balance.Maximum > 0.f) {
        const auto &Settings = UMythicValuesSettings::Get();
        if (Settings.bStaminaGatedSprint) {
            const bool bExhausted = HasMatchingGameplayTag(GAS_STATE_EXHAUSTED);
            const bool bCanSprint = bMovingForSprint && Rate > 0.f && Settings.SprintStaminaDrainPerSecond > 0.f;
            const bool bRest = bExhausted
                ? !Owner->ShouldRecoverFromExhaustion(Balance.Value, Balance.Maximum, Settings.SprintRecoverStaminaFraction)
                : bCanSprint && Balance.Value <= 0.f;
            if (bExhausted != bRest) {
                Owner->SetSprintExhausted(bRest);
                if (VitalOwner.Get() != Owner) return;
            }
            if (!bRest && bCanSprint && Balance.Value > 0.f) {
                Rate = -Settings.SprintStaminaDrainPerSecond;
                Target = 0.f;
            } else if (bRest) {
                const float Recovery = Balance.Maximum * FMath::Clamp(Settings.SprintRecoverStaminaFraction, 0.f, 1.f);
                if (Recovery > Balance.Value) Target = Recovery;
            }
        }
    }
    if ((Target - Balance.Value) * Rate <= 0.f || !FMath::IsFinite(Rate)) Rate = 0.f;
    auto &Crossing = VitalCrossing[static_cast<int32>(Vital)];
    Balance.PerSecond = Rate;
    Balance.WrittenAt = Rate != 0.f ? Now : 0.;
    if (Rate != 0.f) {
        Crossing = {Now + (static_cast<double>(Target) - Balance.Value) / Rate, Target};
    } else {
        Crossing = {};
    }
    if (Gauge.Output) {
        Gauge.Output->PerSecond = Rate;
        Gauge.Output->WrittenAt = Balance.WrittenAt;
    }
    if (!bCommittingVitals) ArmVitalDeadline();
    if (Vital == EMythicVital::Health) Owner->PublishHealth(Balance, Context);
    else if (Vital == EMythicVital::Stamina) Owner->PublishStamina(Balance);
    else if (Vital == EMythicVital::Shield) Owner->PublishShield(Balance, Context);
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

void UMythicAbilitySystemComponent::SettleDueCondition() {
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    if (!Clock || !IsOwnerActorAuthoritative() || IsConditionTransitionActive()) return;
    // A save or departure can occur before Clock dispatches a boundary created by another callback.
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
    TOptional<float> Health, Shield, Stamina;
    double FirstNeed = Now;
    for (int32 Index = 0; Index < static_cast<int32>(EMythicVital::Count); ++Index) {
        auto &Crossing = VitalCrossing[Index];
        if (Crossing.At <= 0. || Crossing.At > Now) continue;
        const auto Gauge = ReadVital(static_cast<EMythicVital>(Index));
        if (Index == static_cast<int32>(EMythicVital::Nourishment) || Index == static_cast<int32>(EMythicVital::Hydration)) {
            FirstNeed = FMath::Min(FirstNeed, Crossing.At);
        }
        if (Gauge.bSet) {
            const float Value = Gauge.Balance.Read(Now);
            const float Settled = Gauge.Balance.PerSecond > 0.f ? FMath::Max(Crossing.Target, Value) : FMath::Min(Crossing.Target, Value);
            if (Gauge.Attribute) {
                if (!Spec) Spec.Emplace(GetDefault<UMythicGE_VitalBoundary>(), MakeEffectContext(), 1.f);
                Spec->SetSetByCallerMagnitude(Gauge.Attribute->GetUProperty()->GetFName(), Settled);
            } else if (Index == static_cast<int32>(EMythicVital::Health)) {
                Health = Settled;
            } else if (Index == static_cast<int32>(EMythicVital::Shield)) {
                Shield = Settled;
            } else {
                Stamina = Settled;
            }
        }
        Crossing = {};
    }
    auto *Needs = PlayerSurvival.Get();
    const bool bExposureDue = Needs && Needs->ExposureAt > 0. && Needs->ExposureAt <= Now;
    if (bExposureDue) {
        if (!Spec) Spec.Emplace(GetDefault<UMythicGE_VitalBoundary>(), MakeEffectContext(), 1.f);
        Needs->AppendExposure(Spec.GetValue());
    }
    if (Spec || Health || Shield || Stamina) {
        TGuardValue<bool> Committing(bCommittingVitals, true);
        if (Spec && bSurvivalBound && FirstNeed < Now) AdjustRecovery(Health, Stamina, FirstNeed, Now);
        if (Health) RefreshVital(EMythicVital::Health, true, {}, Health);
        if (Shield) RefreshVital(EMythicVital::Shield, true, {}, Shield);
        if (Stamina) RefreshVital(EMythicVital::Stamina, true, {}, Stamina);
        if (Spec && VitalOwner.IsValid()) {
            ApplyGameplayEffectSpecToSelf(Spec.GetValue());
            if (bExposureDue && PlayerSurvival.Get() == Needs) Needs->ScheduleExposure();
            else if (bSurvivalBound) RefreshSurvivalStates();
        }
    }
    ArmVitalDeadline();
}
