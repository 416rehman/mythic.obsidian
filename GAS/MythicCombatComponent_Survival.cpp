#include "GAS/MythicCombatComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Life/MythicCondition.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicTagComponent.h"
#include "MassAbilityStatSnapshot.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Survival/MythicSurvivalComponent.h"
#include "World/Survival/SurvivalCore.h"
#include "Stats/MythicTags_Stats.h"

UMythicCombatComponent::FLevel UMythicCombatComponent::FindBalance(const FMythicStat &Capacity) {
    if (Capacity == STAT_MAX_NOURISHMENT) return &FMythicNeedLevels::Nourishment;
    if (Capacity == STAT_MAX_HYDRATION) return &FMythicNeedLevels::Hydration;
    if (Capacity == STAT_MAX_WARMTH) return &FMythicNeedLevels::Warmth;
    if (Capacity == STAT_MAX_WETNESS) return &FMythicNeedLevels::Wetness;
    return nullptr;
}

bool UMythicCombatComponent::IsNeed(const FMythicStat &Stat) {
    return FindBalance(Stat) || Stat == STAT_NOURISHMENT_CHANGE || Stat == STAT_NOURISHMENT_DECAY_RATE || Stat == STAT_HYDRATION_DECAY_RATE;
}

FMythicNeedLevels UMythicCombatComponent::GetLevels() const {
    if (const auto *Body = BoundLife.Get()) return Body->GetSurvivalValues().Read(UMythicClockSubsystem::Now(*GetWorld()));
    if (PausedLevels) return *PausedLevels;
    return {GetStat(STAT_MAX_NOURISHMENT), GetStat(STAT_MAX_HYDRATION),
        UMythicValuesSettings::Get().NeutralWarmthFraction * GetStat(STAT_MAX_WARMTH), 0.f};
}

float UMythicCombatComponent::GetHunger() const {
    const float Full = GetStat(STAT_MAX_NOURISHMENT);
    return Full > 0.f ? 1.f - GetNourishment() / Full : 0.f;
}

float UMythicCombatComponent::GetThirst() const {
    const float Full = GetStat(STAT_MAX_HYDRATION);
    return Full > 0.f ? 1.f - GetHydration() / Full : 0.f;
}

void UMythicCombatComponent::ClearSurvivalStates() {
    if (!bSurvivalBound) return;
    bSurvivalBound = false;
    ActiveSurvivalMask = 0;
    for (auto &Handle : SurvivalHandles) FMythicVitalSchedule::Drop(GetWorld(), Handle);
}

bool UMythicCombatComponent::RefreshSurvivalStates(TOptional<uint8> Previous) {
    auto *Owner = VitalOwner.Get();
    if (!Owner || !IsOwnerActorAuthoritative() || bChangingSurvival) return false;
    const auto &Values = UMythicValuesSettings::Get();
    if (!FMythicSurvivalCore::IsSurvivalActive(Values.bSurvivalNeedsEnabled, true, UMythicTagComponent::Has(this, GAS_STATE_DEAD))) {
        ClearSurvivalStates();
        return true;
    }
    const auto Levels = GetLevels();
    const uint8 Mask = FMythicSurvivalCore::ResolveGauges(
        Levels.Nourishment, GetStat(STAT_MAX_NOURISHMENT), Levels.Hydration, GetStat(STAT_MAX_HYDRATION),
        Levels.Warmth, GetStat(STAT_MAX_WARMTH), Levels.Wetness, GetStat(STAT_MAX_WETNESS),
        FSurvivalThresholds(Values), Previous.Get(ActiveSurvivalMask));
    bSurvivalBound = true;
    if (!Mask && !ActiveSurvivalMask) return true;

    const auto *Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry) return false;
    const auto Schedule = FMythicVitalSchedule::ForPlayer(*this);
    TGuardValue<bool> Guard(bChangingSurvival, true);
    for (const auto &Row : Registry->GetSurvivalEffects()) {
        const bool bActive = (Mask & Row.Bit) != 0;
        auto &Handle = SurvivalHandles[FMath::CountTrailingZeros(static_cast<uint32>(Row.Bit))];
        if (!bActive) {
            FMythicVitalSchedule::Drop(GetWorld(), Handle);
        } else if (const auto *Definition = Row.Effect.GetDefaultObject(); Definition && Schedule && !Schedule->Holds(Handle)) {
            auto Held = Schedule->Hold(*this, FMythicHeldEffect(*Definition));
            if (!Held.IsValid()) return false;
            if (!bSurvivalBound || VitalOwner.Get() != Owner) {
                FMythicVitalSchedule::Drop(GetWorld(), Held);
                return false;
            }
            Handle = Held;
        }
        if (!bSurvivalBound || VitalOwner.Get() != Owner) return false;
        if (bActive == ((ActiveSurvivalMask & Row.Bit) != 0)) continue;
        ActiveSurvivalMask ^= Row.Bit;
        if (auto *Player = PlayerSurvival.Get()) Player->NotifyStatus(Row, bActive);
        if (!bSurvivalBound || VitalOwner.Get() != Owner) return false;
    }
    ActiveSurvivalMask = Mask;
    return true;
}

double UMythicCombatComponent::NextNeedBoundary() const {
    const auto At = [this](EMythicVital Vital) {
        const double Due = VitalCrossing[static_cast<int32>(Vital)].At;
        return Due > 0. ? Due : MAX_dbl;
    };
    return FMath::Min(At(EMythicVital::Nourishment), At(EMythicVital::Hydration));
}

void FMythicRecovery::AppendSurvivalChanges(const FDrain &Food, const FDrain &Water, uint8 Active, double From, double Until,
    TConstArrayView<FMythicMappedSurvivalStatus> Effects, TFunctionRef<bool(const FMythicMappedSurvivalStatus &, bool)> MayChange) {
    const FSurvivalThresholds Thresholds;
    for (const auto &Row : Effects) {
        if (Row.HealthRegen == 0.f && Row.StaminaRegen == 0.f) continue;
        const bool bLeaving = Row.Bit == ESSB_WellFed;
        if (((Active & Row.Bit) != 0) != bLeaving) continue;
        const auto &Drain = Row.Bit == ESSB_Dehydrated ? Water : Food;
        if (Drain.Maximum <= 0.f || Drain.Gauge.PerSecond >= 0.f) continue;
        const float Enter = Row.Bit == ESSB_Dehydrated ? Thresholds.DehydratedEnter : Thresholds.StarvingEnter;
        if (!bLeaving && (Enter <= 0.f || (Row.Bit != ESSB_Dehydrated && Row.Bit != ESSB_Starving))) continue;
        const float Boundary = bLeaving ? Thresholds.WellFedEnd(Drain.Maximum) : Thresholds.LowEntry(Enter, Drain.Maximum);
        const double At = Drain.Due(Boundary);
        if (At >= Until || !MayChange(Row, bLeaving)) continue;
        const float Sign = bLeaving ? -1.f : 1.f;
        Changes.Add({FMath::Max(0., At - From), Sign * Row.HealthRegen, Sign * Row.StaminaRegen});
    }
}

bool FMythicRecovery::AppendExposureChanges(const UMythicStatusRegistry &Registry,
        TConstArrayView<FMythicStatusSpill> Statuses, double Horizon) {
    // Restore the additive amount at expiry. Equipment and perks still modify the resulting rate.
    for (const auto &Group : Statuses) {
        if (!Group.bWorldSource || Group.bInhibited || Group.Remaining >= Horizon) continue;
        const auto *Status = Registry.FindStatus(Group.Status);
        if (!Status || !Status->bWorldExposure) continue;
        const auto *Effect = Status->EffectToApply.GetDefaultObject();
        if (!Effect) return false;
        for (const auto &Modifier : Effect->Modifiers) {
            const bool bHealth = Modifier.Stat == STAT_HEALTH_REGEN_RATE;
            if (!bHealth && Modifier.Stat != STAT_STAMINA_REGEN_RATE) continue;
            float Change;
            if (Modifier.Operation != EMassAbilityOperation::AddBase || !Modifier.Amount.ReadNumber(Group.Level, Change)
                || !FMath::IsFinite(Change)) return false;
            Changes.Add({Group.Remaining, bHealth ? -Change : 0.f, bHealth ? 0.f : -Change});
        }
    }
    return true;
}

bool UMythicCombatComponent::PlanRecovery(FMythicRecovery &Out, double From, double Until,
                                               TConstArrayView<FMythicStatusSpill> TimedStatuses) {
    Out.Changes.Reset();
    const bool bNeedsChange = bSurvivalBound && (bCommittingVitals || NextNeedBoundary() < Until);
    if (!bNeedsChange && TimedStatuses.IsEmpty()) return true;
    const auto *Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry || !Out.AppendExposureChanges(*Registry, TimedStatuses, Until - From)) return false;
    if (bNeedsChange) {
        const auto Sample = [this](EMythicVital Vital) {
            const auto Gauge = ReadVital(Vital);
            return Gauge.bSet ? FMythicRecovery::FDrain{{Gauge.Balance.Value, Gauge.Balance.PerSecond},
                                                         Gauge.Balance.Maximum, Gauge.Balance.WrittenAt}
                               : FMythicRecovery::FDrain{};
        };
        const auto CanChange = [this](const FMythicMappedSurvivalStatus &Row, bool bLeaving) {
            if (!bLeaving) return true;
            const auto Clock = FMythicVitalSchedule::ForStatus(*this);
            return Clock && Clock->Holds(SurvivalHandles[FMath::CountTrailingZeros(static_cast<uint32>(Row.Bit))]);
        };
        Out.AppendSurvivalChanges(Sample(EMythicVital::Nourishment), Sample(EMythicVital::Hydration),
            ActiveSurvivalMask, From, bCommittingVitals ? Until : MAX_dbl, Registry->GetSurvivalEffects(), CanChange);
    }
    if (Out.Changes.IsEmpty()) return true;
    Out.Changes.Sort([](const auto &A, const auto &B) { return A.At < B.At; });

    // Evaluate each prospective AddBase change through the character's current rule. Multipliers, overrides and
    // modifiers from items or perks stay in the same channels, and changing a rate never applies an effect twice.
    const auto Evaluate = [&](const FMythicStat &Stat, float FMythicRecovery::FChange::*Member) {
        const auto Rule = CaptureStat(Stat);
        if (!Rule) return false;
        float Base = Rule->GetBase();
        for (auto &Change : Out.Changes) {
            Base += Change.*Member;
            float Evaluated;
            if (!Rule->Evaluate({}, {}, Evaluated, &Base)) return false;
            Change.*Member = FMath::Max(0.f, Evaluated);
        }
        return true;
    };
    return Evaluate(STAT_HEALTH_REGEN_RATE, &FMythicRecovery::FChange::Health)
        && Evaluate(STAT_STAMINA_REGEN_RATE, &FMythicRecovery::FChange::Stamina);
}

void UMythicCombatComponent::AdjustRecovery(TOptional<float> &HealthValue, TOptional<float> &StaminaValue, double From, double Until) {
    // A delayed wake can span several changes in hunger or thirst.
    const auto Health = ReadVital(EMythicVital::Health);
    const auto Stamina = ReadVital(EMythicVital::Stamina);
    const auto Recovering = [](const FVitalGauge &Gauge) { return Gauge.Balance.PerSecond > 0.f; };
    if (!Recovering(Health) && !Recovering(Stamina)) return;
    FMythicRecovery Plan;
    if (!ensure(PlanRecovery(Plan, From, Until)) || Plan.Changes.IsEmpty()) return;
    const auto Adjust = [&](TOptional<float> &Result, const FVitalGauge &Gauge, float FMythicRecovery::FChange::*Rate) {
        const auto &Balance = Gauge.Balance;
        if (!Recovering(Gauge) || Balance.WrittenAt > From) return;
        const FMythicRateAttribute Sample{Balance.Read(From), Balance.PerSecond};
        Result = Plan.Read(Sample, Until - From, Balance.Maximum, Rate);
    };
    Adjust(HealthValue, Health, &FMythicRecovery::FChange::Health);
    Adjust(StaminaValue, Stamina, &FMythicRecovery::FChange::Stamina);
}
