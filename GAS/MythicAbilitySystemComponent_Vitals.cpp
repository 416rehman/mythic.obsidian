#include "GAS/MythicAbilitySystemComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameplayEffectAggregator.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Survival/MythicSurvivalComponent.h"
#include "World/Survival/SurvivalCore.h"

TSharedPtr<const FMythicCombatStats> UMythicAbilitySystemComponent::PlayerStats(const UAbilitySystemComponent &System) {
    // An effect can start another action while Unreal still has pending attribute updates.
    if (FScopedAggregatorOnDirtyBatch::GlobalBatchCount) return {};
    if (const auto *Player = Cast<UMythicAbilitySystemComponent>(&System)) return Player->BoundStats.Pin();
    return {};
}

void UMythicAbilitySystemComponent::SetPlayerStats(FMythicPlayerValuesFragment *Values) {
    BoundStats.Reset();
    if (!Values) {
        DropSurvivalEffects();
        return;
    }

    const auto Previous = Values->CombatStats;
    Values->CombatStats = BuildCombatStats(*this);
    BoundStats = Values->CombatStats;
    if (!Previous || Previous->Modifiers.IsEmpty()) return;
    // Effects belong to the character's record, so they outlast a new binding of its stats.
    TArray<FGameplayAttribute> Changed;
    for (const auto &Mod : Previous->Modifiers) Changed.AddUnique(Mod.Attribute);
    Values->CombatStats->Modifiers = MoveTemp(Previous->Modifiers);
    for (const auto &Attribute : Changed) RefreshStat(Attribute);
}

void UMythicAbilitySystemComponent::SetEffectModifiers(UE::MassAbilities::FEffectHandle Source, const UGameplayEffect &Effect,
        float Level, int32 Stacks) {
    if (Effect.Modifiers.IsEmpty()) return;
    const auto Stats = BoundStats.Pin();
    // A player can leave Mass before their effects end. The number still has to drop back.
    if (Stats && !Stats->SetModifiers(Source, Effect, Level, Stacks)) return;
    TArray<FGameplayAttribute, TInlineAllocator<4>> Changed;
    for (const auto &Mod : Effect.Modifiers) Changed.AddUnique(Mod.Attribute);
    for (const auto &Attribute : Changed) RefreshStat(Attribute);
}

void UMythicAbilitySystemComponent::RefreshStat(const FGameplayAttribute &Attribute) {
    if (HasAttributeSetForAttribute(Attribute)) SetNumericAttributeBase(Attribute, GetNumericAttributeBase(Attribute));
}

TSharedPtr<FMythicCombatStats> UMythicAbilitySystemComponent::BuildCombatStats(UAbilitySystemComponent &System) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_PublishPlayerStats);
    auto Stats = MakeShared<FMythicCombatStats>();
    if (const auto *Owner = System.GetOwner()) {
        if (const auto *Affixes = Owner->FindComponentByClass<UMythicAffixApplicationComponent>()) {
            Stats->Equipment = Affixes->GetEquippedAffixes();
        }
    }
    const auto Include = [&](const FGameplayAttribute &Key, bool bSource = true) {
        if (!Key.IsValid()) return;
        if (auto *Entry = Stats->Values.Find(Key)) {
            Entry->bSource |= bSource;
        } else if (System.HasAttributeSetForAttribute(Key)) {
            Stats->Values.Add(Key, FMythicCombatStats::FEntry{UMythicAttributeSet::ImportCombatStat(System, Key), bSource});
        }
    };
    const UGameplayEffectExecutionCalculation *Executions[] = {
        GetDefault<UMythicDamageApplication>(), GetDefault<UMythicDamageCalculation>()
    };
    for (const auto *Execution : Executions) {
        for (const auto &Capture : Execution->GetAttributeCaptureDefinitions()) {
            Include(Capture.AttributeToCapture, Capture.AttributeSource == EGameplayEffectAttributeCaptureSource::Source);
        }
    }
    for (const auto &Contribution : GetDefault<UMythicCombatSettings>()->StatContributions.Contributions) {
        Include(Contribution.SourceStat);
    }
    Include(UMythicAttributeSet_Offense::GetStatusThresholdReductionAttribute());
    for (const auto &Key : UMythicStatusRegistry::ScalingAttributes()) Include(Key);
    if (const auto *Game = System.GetWorld() ? System.GetWorld()->GetGameInstance() : nullptr) {
        if (const auto *Registry = Game->GetSubsystem<UMythicStatusRegistry>()) {
            for (const auto *Status : Registry->GetAllStatuses()) {
                if (!Status) continue;
                Include(Status->BonusDamageAttribute);
                Include(Status->DurationMultiplierAttribute);
                Include(Status->ControlMagnitudeAttribute);
                Include(Status->IncomingBuildupMultiplier, false);
            }
        }
    }
    return Stats;
}

void UMythicAbilitySystemComponent::StartVitalRates(UMythicLifeComponent &Owner) {
    if (!IsOwnerActorAuthoritative() || VitalOwner.Get() == &Owner) return;
    if (const auto *Previous = VitalOwner.Get()) StopVitalRates(*Previous);
    VitalOwner = &Owner;
    for (UAttributeSet *Base : GetSpawnedAttributes()) {
        if (auto *Set = Cast<UMythicAttributeSet>(Base)) {
            Set->CombatStats.Reset();
            Set->VitalOwner = this;
        }
    }
    SetPlayerStats(Owner.FindPlayerValues());
    if (HasMatchingGameplayTag(GAS_STATE_SPRINTING) && Owner.GetOwner()) {
        const float Threshold = GetDefault<UMythicCombatSettings>()->MovingSpeedThresholdCmPerSec;
        bMovingForSprint = Owner.GetOwner()->GetVelocity().SizeSquared2D() > FMath::Square(Threshold);
    }
    if (GetSet<UMythicAttributeSet_Life>()) RefreshVital(EMythicVital::Health, true);
    if (GetSet<UMythicAttributeSet_Defense>()) RefreshVital(EMythicVital::Shield, true);
    if (GetSet<UMythicAttributeSet_Utility>()) RefreshVital(EMythicVital::Stamina, true);
    if (auto *Set = const_cast<UMythicAttributeSet_Survival *>(GetSet<UMythicAttributeSet_Survival>())) {
        const auto *Player = Cast<AMythicPlayerState>(GetOwnerActor());
        const auto &Values = UMythicValuesSettings::Get();
        if (Player && Player->GetSurvivalComponent() && Values.bSurvivalNeedsEnabled) {
            bSurvivalBound = true;
            PlayerSurvival = Player->GetSurvivalComponent();
            PlayerSurvival->StartRates(*this);
        }
        const FMythicNeedLevels Initial{Set->GetMaxNourishment(), Set->GetMaxHydration(),
            Values.NeutralWarmthFraction * Set->GetMaxWarmth(), 0.f};
        const auto Levels = Set->PausedLevels.Get(Initial);
        Set->PausedLevels.Reset();
        UpdateNeeds(Levels, true, true);
    }
}

void UMythicAbilitySystemComponent::StopVitalRates(const UMythicLifeComponent &Owner) {
    if (VitalOwner.Get() != &Owner) return;
    ClearOwnedShields();
    auto *Bound = VitalOwner.Get();
    BoundStats.Reset();
    for (UAttributeSet *Base : GetSpawnedAttributes()) {
        if (auto *Set = Cast<UMythicAttributeSet>(Base)) Set->VitalOwner.Reset();
    }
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
    if (GetSet<UMythicAttributeSet_Life>()) {
        const auto Final = Bound->GetHealthSample();
        if (Final.PerSecond != 0.f) Bound->PublishHealth({0., Bound->GetHealth(), 0.f, Final.Maximum});
    }
    if (const auto *Set = GetSet<UMythicAttributeSet_Defense>()) {
        const auto Final = Bound->GetShieldSample();
        if (Final.PerSecond != 0.f) Bound->PublishShield({0., Set->GetShield(), 0.f, Final.Maximum});
    }
    if (GetSet<UMythicAttributeSet_Utility>()) {
        const auto Final = Bound->GetStaminaSample();
        if (Final.PerSecond != 0.f) Bound->PublishStamina({0., Bound->GetCurrentStamina(), 0.f, Final.Maximum});
    }
    if (auto *Set = const_cast<UMythicAttributeSet_Survival *>(GetSet<UMythicAttributeSet_Survival>())) {
        // PlayerState survives possession changes. Freeze here so the next pawn keeps the last meal.
        if (GetWorld() && !GetWorld()->bIsTearingDown) {
            Set->PausedLevels = Bound->GetSurvivalValues().Read(UMythicClockSubsystem::Now(*GetWorld()));
        }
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
    ScheduleVital(Vital, Balance, Now, Rate, Target);
    if (!bCommittingVitals) ArmVitalDeadline();
    if (Vital == EMythicVital::Health) Owner->PublishHealth(Balance, Context);
    else if (Vital == EMythicVital::Stamina) Owner->PublishStamina(Balance);
    else if (Vital == EMythicVital::Shield) Owner->PublishShield(Balance, Context);
}

void UMythicAbilitySystemComponent::ScheduleVital(EMythicVital Vital, FMassAbilityResourceSample &Balance, double Now,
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

bool UMythicAbilitySystemComponent::UpdateNeeds(const FMythicNeedLevels &Levels, bool bMetabolism, bool bExposure) {
    auto *Owner = VitalOwner.Get();
    const auto *Set = GetSet<UMythicAttributeSet_Survival>();
    if (!Owner || !Set || !IsOwnerActorAuthoritative() || !FMath::IsFinite(Levels.Nourishment)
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
        Drain(EMythicVital::Nourishment, Sample.Nourishment, Levels.Nourishment, Set->GetMaxNourishment(), Set->GetNourishmentDecayRate());
        Drain(EMythicVital::Hydration, Sample.Hydration, Levels.Hydration, Set->GetMaxHydration(), Set->GetHydrationDecayRate());
    }
    auto *Player = PlayerSurvival.Get();
    if (bExposure) {
        const float MaxWarmth = Set->GetMaxWarmth(), MaxWetness = Set->GetMaxWetness();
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
