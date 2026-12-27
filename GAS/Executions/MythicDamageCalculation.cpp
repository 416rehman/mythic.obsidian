

#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "GAS/MythicEffectContext.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicTagComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"

namespace {
template <typename Decide>
bool ResolveRolls(const MythicCombat::FHitRollKey &Key, TConstArrayView<FMythicStatusProc> Procs, float SoftCap, Decide &&Apply) {
    if (!Key.IsValid()) return false;
    const MythicCombat::FHitRolls Rolls(Key);
    using MythicCombat::ERollLane;
    const auto Resolve = [&](int32 Slot, const MythicCombat::FHitRolls &Stream, ERollLane Lane) {
        Apply(Slot, [&](float Chance) {
            return Chance > 0.f && MythicCombat::RollSucceeds(
                MythicCombat::DiminishProbability(Chance, SoftCap), Stream.Roll(Lane));
        });
    };
    Resolve(0, Rolls, ERollLane::CriticalHit);
    for (int32 I = 0; I < Procs.Num(); ++I) {
        Resolve(I + 1, Rolls.Branch(Procs[I].RollId), ERollLane::StatusProc);
    }
    return true;
}

template <typename ReadAttribute>
void ResolveCapturedAttributes(FMythicEffectContext &Context, TConstArrayView<FMythicStatusProc> Procs,
                               ReadAttribute &&Read) {
    const auto &Key = Context.SourceRolls.IsValid() ? Context.SourceRolls : Context.HitRolls;
    FMythicDamageCalculation::ResolveIntentTags(Key, Procs, &Context.IntentOverrides, Context.HitIntents, Read);
}
}

bool FMythicDamageCalculation::ResolveIntentTags(const MythicCombat::FHitRollKey &Key, TConstArrayView<FMythicStatusProc> Procs,
        const FGameplayTagContainer *Overrides, FGameplayTagContainer &Intents,
        TFunctionRef<float(const FMythicStat &)> Read) {
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    return ResolveRolls(Key, Procs, SoftCap, [&](int32 Slot, auto Roll) {
        const FGameplayTag Type = Slot ? Procs[Slot - 1].Type : GAS_HIT_CRITICAL.GetTag();
        if (Overrides && Overrides->HasTagExact(Type)) return;
        if (Roll(Read(Slot ? Procs[Slot - 1].Chance : FMythicStat(STAT_CRITICAL_HIT_CHANCE)))) Intents.AddTag(Type);
        else if (Intents.HasTagExact(Type)) Intents.RemoveTag(Type);
    });
}

bool FMythicDamageCalculation::ResolveCapturedIntents(const MythicCombat::FHitRollKey &Key,
        TConstArrayView<FMythicStatusProc> Procs, TConstArrayView<float> Chances, float SoftCap, TArrayView<FMythicHitIntent> Results) {
    if (Chances.Num() != Procs.Num() + 1 || Results.Num() != Chances.Num()) return false;
    return ResolveRolls(Key, Procs, SoftCap, [&](int32 Slot, auto Roll) {
        auto &Intent = Results[Slot];
        if (!Intent.bOverridden) Intent.bEnabled = Roll(Chances[Slot]);
    });
}

void FMythicDamageCalculation::ResolveLiveSource(UMythicCombatComponent &Source,
                                                 FMythicEffectContext &Context,
                                                 const FGameplayTagContainer &SpecSourceTags) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageCalculation);
    if (!Context.SourceRolls.IsValid()) {
        Context.SourceRolls = MythicCombat::ReserveHit(Source.GetAvatarActor(), nullptr);
    }

    const FGameplayTagContainer &OwnedTags = UMythicTagComponent::Read(&Source);
    FGameplayTagContainer CombinedSourceTags;
    if (!SpecSourceTags.IsEmpty()) {
        CombinedSourceTags = OwnedTags;
        CombinedSourceTags.AppendTags(SpecSourceTags);
    }
    const auto &SourceTags = SpecSourceTags.IsEmpty() ? OwnedTags : CombinedSourceTags;
    const auto Procs = UMythicStatusRegistry::OnHitFor(&Source);
    const auto Stats = Source.GetStats();
    ResolveCapturedAttributes(Context, Procs, [&](const FMythicStat &Stat) {
        float Chance = 0.f;
        Stats->Read(Stat, SourceTags, OwnedTags, Chance, Context.HitBases.Get());
        return Chance;
    });
}

void FMythicDamageCalculation::ResolveActionIntents(FMythicEffectContext &Context, const FGameplayTagContainer *TargetTags,
                                                    TConstArrayView<FMythicStatusProc> Procs) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ActionIntents);
    if (!Context.ActionSnapshot || !Context.ActionSnapshot->Source) return;
    const auto &Snapshot = *Context.ActionSnapshot;
    const auto &Source = *Snapshot.Source;
    FGameplayTagContainer Scratch;
    const auto &Tags = Source.GetEvaluationTags(Snapshot.Facets, Scratch);
    ResolveCapturedAttributes(Context, Procs, [&](const FMythicStat &Stat) {
        float Chance = 0.f;
        Source.EvaluateStat(Stat, Tags, TargetTags, Chance);
        return Chance;
    });
}
