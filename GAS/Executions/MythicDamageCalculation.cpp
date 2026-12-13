

#include "MythicDamageCalculation.h"
#include "AbilitySystemComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Mythic.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Settings/MythicCombatSettings.h"

struct FMythicDamageCalcStatics {
    FGameplayEffectAttributeCaptureDefinition CriticalHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyBurnOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyBleedOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyPoisonOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplySlowOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyFreezeOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyStunOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyWeakenOnHitChance;
    FGameplayEffectAttributeCaptureDefinition ApplyTerrifyOnHitChance;

    FMythicDamageCalcStatics() {
        CriticalHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(),
                                                                      EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyBurnOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyBurnOnHitChanceAttribute(),
                                                                         EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyBleedOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyBleedOnHitChanceAttribute(),
                                                                          EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyPoisonOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyPoisonOnHitChanceAttribute(),
                                                                           EGameplayEffectAttributeCaptureSource::Source, false);
        ApplySlowOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplySlowOnHitChanceAttribute(),
                                                                         EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyFreezeOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyFreezeOnHitChanceAttribute(),
                                                                           EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyStunOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyStunOnHitChanceAttribute(),
                                                                         EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyWeakenOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyWeakenOnHitChanceAttribute(),
                                                                           EGameplayEffectAttributeCaptureSource::Source, false);
        ApplyTerrifyOnHitChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetApplyTerrifyOnHitChanceAttribute(),
                                                                            EGameplayEffectAttributeCaptureSource::Source, false);
    }
};

static FMythicDamageCalcStatics &MythicDamageCalcStatics() {
    static FMythicDamageCalcStatics Statics;
    return Statics;
}

UMythicDamageCalculation::UMythicDamageCalculation() {
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().CriticalHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyBurnOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyBleedOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyPoisonOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplySlowOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyFreezeOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyStunOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyWeakenOnHitChance);
    RelevantAttributesToCapture.Add(MythicDamageCalcStatics().ApplyTerrifyOnHitChance);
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

    if (MythicContext->ActionSnapshot) {
        ResolveActionIntents(*MythicContext,nullptr); return;
    }
    const FGameplayTagContainer *SourceTags = Spec->CapturedSourceTags.GetAggregatedTags();

    FAggregatorEvaluateParameters EvaluateParameters;
    EvaluateParameters.SourceTags = SourceTags;
    EvaluateParameters.TargetTags = TargetTags;
    const auto CaptureMagnitude=[&](const FGameplayEffectAttributeCaptureDefinition& Capture,const FAggregatorEvaluateParameters& Evaluation,float& Out) {
        return ExecutionParams.AttemptCalculateCapturedAttributeMagnitude(Capture,Evaluation,Out);
    };

    float CriticalHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().CriticalHitChance, EvaluateParameters, CriticalHitChance);
    float ApplyBurnOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyBurnOnHitChance, EvaluateParameters, ApplyBurnOnHitChance);
    float ApplyBleedOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyBleedOnHitChance, EvaluateParameters, ApplyBleedOnHitChance);
    float ApplyPoisonOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyPoisonOnHitChance, EvaluateParameters, ApplyPoisonOnHitChance);
    float ApplySlowOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplySlowOnHitChance, EvaluateParameters, ApplySlowOnHitChance);
    float ApplyFreezeOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyFreezeOnHitChance, EvaluateParameters, ApplyFreezeOnHitChance);
    float ApplyStunOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyStunOnHitChance, EvaluateParameters, ApplyStunOnHitChance);
    float ApplyWeakenOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyWeakenOnHitChance, EvaluateParameters, ApplyWeakenOnHitChance);
    float ApplyTerrifyOnHitChance = 0.0f;
    CaptureMagnitude(MythicDamageCalcStatics().ApplyTerrifyOnHitChance, EvaluateParameters, ApplyTerrifyOnHitChance);

    /**
     * On-hit chances stack from gear, so they are bent toward certainty rather than clamped at it. Past the soft
     * cap each further point buys less than the last and the curve never reaches 1, which keeps stacking worth
     * something without ever removing the roll.
     */
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    using MythicCombat::ERollLane;
    // A calculation GE can run on its own before the recipient is known.
    if (!MythicContext->SourceRolls.IsValid()) {
        auto *Source = ExecutionParams.GetSourceAbilitySystemComponent();
        MythicContext->SourceRolls = MythicCombat::ReserveHit(Source ? Source->GetAvatarActor() : nullptr, nullptr);
    }
    const MythicCombat::FHitRolls Rolls(MythicContext->SourceRolls);
    const auto ProcRoll = [&](float Chance, ERollLane Lane) {
        return Chance > 0.0f && MythicCombat::RollSucceeds(MythicCombat::DiminishProbability(Chance, SoftCap), Rolls.Roll(Lane));
    };

    MythicContext->SetCalculatedCriticalHit(ProcRoll(CriticalHitChance, ERollLane::CriticalHit));
    MythicContext->SetCalculatedBurn(MythicContext->IsBurn() || ProcRoll(ApplyBurnOnHitChance, ERollLane::Burn));
    MythicContext->SetCalculatedBleed(MythicContext->IsBleed() || ProcRoll(ApplyBleedOnHitChance, ERollLane::Bleed));
    MythicContext->SetCalculatedPoison(MythicContext->IsPoison() || ProcRoll(ApplyPoisonOnHitChance, ERollLane::Poison));
    MythicContext->SetCalculatedSlow(MythicContext->IsSlow() || ProcRoll(ApplySlowOnHitChance, ERollLane::Slow));
    MythicContext->SetCalculatedFreeze(MythicContext->IsFreeze() || ProcRoll(ApplyFreezeOnHitChance, ERollLane::Freeze));
    MythicContext->SetCalculatedStun(MythicContext->IsStun() || ProcRoll(ApplyStunOnHitChance, ERollLane::Stun));
    MythicContext->SetCalculatedWeaken(MythicContext->IsWeaken() || ProcRoll(ApplyWeakenOnHitChance, ERollLane::Weaken));
    MythicContext->SetCalculatedTerrify(MythicContext->IsTerrify() || ProcRoll(ApplyTerrifyOnHitChance, ERollLane::Terrify));
}


void UMythicDamageCalculation::ResolveActionIntents(FMythicGameplayEffectContext& Context,const FGameplayTagContainer* TargetTags) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ActionIntents);
    if (!Context.ActionSnapshot || !Context.ActionSnapshot->Source) return;
    const auto &Snapshot = *Context.ActionSnapshot;
    const auto &Source = *Snapshot.Source;
    FGameplayTagContainer Scratch;
    const auto &Tags = Source.GetEvaluationTags(Snapshot.Facets, Scratch);
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    const auto &Defs = MythicDamageCalcStatics();
    const auto Roll = [&](int32 Index, const FGameplayEffectAttributeCaptureDefinition &Capture) {
        float Chance = 0.0f;
        Source.EvaluateStat(Capture.AttributeToCapture, Tags, TargetTags, Chance);
        return MythicCombat::RollSucceeds(MythicCombat::DiminishProbability(Chance, SoftCap), Snapshot.IntentRolls[Index]);
    };
    if (!Context.HasIntentOverride(0)) Context.SetCalculatedCriticalHit(Roll(0, Defs.CriticalHitChance));
    if (!Context.HasIntentOverride(1)) Context.SetCalculatedBurn(Roll(1, Defs.ApplyBurnOnHitChance));
    if (!Context.HasIntentOverride(2)) Context.SetCalculatedBleed(Roll(2, Defs.ApplyBleedOnHitChance));
    if (!Context.HasIntentOverride(3)) Context.SetCalculatedPoison(Roll(3, Defs.ApplyPoisonOnHitChance));
    if (!Context.HasIntentOverride(4)) Context.SetCalculatedSlow(Roll(4, Defs.ApplySlowOnHitChance));
    if (!Context.HasIntentOverride(5)) Context.SetCalculatedFreeze(Roll(5, Defs.ApplyFreezeOnHitChance));
    if (!Context.HasIntentOverride(6)) Context.SetCalculatedStun(Roll(6, Defs.ApplyStunOnHitChance));
    if (!Context.HasIntentOverride(7)) Context.SetCalculatedWeaken(Roll(7, Defs.ApplyWeakenOnHitChance));
    if (!Context.HasIntentOverride(8)) Context.SetCalculatedTerrify(Roll(8, Defs.ApplyTerrifyOnHitChance));
}
