

#include "MythicDamageCalculation.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Mythic.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicTagComponent.h"
#include "Settings/MythicCombatSettings.h"

namespace {
const FGameplayEffectAttributeCaptureDefinition &CriticalCapture() {
    static const FGameplayEffectAttributeCaptureDefinition Capture(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(),
        EGameplayEffectAttributeCaptureSource::Source, false);
    return Capture;
}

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
void ResolveCapturedAttributes(FMythicGameplayEffectContext &Context, TConstArrayView<FMythicStatusProc> Procs,
                               ReadAttribute &&Read) {
    const auto &Key = Context.SourceRolls.IsValid() ? Context.SourceRolls : Context.HitRolls;
    UMythicDamageCalculation::ResolveIntentTags(Key, Procs, &Context.IntentOverrides, Context.HitIntents, Read);
}
}

bool UMythicDamageCalculation::ResolveIntentTags(const MythicCombat::FHitRollKey &Key, TConstArrayView<FMythicStatusProc> Procs,
        const FGameplayTagContainer *Overrides, FGameplayTagContainer &Intents,
        TFunctionRef<float(const FGameplayEffectAttributeCaptureDefinition &)> Read) {
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    return ResolveRolls(Key, Procs, SoftCap, [&](int32 Slot, auto Roll) {
        const FGameplayTag Type = Slot ? Procs[Slot - 1].Type : GAS_HIT_CRITICAL.GetTag();
        if (Overrides && Overrides->HasTagExact(Type)) return;
        if (Roll(Read(Slot ? Procs[Slot - 1].Chance : CriticalCapture()))) Intents.AddTag(Type);
        else if (Intents.HasTagExact(Type)) Intents.RemoveTag(Type);
    });
}

bool UMythicDamageCalculation::ResolveCapturedIntents(const MythicCombat::FHitRollKey &Key,
        TConstArrayView<FMythicStatusProc> Procs, TConstArrayView<float> Chances, float SoftCap, TArrayView<FMythicHitIntent> Results) {
    if (Chances.Num() != Procs.Num() + 1 || Results.Num() != Chances.Num()) return false;
    return ResolveRolls(Key, Procs, SoftCap, [&](int32 Slot, auto Roll) {
        auto &Intent = Results[Slot];
        if (!Intent.bOverridden) Intent.bEnabled = Roll(Chances[Slot]);
    });
}

UMythicDamageCalculation::UMythicDamageCalculation() {
    RelevantAttributesToCapture.Add(CriticalCapture());
    UMythicStatusRegistry::AppendCaptures(RelevantAttributesToCapture, EGameplayEffectAttributeCaptureSource::Source);
}

bool UMythicDamageCalculation::IsSourceAttribute(const FGameplayAttribute& Attribute) const {
    return RelevantAttributesToCapture.ContainsByPredicate([&](const auto& Capture) { return Capture.AttributeSource==EGameplayEffectAttributeCaptureSource::Source && Capture.AttributeToCapture==Attribute; });
}

void UMythicDamageCalculation::CaptureActionAttributes(const UAbilitySystemComponent* ASC,FMythicAbilityActionSource& Out) const {
    Out.CaptureSourceAttributes(ASC, RelevantAttributesToCapture);
}

bool UMythicDamageCalculation::CanResolveSourceDirectly(const UAbilitySystemComponent &Source,
                                                         const UGameplayEffect *Calculation) {
    // Authored effects, immunity queries and effect listeners need the ASC application lifecycle.
    const auto *WeaponCalculation = GetDefault<UMythicGE_WeaponDamageCalculation>();
    return Calculation == WeaponCalculation && WeaponCalculation->IsIntentOnly() && Source.IsOwnerActorAuthoritative()
        && Source.GameplayEffectApplicationQueries.IsEmpty() && !Source.OnGameplayEffectAppliedDelegateToSelf.IsBound()
        && !Source.OnGameplayEffectAppliedDelegateToTarget.IsBound();
}

bool UMythicDamageCalculation::TryResolveSource(UAbilitySystemComponent &Source,
                                                 const FGameplayEffectSpecHandle &Calculation) {
    if (!Calculation.IsValid() || !CanResolveSourceDirectly(Source, Calculation.Data->Def)) {
        return false;
    }
    FGameplayEffectSpec &Spec = *Calculation.Data;
    if (Spec.GetContext().GetInstigatorAbilitySystemComponent() != &Source || !Spec.DynamicGrantedTags.IsEmpty()
        || !Spec.CapturedTargetTags.GetSpecTags().IsEmpty()) {
        return false;
    }
    const auto &Execution = Spec.Def->Executions[0];
    FGameplayEffectCustomExecutionParameters Params(Spec, Execution.CalculationModifiers, &Source,
                                                     Execution.PassedInTags, Source.GetPredictionKeyForNewAction());
    ResolveIntents(Params, &UMythicTagComponent::Read(&Source));
    return true;
}

bool UMythicDamageCalculation::ResolveLiveSource(UAbilitySystemComponent &Source,
                                                 FMythicGameplayEffectContext &Context,
                                                 const FGameplayTagContainer &SpecSourceTags,
                                                 const UGameplayEffect *Calculation) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageCalculation);
    if (!CanResolveSourceDirectly(Source, Calculation)) {
        return false;
    }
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
    const auto Stats = UMythicAbilitySystemComponent::PlayerStats(Source);
    ResolveCapturedAttributes(Context, Procs, [&](const FGameplayEffectAttributeCaptureDefinition &Capture) {
        float Chance = 0.f;
        const auto &Key = Capture.AttributeToCapture;
        if (Stats) Stats->Read(Key, SourceTags, OwnedTags, Chance, Context.HitBases.Get());
        else Context.ReadSource(Source, Key, SourceTags, OwnedTags, Chance);
        return Chance;
    });
    return true;
}

void UMythicDamageCalculation::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &ExecutionParams,
                                                      FGameplayEffectCustomExecutionOutput &OutExecutionOutput) const {
    Super::Execute_Implementation(ExecutionParams, OutExecutionOutput);
    ResolveIntents(ExecutionParams, ExecutionParams.GetOwningSpec().CapturedTargetTags.GetAggregatedTags());
}

void UMythicDamageCalculation::ResolveIntents(const FGameplayEffectCustomExecutionParameters &ExecutionParams,
                                               const FGameplayTagContainer *TargetTags) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageCalculation);
    UE_LOG(Myth, Verbose, TEXT("Calculating damage"));

    auto Spec = ExecutionParams.GetOwningSpecForPreExecuteMod();
    FMythicGameplayEffectContext *MythicContext = FMythicGameplayEffectContext::ExtractEffectContext(Spec->GetContext());
    if (!MythicContext) {
        UE_LOG(Myth, Error, TEXT("DamageCalculation:: non-Mythic/empty effect context - aborting"));
        return;
    }

    auto *Source = ExecutionParams.GetSourceAbilitySystemComponent();
    const auto Procs = UMythicStatusRegistry::OnHitFor(Source);
    if (MythicContext->ActionSnapshot) {
        ResolveActionIntents(*MythicContext, nullptr, Procs);
        return;
    }
    if (!MythicContext->SourceRolls.IsValid()) {
        MythicContext->SourceRolls = MythicCombat::ReserveHit(Source ? Source->GetAvatarActor() : nullptr, nullptr);
    }
    FAggregatorEvaluateParameters Evaluation;
    Evaluation.SourceTags = Spec->CapturedSourceTags.GetAggregatedTags();
    Evaluation.TargetTags = TargetTags;
    ResolveCapturedAttributes(*MythicContext, Procs, [&](const auto &Capture) {
        float Chance = 0.f;
        MythicContext->Evaluate(ExecutionParams, Capture, Evaluation, Chance);
        return Chance;
    });
}

void UMythicDamageCalculation::ResolveActionIntents(FMythicGameplayEffectContext &Context, const FGameplayTagContainer *TargetTags,
                                                    TConstArrayView<FMythicStatusProc> Procs) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ActionIntents);
    if (!Context.ActionSnapshot || !Context.ActionSnapshot->Source) return;
    const auto &Snapshot = *Context.ActionSnapshot;
    const auto &Source = *Snapshot.Source;
    FGameplayTagContainer Scratch;
    const auto &Tags = Source.GetEvaluationTags(Snapshot.Facets, Scratch);
    ResolveCapturedAttributes(Context, Procs, [&](const auto &Capture) {
        float Chance = 0.f;
        Source.EvaluateStat(Capture.AttributeToCapture, Tags, TargetTags, Chance);
        return Chance;
    });
}
