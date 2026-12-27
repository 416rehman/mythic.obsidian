#include "GAS/MythicCombatComponent.h"

#include "Engine/World.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicTagComponent.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Survival/MythicSurvivalComponent.h"
#include "World/Survival/SurvivalCore.h"
#include "Stats/MythicTags_Stats.h"

void UMythicCombatComponent::StartVitalRates(UMythicLifeComponent &Owner) {
    if (!IsOwnerActorAuthoritative() || VitalOwner.Get() == &Owner) return;
    if (const auto *Previous = VitalOwner.Get()) StopVitalRates(*Previous);
    VitalOwner = &Owner;
    SetPlayerStats(Owner.FindPlayerValues());
    if (UMythicTagComponent::Has(this, GAS_STATE_SPRINTING) && Owner.GetOwner()) {
        const float Threshold = GetDefault<UMythicCombatSettings>()->MovingSpeedThresholdCmPerSec;
        bMovingForSprint = Owner.GetOwner()->GetVelocity().SizeSquared2D() > FMath::Square(Threshold);
    }
    RefreshVital(EMythicVital::Health, true);
    RefreshVital(EMythicVital::Shield, true);
    RefreshVital(EMythicVital::Stamina, true);

    const auto *Player = Cast<AMythicPlayerState>(GetOwner());
    const auto &Values = UMythicValuesSettings::Get();
    if (Player && Player->GetSurvivalComponent() && Values.bSurvivalNeedsEnabled) {
        bSurvivalBound = true;
        PlayerSurvival = Player->GetSurvivalComponent();
        PlayerSurvival->StartRates(*this);
    }
    const FMythicNeedLevels Initial{GetStat(STAT_MAX_NOURISHMENT), GetStat(STAT_MAX_HYDRATION),
        Values.NeutralWarmthFraction * GetStat(STAT_MAX_WARMTH), 0.f};
    const auto Levels = PausedLevels.Get(Initial);
    PausedLevels.Reset();
    UpdateNeeds(Levels, true, true);
}

void UMythicCombatComponent::StopVitalRates(const UMythicLifeComponent &Owner) {
    if (VitalOwner.Get() != &Owner) return;
    ClearOwnedShields();
    auto *Bound = VitalOwner.Get();
    VitalOwner.Reset();
    SetPlayerStats(nullptr);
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
    const auto Health = Bound->GetHealthSample();
    if (Health.PerSecond != 0.f) Bound->PublishHealth({0., Bound->GetHealth(), 0.f, Health.Maximum});
    const auto Shield = Bound->GetShieldSample();
    if (Shield.PerSecond != 0.f) Bound->PublishShield({0., GetShield(), 0.f, Shield.Maximum});
    const auto Stamina = Bound->GetStaminaSample();
    if (Stamina.PerSecond != 0.f) Bound->PublishStamina({0., Bound->GetCurrentStamina(), 0.f, Stamina.Maximum});
    // PlayerState survives possession changes. Freeze here so the next pawn keeps the last meal.
    if (GetWorld() && !GetWorld()->bIsTearingDown) {
        PausedLevels = Bound->GetSurvivalValues().Read(UMythicClockSubsystem::Now(*GetWorld()));
    }
}

void UMythicCombatComponent::SetSprintMovement(bool bMoving) {
    if (bMoving == bMovingForSprint || !VitalOwner.IsValid() || !UMythicValuesSettings::Get().bStaminaGatedSprint) return;
    bMovingForSprint = bMoving;
    RefreshVital(EMythicVital::Stamina, false);
}

UMythicCombatComponent::FVitalGauge UMythicCombatComponent::ReadVital(EMythicVital Vital) const {
    const auto Gauge = [this](FMassAbilityResourceSample Sample, const FMythicStat &Maximum, const FMythicStat &Rate) {
        Sample.Maximum = GetStat(Maximum);
        return FVitalGauge(Sample, GetStat(Rate));
    };
    switch (Vital) {
    case EMythicVital::Health: return Gauge(GetHealthSample(), STAT_MAX_HEALTH, STAT_HEALTH_REGEN_RATE);
    case EMythicVital::Shield: return Gauge(GetShieldSample(), STAT_MAX_SHIELD, STAT_SHIELD_REGEN_RATE);
    case EMythicVital::Stamina:
        if (const auto *Owner = VitalOwner.Get()) return Gauge(Owner->GetStaminaSample(), STAT_MAX_STAMINA, STAT_STAMINA_REGEN_RATE);
        break;
    case EMythicVital::Nourishment:
    case EMythicVital::Hydration:
        if (const auto *Owner = VitalOwner.Get()) {
            const auto &Sample = Owner->GetSurvivalValues();
            const auto &Balance = Vital == EMythicVital::Nourishment ? Sample.Nourishment : Sample.Hydration;
            return {Balance, Balance.PerSecond};
        }
        break;
    default: break;
    }
    return {};
}

bool UMythicCombatComponent::HasActiveVitalRates() const {
    const auto *Owner = VitalOwner.Get();
    if (Owner) {
        return Owner->GetHealthSample().PerSecond != 0.f || Owner->GetShieldSample().PerSecond != 0.f
            || Owner->GetStaminaSample().PerSecond != 0.f;
    }
    return GetShieldSample().PerSecond != 0.f;
}

void UMythicCombatComponent::RefreshVital(EMythicVital Vital, bool bSample, TOptional<float> PreviousMaximum,
                                                  TOptional<float> Replacement, const FMythicEffectContextHandle &Context) {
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
        Balance.Value = FMath::Min(Previous.Read(Now), Balance.Maximum);
    }

    float Rate = FMath::Max(0.f, Gauge.Rate);
    float Target = Balance.Maximum;
    if (Vital == EMythicVital::Health) {
        if (Balance.Value <= 0.f) Rate = 0.f;
        if (Rate > 0.f && Balance.Value < Target) {
            Target = FMythicHealthBandRules::NextRecoveryBoundary(GetDefault<UMythicCombatSettings>()->HealthBands.Bands,
                                                                  Balance.Value, Balance.Maximum);
        }
    } else if (Vital == EMythicVital::Stamina && Balance.Maximum > 0.f) {
        const auto &Settings = UMythicValuesSettings::Get();
        if (Settings.bStaminaGatedSprint) {
            const bool bExhausted = UMythicTagComponent::Has(this, GAS_STATE_EXHAUSTED);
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
    ScheduleVital(Vital, Balance, Now, Rate, Target);
    if (!bCommittingVitals) ArmVitalDeadline();
    if (Vital == EMythicVital::Health) Owner->PublishHealth(Balance, Context);
    else if (Vital == EMythicVital::Stamina) Owner->PublishStamina(Balance);
    else if (Vital == EMythicVital::Shield) Owner->PublishShield(Balance, Context);
}

void UMythicCombatComponent::ScheduleVital(EMythicVital Vital, FMassAbilityResourceSample &Balance, double Now,
                                                   float Rate, float Target) {
    if ((Target - Balance.Value) * Rate <= 0.f || !FMath::IsFinite(Rate)) Rate = 0.f;
    auto &Crossing = VitalCrossing[static_cast<int32>(Vital)];
    Balance.PerSecond = Rate;
    Balance.WrittenAt = Rate != 0.f ? Now : 0.;
    if (Rate != 0.f) {
        Crossing = {Now + (static_cast<double>(Target) - Balance.Value) / Rate, Target};
    } else {
        Crossing = {};
    }
}

bool UMythicCombatComponent::UpdateNeeds(const FMythicNeedLevels &Levels, bool bMetabolism, bool bExposure) {
    auto *Owner = VitalOwner.Get();
    if (!Owner || !IsOwnerActorAuthoritative() || !FMath::IsFinite(Levels.Nourishment)
        || !FMath::IsFinite(Levels.Hydration) || !FMath::IsFinite(Levels.Warmth) || !FMath::IsFinite(Levels.Wetness)) return false;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    auto Sample = Owner->GetSurvivalValues();
    if (bMetabolism) {
        const auto Drain = [&](EMythicVital Vital, FMassAbilityResourceSample &Balance, float Points, float Maximum, float Rate) {
            Balance.Value = FMath::Clamp(Points, 0.f, Maximum);
            Balance.Maximum = Maximum;
            const float Target = UMythicValuesSettings::Get().bSurvivalNeedsEnabled
                ? FSurvivalThresholds().NextDrainBoundary(Vital == EMythicVital::Nourishment, Balance.Value, Maximum) : 0.f;
            ScheduleVital(Vital, Balance, Now, -FMath::Max(0.f, Rate), Target);
        };
        Drain(EMythicVital::Nourishment, Sample.Nourishment, Levels.Nourishment, GetStat(STAT_MAX_NOURISHMENT), GetStat(STAT_NOURISHMENT_DECAY_RATE));
        Drain(EMythicVital::Hydration, Sample.Hydration, Levels.Hydration, GetStat(STAT_MAX_HYDRATION), GetStat(STAT_HYDRATION_DECAY_RATE));
    }
    auto *Player = PlayerSurvival.Get();
    if (bExposure) {
        const float MaxWarmth = GetStat(STAT_MAX_WARMTH), MaxWetness = GetStat(STAT_MAX_WETNESS);
        const float Heat = FMath::Clamp(Levels.Warmth, 0.f, MaxWarmth), Wet = FMath::Clamp(Levels.Wetness, 0.f, MaxWetness);
        const auto Flow = Player ? Player->EvaluateExposure(Heat, Wet, MaxWarmth, MaxWetness) : FMythicExposureFlow{};
        Sample.Warmth = {Flow.Warmth != 0.f ? Now : 0., Heat, Flow.Warmth, MaxWarmth};
        Sample.Wetness = {Flow.Wetness != 0.f ? Now : 0., Wet, Flow.Wetness, MaxWetness};
        Sample.WarmthGoal = Flow.Goal;
    }
    Owner->PublishSurvival(Sample);
    if (VitalOwner.Get() != Owner) return false;
    if (!bApplyingCondition && (bSurvivalBound || Player) && !bChangingSurvival) RefreshSurvivalStates();
    if (VitalOwner.Get() != Owner) return false;
    if (bExposure && Player && PlayerSurvival.Get() == Player) Player->ScheduleExposure(Owner->GetSurvivalValues());
    if (!bCommittingVitals) ArmVitalDeadline();
    return true;
}

void UMythicCombatComponent::ArmVitalDeadline() {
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

void UMythicCombatComponent::SettleDueCondition() {
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    if (!Clock || !IsOwnerActorAuthoritative() || IsConditionTransitionActive()) return;
    // A save or departure can occur before Clock dispatches a boundary created by another callback.
    if (VitalDeadlineHandle && VitalDeadline <= Clock->GetWorldTime()) {
        Clock->Cancel(VitalDeadlineHandle);
        CommitVitalCrossings();
    }
    if (IsValid(this)) ExecuteDueStatusPulses();
}

void UMythicCombatComponent::CommitVitalCrossings() {
    VitalDeadlineHandle = 0;
    if (!VitalOwner.IsValid() || !IsOwnerActorAuthoritative() || !GetWorld()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_CommitVitalCrossings);
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    TOptional<float> Health, Shield, Stamina, Food, Water;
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
            if (Index == static_cast<int32>(EMythicVital::Nourishment)) {
                Food = Settled;
            } else if (Index == static_cast<int32>(EMythicVital::Hydration)) {
                Water = Settled;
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
    const bool bNeedDue = Food || Water;
    if (bNeedDue || bExposureDue || Health || Shield || Stamina) {
        TGuardValue<bool> Committing(bCommittingVitals, true);
        if (bNeedDue && bSurvivalBound && FirstNeed < Now) AdjustRecovery(Health, Stamina, FirstNeed, Now);
        if (Health) RefreshVital(EMythicVital::Health, true, {}, Health);
        if (Shield) RefreshVital(EMythicVital::Shield, true, {}, Shield);
        if (Stamina) RefreshVital(EMythicVital::Stamina, true, {}, Stamina);
        if (auto *Owner = VitalOwner.Get(); Owner && (bNeedDue || bExposureDue)) {
            auto Levels = Owner->GetSurvivalValues().Read(Now);
            if (Food) Levels.Nourishment = *Food;
            if (Water) Levels.Hydration = *Water;
            UpdateNeeds(Levels, bNeedDue, bExposureDue);
        }
    }
    ArmVitalDeadline();
}
