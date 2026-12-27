#include "GAS/MythicCombatComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicStatComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassAbilityStatSnapshot.h"
#include "Mythic.h"
#include "Player/Proficiency/MythicProficiencyLevels.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatRules.h"
#include "Stats/MythicTags_Stats.h"

namespace {
/** Add the stats a hit reads from this character, and mark the ones it reads from the attacker. */
void AddCombatStats(const UMythicCombatComponent &System, TFunctionRef<void(const FMythicStat &, bool)> Add) {
    const auto Include = [&](const FMythicStat &Key, bool bSource = true) {
        if (System.HasStat(Key)) Add(Key, bSource);
    };
    for (const auto &Read : FMythicDamageApplication::GetStatReads()) Include(Read.Stat, Read.Side == EMythicStatSide::Source);
    for (const auto &Contribution : GetDefault<UMythicCombatSettings>()->StatContributions.Contributions) {
        Include(Contribution.SourceStat);
    }
    Include(STAT_STATUS_THRESHOLD_REDUCTION);
    for (const auto &Key : UMythicStatusRegistry::GetStats().Scaling) Include(Key);
    if (const auto *Game = System.GetWorld() ? System.GetWorld()->GetGameInstance() : nullptr) {
        if (const auto *Registry = Game->GetSubsystem<UMythicStatusRegistry>()) {
            for (const auto *Status : Registry->GetAllStatuses()) {
                if (Status) Include(Status->IncomingBuildupMultiplier, false);
            }
        }
    }
}
}

void UMythicCombatComponent::RecordStats() {
    Stats = MakeShared<FMythicCombatStats>();
    for (const auto &Rule : FMythicStatRules::Get().GetAll()) {
        auto &Entry = Stats->Values.Add(Rule.Stat);
        Entry.Start = Entry.BeforeGear = Entry.WithGear = Entry.Current = Rule.Default;
        Stats->Compile(Rule.Stat);
        PublishStat(Rule.Stat, Rule.Default);
    }
    MarkCombatStats();
}

void UMythicCombatComponent::MarkCombatStats() {
    AddCombatStats(*this, [&](const FMythicStat &Key, bool bSource) { Stats->Values.FindChecked(Key).bSource |= bSource; });
}

bool UMythicCombatComponent::HasStat(const FMythicStat &Stat) const {
    return FMythicStatRules::Get().Find(Stat) != nullptr;
}

float UMythicCombatComponent::GetStat(const FMythicStat &Stat) const {
    if (Stats) {
        const auto *Entry = Stats->Values.Find(Stat);
        return Entry ? Entry->Current : 0.f;
    }
    const auto *Owned = UMythicStatComponent::Find(this);
    const auto *Received = Owned ? Owned->Find(Stat) : nullptr;
    return Received ? Received->Value : FMythicStatRules::GetDefault(Stat);
}

float UMythicCombatComponent::GetStatBase(const FMythicStat &Stat) const {
    if (Stats) {
        const auto *Entry = Stats->Values.Find(Stat);
        return Entry ? Entry->WithGear : 0.f;
    }
    const auto *Owned = UMythicStatComponent::Find(this);
    const auto *Received = Owned ? Owned->Find(Stat) : nullptr;
    return Received ? Received->WithGear : FMythicStatRules::GetDefault(Stat);
}

TSharedPtr<const UE::MassAbilities::FStatSnapshot> UMythicCombatComponent::CaptureStat(const FMythicStat &Stat) const {
    if (Stats) {
        const auto *Rule = Stats->Find(Stat);
        return Rule ? *Rule : nullptr;
    }
    // The server sends the finished number without the changes behind it.
    if (!HasStat(Stat)) return {};
    return MakeShared<UE::MassAbilities::FStatSnapshot>(GetStat(Stat));
}

bool UMythicCombatComponent::ReadStat(const FMythicStat &Stat, const FGameplayTagContainer &Source,
        const FGameplayTagContainer &Target, float &Out, const float *Base) const {
    const auto Rule = CaptureStat(Stat);
    return Rule && Rule->Evaluate(Source, Target, Out, Base);
}

float UMythicCombatComponent::ReadCap(const FMythicStatRule &Rule) const {
    return Rule.LimitedBy.IsValid() ? GetStat(Rule.LimitedBy) : 0.f;
}

float UMythicCombatComponent::LimitBase(const FMythicStatRule &Rule, float Value) const {
    return Rule.bLimitBase ? Rule.Limit(Value, ReadCap(Rule)) : Value;
}

void UMythicCombatComponent::SetStatBase(const FMythicStat &Stat, float Value) {
    const auto *Rule = FMythicStatRules::Get().Find(Stat);
    if (!ensureMsgf(Stats && Rule, TEXT("%s cannot store %s"), *GetNameSafe(GetOwner()), *Stat.GetName())) return;
    auto &Entry = Stats->Values.FindChecked(Stat);
    Stats->AcceptBase(Stat, LimitBase(*Rule, Value));
    Value = Entry.WithGear;
    if (const auto &Compiled = Stats->Compile(Stat)) Compiled->Evaluate({}, {}, Value);
    Value = Rule->Limit(Value, ReadCap(*Rule));
    if (Stat == STAT_MAX_SHIELD) {
        const float Extra = ExtraShieldCapacity();
        if (Extra > 0.f) ensure(ProjectShieldCapacity(Extra, Value));
    }

    const float Before = Entry.Current;
    Entry.Current = Value;
    FollowStat(Stat, Before);
    // Everything below can tell a listener that reads this stat.
    PublishStat(Stat, Value);
    ApplyLimit(*Rule);
    InvalidatePressureSnapshot();
    RefreshDerivedStats(&Stat);
    if (!bApplyingCondition && (FindBalance(Stat) || Stat == STAT_NOURISHMENT_DECAY_RATE || Stat == STAT_HYDRATION_DECAY_RATE)) {
        const bool bExposure = Stat == STAT_MAX_WARMTH || Stat == STAT_MAX_WETNESS;
        UpdateNeeds(GetLevels(), !bExposure, bExposure);
    }
    MythicProficiencyLevels::Refresh(*this, Stat);

    const auto *Listeners = StatListeners.Find(Stat);
    if (!Listeners) return;
    // A listener can start listening to another stat and move the map.
    const auto Told = *Listeners;
    Told.Broadcast({Stat, Before, Value});
}

void UMythicCombatComponent::ApplyLimit(const FMythicStatRule &Maximum) {
    if (bApplyingLimits || Maximum.Limits.IsEmpty()) return;
    TGuardValue<bool> Applying(bApplyingLimits, true);
    const auto &Rules = FMythicStatRules::Get();
    for (const auto &Stat : Maximum.Limits) {
        const auto &Rule = *Rules.Find(Stat);
        const float Current = GetStat(Stat);
        const bool bFits = FMath::IsNearlyEqual(Current, Rule.Limit(Current, ReadCap(Rule)), KINDA_SMALL_NUMBER);
        // A stat that keeps its surplus can also rise with a higher maximum.
        if (!bFits || !Rule.bLimitBase) SetStatBase(Stat, GetStatBase(Stat));
    }
}

void UMythicCombatComponent::FollowStat(const FMythicStat &Stat, float Before) {
    if (Stat == STAT_MAX_HEALTH) {
#if WITH_DEV_AUTOMATION_TESTS
        if (!BoundLife.IsValid() && UnboundTestHealth.Get(0.f) > GetStat(Stat)) SetHealth(GetStat(Stat));
#endif
        RefreshVital(EMythicVital::Health, false, Before);
    } else if (Stat == STAT_MAX_SHIELD) {
#if WITH_DEV_AUTOMATION_TESTS
        if (!BoundLife.IsValid() && UnboundTestShield > GetStat(Stat)) SetShield(GetStat(Stat));
#endif
        RefreshVital(EMythicVital::Shield, false, Before);
    } else if (Stat == STAT_MAX_STAMINA) {
        RefreshVital(EMythicVital::Stamina, false, Before);
    } else if (Stat == STAT_HEALTH_REGEN_RATE) {
        RefreshVital(EMythicVital::Health, false);
    } else if (Stat == STAT_SHIELD_REGEN_RATE) {
        RefreshVital(EMythicVital::Shield, false);
    } else if (Stat == STAT_STAMINA_REGEN_RATE) {
        RefreshVital(EMythicVital::Stamina, false);
    }
}

void UMythicCombatComponent::SetStartingStats(TConstArrayView<TSubclassOf<UMythicEffect>> Effects) {
    if (!ensure(Stats)) return;
    auto &Own = *Stats;
    FMythicStartingStats Start;
    TArray<FText> Problems;
    Own.DerivedKeys.Reset();
    Start.Read(Effects, Own.DerivedKeys, Problems);
    Own.Derived.Reset(Start.Derived.Num());
    for (auto &Row : Start.Derived) Own.Derived.Add({MoveTemp(Row)});
    const auto &Rules = FMythicStatRules::Get();
    const auto Limit = [&](const FMythicStat &Stat, float Value) { return LimitBase(*Rules.Find(Stat), Value); };
    for (const auto &[Stat, Value] : Start.Bases) {
        if (HasStat(Stat) && Own.SetStart(Stat, Value, Limit)) {
            RefreshStat(Stat);
        } else {
            Problems.Add(FText::FromString(FString::Printf(TEXT("%s cannot start at %g."), *Stat.GetName(), Value)));
        }
    }
    RefreshDerivedStats();
    for (const auto &Problem : Problems) UE_LOG(Myth, Error, TEXT("%s: %s"), *GetNameSafe(GetOwner()), *Problem.ToString());
}

bool UMythicCombatComponent::SetPermanentStats(TArray<FMythicPermanentStat> &&Rows, FString &Error) {
    if (!Stats) {
        Error = FString::Printf(TEXT("%s has no stats for rewards and gear to change."), *GetNameSafe(GetOwner()));
        return false;
    }
    TArray<FMythicStat> Changed;
    const auto &Rules = FMythicStatRules::Get();
    const auto Limit = [&](const FMythicStat &Stat, float Value) { return LimitBase(*Rules.Find(Stat), Value); };
    if (!Stats->SetPermanent(MoveTemp(Rows), Limit, Changed, Error)) return false;
    for (const auto &Stat : Changed) RefreshStat(Stat);
    return true;
}

void UMythicCombatComponent::SetWornGear(const TSharedPtr<const FMythicEquippedAffixes> &Gear) {
    if (Stats) Stats->Equipment = Gear;
}

void UMythicCombatComponent::RefreshDerivedStats(const FMythicStat *Changed) {
    TArray<FMythicStat, TInlineAllocator<4>> Moved;
    TArray<float, TInlineAllocator<4>> Arguments;
    const auto &Keys = Stats->DerivedKeys;
    for (auto &Row : Stats->Derived) {
        const auto &Reads = Row.Calculation.Reads;
        if (Changed && !Reads.ContainsByPredicate([&](int32 Slot) { return Keys[Slot] == *Changed; })) continue;
        Arguments.Reset();
        for (int32 Slot : Reads) Arguments.Add(GetStat(Keys[Slot]));
        float Amount = 0.f;
        if (!ensureMsgf(Row.Calculation.Compute(Amount, Arguments, Row.Calculation.Parameters) && FMath::IsFinite(Amount),
                TEXT("%s works out an invalid %s"), *GetNameSafe(Row.Effect), *Keys[Row.Slot].GetName())
            || Row.Amount == Amount) continue;
        Row.Amount = Amount;
        Moved.AddUnique(Keys[Row.Slot]);
    }
    for (const auto &Stat : Moved) RefreshStat(Stat);
}

void UMythicCombatComponent::SetPlayerStats(FMythicPlayerValuesFragment *Values) {
    bOnMass = Values != nullptr;
    if (!Stats) return;
    if (Values) {
        // Statuses can register after the last body arrived.
        MarkCombatStats();
        Values->CombatStats = Stats;
        FMythicVitalSchedule::Resume(*this);
        return;
    }
    FMythicVitalSchedule::Pause(*this);
    // The rest end with the body, and their numbers have to drop back now.
    TArray<FMythicStat, TInlineAllocator<4>> Changed;
    for (const auto &Mod : Stats->Modifiers) Changed.AddUnique(Mod.Stat);
    Stats->Modifiers.Reset();
    for (const auto &Stat : Changed) RefreshStat(Stat);
}

void UMythicCombatComponent::SetEffectModifiers(UE::MassAbilities::FEffectHandle Source, const UMythicEffect &Effect,
        TConstArrayView<float> Amounts, int32 Stacks) {
    if (Effect.Modifiers.IsEmpty() || !ensure(Stats) || !Stats->SetModifiers(Source, Effect, Amounts, Stacks)) return;
    TArray<FMythicStat, TInlineAllocator<4>> Changed;
    for (const auto &Mod : Effect.Modifiers) Changed.AddUnique(Mod.Stat);
    for (const auto &Stat : Changed) RefreshStat(Stat);
}

void UMythicCombatComponent::RefreshStat(const FMythicStat &Stat) {
    if (!Stats) return;
    if (const auto *Base = Stats->FindBase(Stat)) SetStatBase(Stat, Base->WithGear);
}

void UMythicCombatComponent::PublishStat(const FMythicStat &Stat, float Value) const {
    auto *Player = UMythicStatComponent::Find(this);
    const auto *Base = Player ? Stats->FindBase(Stat) : nullptr;
    if (Base) Player->Publish(Stat, {Value, Base->BeforeGear, Base->WithGear});
}
