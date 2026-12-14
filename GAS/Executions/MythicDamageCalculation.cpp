

#include "MythicDamageCalculation.h"
#include "AbilitySystemComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Mythic.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Settings/MythicCombatSettings.h"

namespace {
const FGameplayEffectAttributeCaptureDefinition &CriticalCapture() {
    static const FGameplayEffectAttributeCaptureDefinition Capture(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(),
        EGameplayEffectAttributeCaptureSource::Source, false);
    return Capture;
}

template <typename ReadChance>
void ResolveRolls(FMythicGameplayEffectContext &Context, TConstArrayView<FMythicStatusProc> Procs, ReadChance &&Read) {
    const auto &Key = Context.SourceRolls.IsValid() ? Context.SourceRolls : Context.HitRolls;
    if (!Key.IsValid()) return;
    const MythicCombat::FHitRolls Rolls(Key);
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    using MythicCombat::ERollLane;
    const auto Resolve = [&](FGameplayTag Type, const FGameplayEffectAttributeCaptureDefinition &Capture,
                             const MythicCombat::FHitRolls &Stream, ERollLane Lane) {
        if (Context.IntentOverrides.HasTagExact(Type)) return;
        const float Chance = Read(Capture);
        const bool bProc = Chance > 0.f && MythicCombat::RollSucceeds(
            MythicCombat::DiminishProbability(Chance, SoftCap), Stream.Roll(Lane));
        if (bProc || Context.HasIntent(Type)) Context.SetCalculatedIntent(Type, bProc);
    };
    Resolve(GAS_HIT_CRITICAL, CriticalCapture(), Rolls, ERollLane::CriticalHit);
    for (const auto &Proc : Procs) {
        Resolve(Proc.Type, Proc.Chance, Rolls.Branch(Proc.RollId), ERollLane::StatusProc);
    }
}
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
    ResolveIntents(Params, &Source.GetOwnedGameplayTags());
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

    const FGameplayTagContainer &OwnedTags = Source.GetOwnedGameplayTags();
    FGameplayTagContainer CombinedSourceTags;
    FAggregatorEvaluateParameters Evaluation;
    if (SpecSourceTags.IsEmpty()) {
        Evaluation.SourceTags = &OwnedTags;
    }
    else {
        CombinedSourceTags = OwnedTags;
        CombinedSourceTags.AppendTags(SpecSourceTags);
        Evaluation.SourceTags = &CombinedSourceTags;
    }
    Evaluation.TargetTags = &OwnedTags;

    const auto Procs = UMythicStatusRegistry::OnHitFor(&Source);
    ResolveRolls(Context, Procs, [&](const FGameplayEffectAttributeCaptureDefinition &Capture) {
        if (!Capture.AttributeToCapture.IsValid() || !Source.HasAttributeSetForAttribute(Capture.AttributeToCapture)) {
            return 0.0f;
        }
        FGameplayEffectAttributeCaptureSpec CaptureSpec(Capture);
        Source.CaptureAttributeForGameplayEffect(CaptureSpec);
        float Chance = 0.0f;
        CaptureSpec.AttemptCalculateAttributeMagnitude(Evaluation, Chance);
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
    ResolveRolls(*MythicContext, Procs, [&](const auto &Capture) {
        float Chance = 0.f;
        ExecutionParams.AttemptCalculateCapturedAttributeMagnitude(Capture, Evaluation, Chance);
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
    ResolveRolls(Context, Procs, [&](const auto &Capture) {
        float Chance = 0.f;
        Source.EvaluateStat(Capture.AttributeToCapture, Tags, TargetTags, Chance);
        return Chance;
    });
}
