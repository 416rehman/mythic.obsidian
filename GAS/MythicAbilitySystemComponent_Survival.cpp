#include "GAS/MythicAbilitySystemComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicTags_GAS.h"
#include "MassAbilityStatSnapshot.h"
#include "World/Survival/MythicSurvivalComponent.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Survival/SurvivalCore.h"

namespace {
bool HasSurvivalEffect(const UAbilitySystemComponent &ASC, const UGameplayEffect *Definition) {
    for (const FActiveGameplayEffect &Active : &ASC.GetActiveGameplayEffects()) {
        if (Active.Spec.Def == Definition && !Active.IsPendingRemove) return true;
    }
    return false;
}
}

void UMythicAbilitySystemComponent::ClearSurvivalStates() {
    if (!bSurvivalBound) return;
    bSurvivalBound = false;
    ActiveSurvivalMask = 0;
    DropSurvivalEffects();
}

void UMythicAbilitySystemComponent::DropSurvivalEffects() {
    for (auto &Handle : SurvivalHandles) FMythicVitalSchedule::Drop(GetWorld(), Handle);
}

bool UMythicAbilitySystemComponent::RefreshSurvivalStates(TOptional<uint8> Previous) {
    auto *Owner = VitalOwner.Get();
    const auto *Set = GetSet<UMythicAttributeSet_Survival>();
    if (!Owner || !Set || !IsOwnerActorAuthoritative() || bChangingSurvival) return false;
    const auto &Values = UMythicValuesSettings::Get();
    if (!FMythicSurvivalCore::IsSurvivalActive(Values.bSurvivalNeedsEnabled, true, HasMatchingGameplayTag(GAS_STATE_DEAD))) {
        ClearSurvivalStates();
        return true;
    }
    const auto Levels = Set->GetLevels();
    const uint8 Mask = FMythicSurvivalCore::ResolveGauges(
        Levels.Nourishment, Set->GetMaxNourishment(), Levels.Hydration, Set->GetMaxHydration(),
        Levels.Warmth, Set->GetMaxWarmth(), Levels.Wetness, Set->GetMaxWetness(),
        FSurvivalThresholds(Values), Previous.Get(ActiveSurvivalMask));
    bSurvivalBound = true;
    if (!Mask && !ActiveSurvivalMask) return true;

    const auto *Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry) return false;
    // A state can begin before the character joins Mass. Its effect starts when they do.
    const auto Schedule = FMythicVitalSchedule::ForStatus(*this, true);
    TGuardValue<bool> Guard(bChangingSurvival, true);
    for (const auto &Row : Registry->GetSurvivalEffects()) {
        const bool bActive = (Mask & Row.Bit) != 0;
        auto &Handle = SurvivalHandles[FMath::CountTrailingZeros(static_cast<uint32>(Row.Bit))];
        if (!bActive) {
            FMythicVitalSchedule::Drop(GetWorld(), Handle);
        } else if (const auto *Definition = Row.Effect.GetDefaultObject(); Definition && Schedule && !Schedule->Holds(Handle)
            // An independently granted effect belongs to its original source, including when the gauge recovers.
            && !HasSurvivalEffect(*this, Definition)) {
            auto Held = Schedule->Hold(*this, *Definition);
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

double UMythicAbilitySystemComponent::NextNeedBoundary() const {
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
            const bool bHealth = Modifier.Attribute == UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
            if (!bHealth && Modifier.Attribute != UMythicAttributeSet_Utility::GetStaminaRegenRateAttribute()) continue;
            float Change;
            if (Modifier.ModifierOp != EGameplayModOp::Additive
                || !Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(Group.Level, Change)
                || !FMath::IsFinite(Change)) return false;
            Changes.Add({Group.Remaining, bHealth ? -Change : 0.f, bHealth ? 0.f : -Change});
        }
    }
    return true;
}

bool UMythicAbilitySystemComponent::PlanRecovery(FMythicRecovery &Out, double From, double Until,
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
            if (!bLeaving) return !HasSurvivalEffect(*this, Row.Effect.GetDefaultObject());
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
    const auto Evaluate = [&](const FGameplayAttribute &Attribute, float FMythicRecovery::FChange::*Member) {
        const auto Rule = UMythicAttributeSet::CaptureCombatStat(*this, Attribute);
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
    return Evaluate(UMythicAttributeSet_Defense::GetHealthRegenRateAttribute(), &FMythicRecovery::FChange::Health)
        && Evaluate(UMythicAttributeSet_Utility::GetStaminaRegenRateAttribute(), &FMythicRecovery::FChange::Stamina);
}

void UMythicAbilitySystemComponent::AdjustRecovery(TOptional<float> &HealthValue, TOptional<float> &StaminaValue, double From, double Until) {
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
