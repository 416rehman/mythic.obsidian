

#include "MythicDamageApplication.h"
#include "MythicDamageCalculation.h"
#include "GAS/MythicStatContribution.h"
#include "AbilitySystemComponent.h"

#include "Mythic.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/MythicTags_AI.h"
#include "GameModes/MythicCheatManager.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/MythicTags_Inventory.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Curves/RealCurve.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Player/MythicPlayerController.h"
#include "GameFramework/Pawn.h"
#include "AbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/Executions/MythicDamageCompose.h"
#include "GAS/MythicWeatherCombatRules.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"

struct FMythicGameplayEffectContext;

float UMythicDamageApplication::ApplyChipFloor(float Damage, float MinChipDamage) {
    if (Damage <= 0.0f) {
        return 0.0f;
    }
    return FMath::Max(MinChipDamage, Damage);
}

float UMythicDamageApplication::ComputeBuildupPerProc(float BasePerProc, float SourceMultiplier) {
    return FMath::Max(0.0f, BasePerProc) * FMath::Max(0.0f, SourceMultiplier);
}

float UMythicDamageApplication::ApplySkillDamageBonus(float Damage, bool bIsSkillHit, float BonusSkillDamage) {
    return FMath::Max(0.0f, bIsSkillHit ? Damage * (1.0f + BonusSkillDamage) : Damage);
}

void UMythicDamageApplication::MarkDamageExecutionAborted(
    FGameplayEffectCustomExecutionOutput &OutExecutionOutput) {
    // The native application GE owns Damage.Hit. An execution that rejects the hit must opt out of the GE's
    // automatic cue dispatch, otherwise invulnerability, dodge, invalid data, and friendly fire still look landed.
    OutExecutionOutput.MarkGameplayCuesHandledManually();
}

bool UMythicDamageApplication::HandleResolvedDamageCuePolicy(
    const float ResolvedDamage,
    FGameplayEffectCustomExecutionOutput &OutExecutionOutput) {
    if (FMath::IsFinite(ResolvedDamage) && ResolvedDamage > 0.0f) {
        return false;
    }

    MarkDamageExecutionAborted(OutExecutionOutput);
    return true;
}

struct FDamageApplicationStatics {
    FGameplayEffectAttributeCaptureDefinition Power;
    FGameplayEffectAttributeCaptureDefinition DamagePerHit;
    FGameplayEffectAttributeCaptureDefinition CriticalHitDamage;
    FGameplayEffectAttributeCaptureDefinition BonusSkillDamage;
    FGameplayEffectAttributeCaptureDefinition BonusSwordDamage;
    FGameplayEffectAttributeCaptureDefinition BonusAxeDamage;
    FGameplayEffectAttributeCaptureDefinition BonusDaggerDamage;
    FGameplayEffectAttributeCaptureDefinition BonusSickleDamage;
    FGameplayEffectAttributeCaptureDefinition BonusSpearDamage;
    FGameplayEffectAttributeCaptureDefinition BonusHammerDamage;
    FGameplayEffectAttributeCaptureDefinition IncreasedDamageToEnemiesUnderStatusEffects;
    FGameplayEffectAttributeCaptureDefinition BonusDamageToSuperiorEnemies;
    FGameplayEffectAttributeCaptureDefinition OutgoingDamageMultiplier;
    FGameplayEffectAttributeCaptureDefinition StatusBuildupMultiplier;

    FGameplayEffectAttributeCaptureDefinition Armor;
    FGameplayEffectAttributeCaptureDefinition Shield;
    FGameplayEffectAttributeCaptureDefinition DecreasedDamageFromEnemiesUnderStatusEffects;
    FGameplayEffectAttributeCaptureDefinition DodgeChance;
    FGameplayEffectAttributeCaptureDefinition BurnResistance;
    FGameplayEffectAttributeCaptureDefinition BleedResistance;
    FGameplayEffectAttributeCaptureDefinition PoisonResistance;
    FGameplayEffectAttributeCaptureDefinition SlowResistance;
    FGameplayEffectAttributeCaptureDefinition FreezeResistance;
    FGameplayEffectAttributeCaptureDefinition StunResistance;
    FGameplayEffectAttributeCaptureDefinition WeakenResistance;
    FGameplayEffectAttributeCaptureDefinition TerrifyResistance;
    FGameplayEffectAttributeCaptureDefinition IncomingDamageMultiplier;

    FDamageApplicationStatics() {
        Power = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetPowerAttribute(), EGameplayEffectAttributeCaptureSource::Source,
                                                          false);
        DamagePerHit = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(),
                                                                 EGameplayEffectAttributeCaptureSource::Source, false);
        CriticalHitDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetCriticalHitDamageAttribute(),
                                                                      EGameplayEffectAttributeCaptureSource::Source, false);
        BonusSkillDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusSkillDamageAttribute(),
                                                                     EGameplayEffectAttributeCaptureSource::Source, false);
        BonusSwordDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusSwordDamageAttribute(),
                                                                     EGameplayEffectAttributeCaptureSource::Source, false);
        BonusAxeDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusAxeDamageAttribute(),
                                                                   EGameplayEffectAttributeCaptureSource::Source, false);
        BonusDaggerDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusDaggerDamageAttribute(),
                                                                      EGameplayEffectAttributeCaptureSource::Source, false);
        BonusSickleDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusSickleDamageAttribute(),
                                                                      EGameplayEffectAttributeCaptureSource::Source, false);
        BonusSpearDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusSpearDamageAttribute(),
                                                                     EGameplayEffectAttributeCaptureSource::Source, false);
        BonusHammerDamage = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusHammerDamageAttribute(),
                                                                      EGameplayEffectAttributeCaptureSource::Source, false);
        IncreasedDamageToEnemiesUnderStatusEffects = FGameplayEffectAttributeCaptureDefinition(
            UMythicAttributeSet_Offense::GetIncreasedDamageToEnemiesUnderStatusEffectsAttribute(), EGameplayEffectAttributeCaptureSource::Source, false);
        BonusDamageToSuperiorEnemies = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetBonusDamageToSuperiorEnemiesAttribute(),
                                                                                 EGameplayEffectAttributeCaptureSource::Source, false);
        OutgoingDamageMultiplier = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(),
                                                                             EGameplayEffectAttributeCaptureSource::Source, false);
        StatusBuildupMultiplier = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Offense::GetStatusBuildupMultiplierAttribute(),
                                                                                    EGameplayEffectAttributeCaptureSource::Source, false);

        Armor = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetArmorAttribute(), EGameplayEffectAttributeCaptureSource::Target,
                                                          false);
        Shield = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetShieldAttribute(), EGameplayEffectAttributeCaptureSource::Target,
                                                           false);
        DecreasedDamageFromEnemiesUnderStatusEffects = FGameplayEffectAttributeCaptureDefinition(
            UMythicAttributeSet_Defense::GetDecreasedDamageFromEnemiesUnderStatusEffectsAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);
        DodgeChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(),
                                                                EGameplayEffectAttributeCaptureSource::Target, false);
        BurnResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetBurnResistanceAttribute(),
                                                                   EGameplayEffectAttributeCaptureSource::Target, false);
        BleedResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetBleedResistanceAttribute(),
                                                                    EGameplayEffectAttributeCaptureSource::Target, false);
        PoisonResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetPoisonResistanceAttribute(),
                                                                     EGameplayEffectAttributeCaptureSource::Target, false);
        SlowResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetSlowResistanceAttribute(),
                                                                   EGameplayEffectAttributeCaptureSource::Target, false);
        FreezeResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetFreezeResistanceAttribute(),
                                                                     EGameplayEffectAttributeCaptureSource::Target, false);
        StunResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetStunResistanceAttribute(),
                                                                   EGameplayEffectAttributeCaptureSource::Target, false);
        WeakenResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetWeakenResistanceAttribute(),
                                                                     EGameplayEffectAttributeCaptureSource::Target, false);
        TerrifyResistance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetTerrifyResistanceAttribute(),
                                                                      EGameplayEffectAttributeCaptureSource::Target, false);
        IncomingDamageMultiplier = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(),
                                                                             EGameplayEffectAttributeCaptureSource::Target, false);
    }
};

static FDamageApplicationStatics &MythicDamageApplicationStatics() {
    static FDamageApplicationStatics Statics;
    return Statics;
}

UMythicDamageApplication::UMythicDamageApplication() {
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().Power);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().DamagePerHit);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().CriticalHitDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusSkillDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusSwordDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusAxeDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusDaggerDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusSickleDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusSpearDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusHammerDamage);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().IncreasedDamageToEnemiesUnderStatusEffects);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BonusDamageToSuperiorEnemies);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().OutgoingDamageMultiplier);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().StatusBuildupMultiplier);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().Armor);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().Shield);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().DecreasedDamageFromEnemiesUnderStatusEffects);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().DodgeChance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BurnResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().BleedResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().PoisonResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().SlowResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().FreezeResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().StunResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().WeakenResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().TerrifyResistance);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().IncomingDamageMultiplier);

    if (const UMythicCombatSettings *CombatSettings = GetDefault<UMythicCombatSettings>()) {
        auto AddComposeCaptures = [this](const TArray<FGameplayAttribute> &Attrs,
                                         TArray<FGameplayEffectAttributeCaptureDefinition> &OutDefs) {
            for (const FGameplayAttribute &Attr : Attrs) {
                if (Attr.IsValid()) {
                    FGameplayEffectAttributeCaptureDefinition Def(Attr, EGameplayEffectAttributeCaptureSource::Source, false);
                    OutDefs.Add(Def);
                    RelevantAttributesToCapture.Add(Def);
                }
            }
        };
        AddComposeCaptures(CombatSettings->DamageCompose.IncreasedBucketAttributes, IncreasedComposeCaptures);
        AddComposeCaptures(CombatSettings->DamageCompose.MoreBucketAttributes, MoreComposeCaptures);
    }
}

bool UMythicDamageApplication::IsSourceAttribute(const FGameplayAttribute& Attribute) const {
    return RelevantAttributesToCapture.ContainsByPredicate([&](const auto& Capture) { return Capture.AttributeSource==EGameplayEffectAttributeCaptureSource::Source && Capture.AttributeToCapture==Attribute; });
}

void UMythicDamageApplication::CaptureActionAttributes(const UAbilitySystemComponent* ASC,FMythicAbilityActionSource& Out) const {
    if (!ASC) return;
    Out.RetainEffectDefinitions(ASC);
    for (const auto& Capture:RelevantAttributesToCapture) {
        if (Capture.AttributeSource!=EGameplayEffectAttributeCaptureSource::Source || Out.Stats.Contains(Capture.AttributeToCapture)) continue;
        const float Value=ASC->HasAttributeSetForAttribute(Capture.AttributeToCapture) ? ASC->GetNumericAttribute(Capture.AttributeToCapture) : 0;
        Out.Stats.Add(Capture.AttributeToCapture,FMath::IsFinite(Value) ? Value : 0);
        if (ASC->HasAttributeSetForAttribute(Capture.AttributeToCapture)) {
            FGameplayEffectAttributeCaptureSpec Sealed(FGameplayEffectAttributeCaptureDefinition(Capture.AttributeToCapture,EGameplayEffectAttributeCaptureSource::Source,true));
            const_cast<UAbilitySystemComponent*>(ASC)->CaptureAttributeForGameplayEffect(Sealed);
            Out.Captures.Add(Capture.AttributeToCapture,Sealed);
        }
    }
}

void UMythicDamageApplication::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &ExecutionParams,
                                                      FGameplayEffectCustomExecutionOutput &OutExecutionOutput) const {
    Super::Execute_Implementation(ExecutionParams, OutExecutionOutput);
    UE_LOG(Myth, Verbose, TEXT("DamageApplication:: Applying damage"));

    FGameplayEffectSpec *Spec = ExecutionParams.GetOwningSpecForPreExecuteMod();
    if (!Spec) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error, TEXT("DamageApplication:: missing owning effect spec - aborting damage execution"));
        return;
    }

    FMythicGameplayEffectContext *MythicContext =
        FMythicGameplayEffectContext::ExtractEffectContext(Spec->GetContext());
    if (!MythicContext) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error, TEXT("DamageApplication:: non-Mythic/empty effect context - aborting damage execution"));
        return;
    }

    if (MythicContext->ActionSnapshot && (!MythicContext->ActionSnapshot->Source || !FMath::IsFinite(MythicContext->ActionShare) || MythicContext->ActionShare<=0 || MythicContext->ActionShare>1)) {
        MarkDamageExecutionAborted(OutExecutionOutput); return;
    }
    auto SourceASC = ExecutionParams.GetSourceAbilitySystemComponent();
    auto TargetASC = ExecutionParams.GetTargetAbilitySystemComponent();
    if (!SourceASC || !TargetASC) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error, TEXT("DamageApplication:: missing source or target ASC - aborting damage execution"));
        return;
    }

    if (!UMythicCombatRelationshipLibrary::CanHarm(SourceASC->GetAvatarActor(), TargetASC->GetAvatarActor())) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Log, TEXT("DamageApplication:: session rules refuse this source/target pair - hit negated"));
        return;
    }

    FGameplayTagContainer ActionEvaluationTags;
    const FGameplayTagContainer* SourceStateTags=Spec->CapturedSourceTags.GetAggregatedTags();
    if (MythicContext->ActionSnapshot && MythicContext->ActionSnapshot->Source) {
        SourceStateTags=&MythicContext->ActionSnapshot->Source->StateTags;
        ActionEvaluationTags=*SourceStateTags;
        ActionEvaluationTags.AppendTags(MythicContext->ActionFacets);
        ActionEvaluationTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    }
    const FGameplayTagContainer *SourceTags = MythicContext->ActionSnapshot ? &ActionEvaluationTags : SourceStateTags;
    const FGameplayTagContainer *TargetTags = Spec->CapturedTargetTags.GetAggregatedTags();
    if (MythicContext->ActionSnapshot) UMythicDamageCalculation::ResolveActionIntents(*MythicContext,TargetTags);

    FAggregatorEvaluateParameters EvaluateParameters;
    EvaluateParameters.SourceTags = SourceTags;
    EvaluateParameters.TargetTags = TargetTags;
    // Authoritative source attributes are sealed once at commit; defenses still evaluate on the recipient.
    const auto CaptureMagnitude=[&](const FGameplayEffectAttributeCaptureDefinition& Capture,const FAggregatorEvaluateParameters& Evaluation,float& Out) {
        if (MythicContext->ActionSnapshot && MythicContext->ActionSnapshot->Source
            && Capture.AttributeSource==EGameplayEffectAttributeCaptureSource::Source) {
            const auto& Source=*MythicContext->ActionSnapshot->Source;
            const auto& Tags=Evaluation.SourceTags ? *Evaluation.SourceTags : Source.StateTags;
            return Source.EvaluateStat(Capture.AttributeToCapture,Tags,Evaluation.TargetTags,Out);
        }
        return ExecutionParams.AttemptCalculateCapturedAttributeMagnitude(Capture,Evaluation,Out);
    };

    const UWorld *World = TargetASC ? TargetASC->GetWorld() : nullptr;
    const AMythicGameState *GS = World ? World->GetGameState<AMythicGameState>() : nullptr;
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();

    float Power = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().Power, EvaluateParameters, Power);
    float DmgPerHit = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().DamagePerHit, EvaluateParameters, DmgPerHit);
    float CriticalHitDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().CriticalHitDamage, EvaluateParameters, CriticalHitDamage);
    float BonusSkillDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusSkillDamage, EvaluateParameters, BonusSkillDamage);
    float BonusSwordDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusSwordDamage, EvaluateParameters, BonusSwordDamage);
    float BonusAxeDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusAxeDamage, EvaluateParameters, BonusAxeDamage);
    float BonusDaggerDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusDaggerDamage, EvaluateParameters, BonusDaggerDamage);
    float BonusSickleDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusSickleDamage, EvaluateParameters, BonusSickleDamage);
    float BonusSpearDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusSpearDamage, EvaluateParameters, BonusSpearDamage);
    float BonusHammerDamage = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusHammerDamage, EvaluateParameters, BonusHammerDamage);
    float IncreasedDamageToEnemiesUnderStatusEffects = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().IncreasedDamageToEnemiesUnderStatusEffects, EvaluateParameters,
                                                               IncreasedDamageToEnemiesUnderStatusEffects);
    float BonusDamageToSuperiorEnemies = 0.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().BonusDamageToSuperiorEnemies, EvaluateParameters,
                                                               BonusDamageToSuperiorEnemies);
    float OutgoingDamageMultiplier = 1.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().OutgoingDamageMultiplier, EvaluateParameters,
                                                               OutgoingDamageMultiplier);
    OutgoingDamageMultiplier = FMath::Max(0.0f, OutgoingDamageMultiplier);

    float IncomingDamageMultiplier = 1.0f;
    CaptureMagnitude(MythicDamageApplicationStatics().IncomingDamageMultiplier, EvaluateParameters,
                                                               IncomingDamageMultiplier);
    IncomingDamageMultiplier = FMath::Max(0.0f, IncomingDamageMultiplier);

    /**
     * Primary stats contribute an additive, diminished FRACTION of the weapon roll - not a bare multiplier.
     *
     * It used to be FMath::Max(1.0f, Power) * Roll. Weapon damage rises with item level and Power rises with
     * character level, so multiplying them made damage grow quadratically: twice the level with twice the weapon
     * dealt four times the damage. No tuning pass fixes a quadratic. The Max(1.0f, ...) also flattened every
     * Power value from 0 to 1 into the same output, so early investment did nothing and any debuff below 1 was
     * silently inert.
     *
     * Power is the currently authored source, but the projection reads the contribution rows rather than hardcoding
     * that assumption. The coefficient is not a literal here, and it passes the same diminishing curve as every
     * other stacked stat.
    */
    float FinalDamage=0;
    if (MythicContext->ActionSnapshot) {
        FinalDamage=MythicContext->ActionSnapshot->RolledDamage;
        if (MythicContext->ActionSnapshot->bScaleWithPrimaryStats) {
            const auto& Source=*MythicContext->ActionSnapshot->Source;
            FinalDamage=FMythicStatContributionRules::ApplyToBase(Settings->StatContributions.Contributions,
                UMythicAttributeSet_Offense::GetDamagePerHitAttribute(),FinalDamage,[&](const FGameplayAttribute& Attribute) {
                    float Value=0; Source.EvaluateStat(Attribute,*SourceTags,TargetTags,Value); return Value;
                });
        }
        FinalDamage*=MythicContext->ActionShare;
    } else {
    FMythicWeaponDamageProjection WeaponDamage;
    FGameplayTagContainer AttackSourceTags;
    const UAttackFragment *ExactAttackSource = Cast<UAttackFragment>(
        Spec->GetEffectContext().GetSourceObject());
    const FGameplayTagContainer DynamicWeaponTags =
        Spec->GetDynamicAssetTags().Filter(
            FGameplayTagContainer(ITEMIZATION_TYPE_EQUIPMENT_WEAPON));
    bool bAttackSourceInvalid = false;
    if (ExactAttackSource) {
        switch (UMythicWeaponAttackAbility::ResolveAttackSourceDomain(
            ExactAttackSource)) {
        case EMythicAttackSourceDomain::Weapon:
            bAttackSourceInvalid =
                !MythicCombat::ResolveWeaponTypeTags(
                    ExactAttackSource, AttackSourceTags)
                || DynamicWeaponTags != AttackSourceTags;
            break;
        case EMythicAttackSourceDomain::HarvestTool:
            bAttackSourceInvalid = !DynamicWeaponTags.IsEmpty();
            break;
        case EMythicAttackSourceDomain::Invalid:
        default:
            bAttackSourceInvalid = true;
            break;
        }
    }
    else {
        // Skill/status/environment sources legitimately have no AttackFragment. A weapon-tagged spec without its
        // exact fragment provenance is corrupt; never reconstruct identity from the owner's aggregated tags.
        bAttackSourceInvalid = !DynamicWeaponTags.IsEmpty();
    }
    if (bAttackSourceInvalid) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error,
               TEXT("DamageApplication:: attack source fragment and sealed dynamic weapon-class tags disagree"));
        return;
    }
    if (!MythicCombat::ResolveWeaponDamageProjection(
            DmgPerHit,
            AttackSourceTags,
            [SourceASC, Power, BonusSwordDamage, BonusAxeDamage,
             BonusDaggerDamage, BonusSickleDamage, BonusSpearDamage,
             BonusHammerDamage](const FGameplayAttribute &Attribute) -> float {
                // Power remains a captured magnitude so source/target tag evaluation is identical to the rest of
                // this execution. Any future data-authored source feeding weapon damage is read from the same live
                // source ASC instead of requiring a second hardcoded formula in combat and every presentation path.
                if (Attribute == UMythicAttributeSet_Offense::GetPowerAttribute()) {
                    return Power;
                }
                if (Attribute == UMythicAttributeSet_Offense::GetBonusSwordDamageAttribute()) {
                    return BonusSwordDamage;
                }
                if (Attribute == UMythicAttributeSet_Offense::GetBonusAxeDamageAttribute()) {
                    return BonusAxeDamage;
                }
                if (Attribute == UMythicAttributeSet_Offense::GetBonusDaggerDamageAttribute()) {
                    return BonusDaggerDamage;
                }
                if (Attribute == UMythicAttributeSet_Offense::GetBonusSickleDamageAttribute()) {
                    return BonusSickleDamage;
                }
                if (Attribute == UMythicAttributeSet_Offense::GetBonusSpearDamageAttribute()) {
                    return BonusSpearDamage;
                }
                if (Attribute == UMythicAttributeSet_Offense::GetBonusHammerDamageAttribute()) {
                    return BonusHammerDamage;
                }
                return SourceASC && Attribute.IsValid()
                    && SourceASC->HasAttributeSetForAttribute(Attribute)
                    ? SourceASC->GetNumericAttribute(Attribute) : 0.0f;
            },
            WeaponDamage)) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error,
               TEXT("DamageApplication:: invalid DamagePerHit, primary-stat contribution, or weapon damage range configuration"));
        return;
    }
    FinalDamage = FMath::FRandRange(
        WeaponDamage.EffectiveMinimumDamage,
        WeaponDamage.EffectiveMaximumDamage);
    UE_LOG(Myth, Verbose,
           TEXT("DamageApplication:: Damage %f from effective range (%f - %f, expected %f); base (%f - %f), Power %f, primary +%.1f%%, weapon class %s x%.3f"),
           FinalDamage,
           WeaponDamage.EffectiveMinimumDamage,
           WeaponDamage.EffectiveMaximumDamage,
           WeaponDamage.EffectiveAverageDamage,
           WeaponDamage.BaseMinimumDamage,
           WeaponDamage.BaseMaximumDamage,
           Power,
           WeaponDamage.PrimaryStatBonusFraction * 100.0f,
           *WeaponDamage.WeaponClassTag.ToString(),
           WeaponDamage.WeaponClassBonusMultiplier);
    }
    // Every damage-affecting fraction below is a stacked 0.0-based bonus, so each rides its authored diminishing
    // curve before it multiplies. A stat with no curve passes through unchanged, so this is a no-op until one is
    // authored - the curves in UMythicCombatSettings::StatDiminishing are the brake, not this call.
    auto CurveBonus = [Settings](const FGameplayAttribute &Attribute, float RawBonus) {
        return FMythicStatDiminishingRules::ApplyToBonus(Settings->StatDiminishing, Attribute, RawBonus);
    };

    if (MythicContext->IsCriticalHit()) {
        FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(UMythicAttributeSet_Offense::GetCriticalHitDamageAttribute(), CriticalHitDamage));
        UE_LOG(Myth, Verbose, TEXT("DamageApplication:: Critical hit! Damage increased by %f Percent"), CriticalHitDamage * 100.0f);
    }

    // A rune's one-shot multiplier is a MORE multiplier outside the compose buckets: no diminishing curve and no
    // More stack cap, or "the next hit deals 500% more" quietly becomes less.
    const float BonusDamageMultiplier = MythicContext->GetBonusDamageMultiplier();
    if (BonusDamageMultiplier != 1.0f) {
        FinalDamage = FMath::Max(0.0f, FinalDamage * BonusDamageMultiplier);
        UE_LOG(Myth, Verbose, TEXT("DamageApplication:: bonus hit multiplier x%.3f -> %f"), BonusDamageMultiplier, FinalDamage);
    }

    FinalDamage = FMath::Max(0.0f, FinalDamage * OutgoingDamageMultiplier * IncomingDamageMultiplier);

    {
        float StatusMult = 1.0f;
        if (SourceTags) {
            if (SourceStateTags->HasTag(GAS_BUFF_RAGE)) { StatusMult *= (1.0f + Settings->RageDamageBonus); }
            if (SourceStateTags->HasTag(GAS_DEBUFF_WEAKENED)) { StatusMult *= MythicContext->ActionSnapshot ? MythicContext->ActionSnapshot->Source->ControlDamageMultiplier : UMythicStatusRegistry::GetControlReductionMultiplier(SourceASC, GAS_DEBUFF_WEAKENED, Settings->WeakenedDamagePenalty); }
        }
        if (TargetTags) {
            if (TargetTags->HasTag(GAS_DEBUFF_TERRIFIED)) { StatusMult *= UMythicStatusRegistry::GetControlBonusMultiplier(TargetASC, GAS_DEBUFF_TERRIFIED, Settings->TerrifiedDamageBonus); }
            if (TargetTags->HasTag(GAS_BUFF_FORTIFY)) { StatusMult *= FMath::Max(0.0f, 1.0f - Settings->FortifyDamageReduction); }
        }
        FinalDamage = FMath::Max(0.0f, FinalDamage * StatusMult);
    }

    static const FGameplayTag DebuffParent = GAS_DEBUFF;

    if (TargetTags && IncreasedDamageToEnemiesUnderStatusEffects != 0.0f && DebuffParent.IsValid() && TargetTags->HasTag(DebuffParent)) {
        FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(UMythicAttributeSet_Offense::GetIncreasedDamageToEnemiesUnderStatusEffectsAttribute(),
                                                                IncreasedDamageToEnemiesUnderStatusEffects));
    }

    if (SourceStateTags && DebuffParent.IsValid() && SourceStateTags->HasTag(DebuffParent)) {
        float DecreasedDamageFromEnemiesUnderStatusEffects = 0.0f;
        CaptureMagnitude(MythicDamageApplicationStatics().DecreasedDamageFromEnemiesUnderStatusEffects,
                                                                   EvaluateParameters, DecreasedDamageFromEnemiesUnderStatusEffects);
        if (DecreasedDamageFromEnemiesUnderStatusEffects > 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * FMath::Max(0.0f, 1.0f - DecreasedDamageFromEnemiesUnderStatusEffects));
        }
    }

    if (SourceTags && BonusSkillDamage != 0.0f) {
        const bool bIsSkillHit = SourceTags->HasTag(GAS_ABILITY_TYPE_SKILL);
        // Curve the raw bonus, then hand the bent fraction to the (1+x) skill helper so stacked skill damage bends
        // like every other stacked stat while ApplySkillDamageBonus keeps its own tested contract.
        const float CurvedSkillBonus = CurveBonus(UMythicAttributeSet_Offense::GetBonusSkillDamageAttribute(), BonusSkillDamage) - 1.0f;
        FinalDamage = ApplySkillDamageBonus(FinalDamage, bIsSkillHit, CurvedSkillBonus);
    }

    FGameplayTag SuperiorRoot = AI_TIER_SUPERIOR;
    bool bIsSuperior = false;
    if (TargetTags) {
        for (const FGameplayTag& Tag : *TargetTags) {
            if ((SuperiorRoot.IsValid() && Tag.MatchesTag(SuperiorRoot)) ||
                Tag.MatchesTag(AI_TIER_ELITE) ||
                Tag.MatchesTag(AI_TIER_CHAMPION) ||
                Tag.MatchesTag(AI_TIER_BOSS)) {
                bIsSuperior = true;
                break;
            }
        }
    }
    if (bIsSuperior && BonusDamageToSuperiorEnemies != 0.0f) {
        FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(UMythicAttributeSet_Offense::GetBonusDamageToSuperiorEnemiesAttribute(),
                                                                BonusDamageToSuperiorEnemies));
    }

    if (const UMythicCombatSettings *CombatSettings = GetDefault<UMythicCombatSettings>()) {
        const FMythicDamageComposeConfig &ComposeCfg = CombatSettings->DamageCompose;
        if (ComposeCfg.IsConfigured()) {
            float SumIncreased = 0.0f;
            for (const FGameplayEffectAttributeCaptureDefinition &Def : IncreasedComposeCaptures) {
                float Value = 0.0f;
                CaptureMagnitude(Def, EvaluateParameters, Value);
                SumIncreased += Value;
            }
            TArray<float, TInlineAllocator<8>> MoreMultipliers;
            for (const FGameplayEffectAttributeCaptureDefinition &Def : MoreComposeCaptures) {
                float Value = 0.0f;
                CaptureMagnitude(Def, EvaluateParameters, Value);
                MoreMultipliers.Add(Value);
            }
            FinalDamage = FMath::Max(0.0f, FMythicDamageComposer::ComposeDamage(FinalDamage, SumIncreased, MoreMultipliers, ComposeCfg.MoreStackCap));
            UE_LOG(Myth, Log, TEXT("DamageApplication:: compose ΣIncreased=%.3f MoreCount=%d -> %f"), SumIncreased, MoreMultipliers.Num(), FinalDamage);
        }
    }

    FGameplayTag ResolvedWeatherTag;
    FGameplayTag WeatherBonusStatusTag;
    if (const UMythicCombatSettings *CombatSettings = GetDefault<UMythicCombatSettings>()) {
        const FMythicWeatherCombatConfig &WeatherCfg = CombatSettings->WeatherCombat;
        if (WeatherCfg.IsConfigured() && World) {
            if (const UGameInstance *GI = World->GetGameInstance()) {
                if (const UMythicEnvironmentSubsystem *Env = GI->GetSubsystem<UMythicEnvironmentSubsystem>()) {
                    if (Env->GetEnvironmentController() != nullptr) {
                        ResolvedWeatherTag = Env->GetWeather();
                    }
                }
            }
            if (ResolvedWeatherTag.IsValid()) {
                FGameplayTagContainer HitDamageTags;
                if (SourceTags) {
                    HitDamageTags.AppendTags(MythicContext->ActionSnapshot ? MythicContext->ActionFacets : *SourceTags);
                }
                if (MythicContext->IsBurn()) { HitDamageTags.AddTag(GAS_DEBUFF_BURNING); }
                if (MythicContext->IsBleed()) { HitDamageTags.AddTag(GAS_DEBUFF_BLEEDING); }
                if (MythicContext->IsPoison()) { HitDamageTags.AddTag(GAS_DEBUFF_POISONED); }
                if (MythicContext->IsFreeze()) { HitDamageTags.AddTag(GAS_DEBUFF_FROZEN); }
                if (MythicContext->IsStun()) { HitDamageTags.AddTag(GAS_DEBUFF_STUNNED); }
                if (MythicContext->IsSlow()) { HitDamageTags.AddTag(GAS_DEBUFF_SLOWED); }

                const float WeatherMult =
                    FMythicWeatherCombatRules::ResolveWeatherMultiplier(WeatherCfg.Mods, ResolvedWeatherTag, HitDamageTags);
                if (WeatherMult != 1.0f) {
                    FinalDamage = FMath::Max(0.0f, FinalDamage * WeatherMult);
                    UE_LOG(Myth, Log, TEXT("DamageApplication:: weather %s x%.2f -> %f"),
                           *ResolvedWeatherTag.ToString(), WeatherMult, FinalDamage);
                }
                WeatherBonusStatusTag =
                    FMythicWeatherCombatRules::ResolveWeatherStatusBonus(WeatherCfg.Mods, ResolvedWeatherTag, HitDamageTags);
            }
        }
    }

    UE_LOG(Myth, Verbose, TEXT("DamageApplication:: Pre-mitigation damage: %f"), FinalDamage);

    // Incoming/outgoing immunity and other authored multipliers are allowed to resolve the damage component to
    // zero while status intent continues through its own resistance/buildup path below. Suppress only the native
    // application GE's automatic Damage.Hit cue; otherwise an intentional zero-damage proc still looks like a
    // landed weapon hit. Non-finite combat math fails the entire execution closed.
    const bool bDamageNullified =
        HandleResolvedDamageCuePolicy(FinalDamage, OutExecutionOutput);
    if (!FMath::IsFinite(FinalDamage)) {
        UE_LOG(Myth, Error,
               TEXT("DamageApplication:: non-finite composed damage - aborting damage and status execution"));
        return;
    }

    auto &Statics = MythicDamageApplicationStatics();

    if (TargetTags && TargetTags->HasTag(GAS_BUFF_INVINCIBLE)) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Log, TEXT("DamageApplication:: Target INVINCIBLE - hit negated"));
        return;
    }

    MythicContext->ResolvedDamage.bAccepted=true;
    MythicContext->ResolvedDamage.Attempted=FinalDamage;
    float DodgeChance = 0.0f;
    CaptureMagnitude(Statics.DodgeChance, EvaluateParameters, DodgeChance);
    DodgeChance = MythicCombat::ClampProbability(DodgeChance, Settings->MaxDodgeChance);
    if (MythicCombat::RollSucceeds(DodgeChance, FMath::FRand())) {
        MythicContext->SetDodged(true);
        MythicContext->ResolvedDamage.bDodged=true;
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Log, TEXT("DamageApplication:: Attack DODGED (chance %.2f)"), DodgeChance);
        if (const APawn *VictimPawn = TargetASC ? Cast<APawn>(TargetASC->GetAvatarActor()) : nullptr) {
            if (AMythicPlayerController *PC = Cast<AMythicPlayerController>(VictimPawn->GetController())) {
                PC->ClientShowDodge();
            }
        }
        return;
    }

    // Plays here, not where the crit is rolled: everything above can still negate the hit, and a crit bang on a
    // dodged or nullified swing reads as a hit that landed.
    if (!bDamageNullified && MythicContext->IsCriticalHit()) {
        if (UMythicAbilitySystemComponent *SourceMythicASC = Cast<UMythicAbilitySystemComponent>(SourceASC)) {
            FGameplayCueParameters CueParams;
            if (const FHitResult *Hit = MythicContext->GetHitResult()) {
                CueParams.Location = Hit->ImpactPoint;
            }
            else if (const AActor *TargetActor = TargetASC ? TargetASC->GetAvatarActor() : nullptr) {
                CueParams.Location = TargetActor->GetActorLocation();
            }
            if (AActor *SourceActor = SourceASC->GetAvatarActor()) {
                CueParams.Instigator = SourceActor;
            }
            SourceMythicASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_Crit, CueParams);
        }
    }

    bool bAnyStatusResisted = false;
    auto GateStatus = [&](const FGameplayEffectAttributeCaptureDefinition &ResistDef, bool bSourceIntent) -> bool {
        if (!bSourceIntent) {
            return false;
        }
        float Resist = 0.0f;
        CaptureMagnitude(ResistDef, EvaluateParameters, Resist);
        // Total resistance would make the status structurally impossible - no proc lands and no buildup accrues -
        // so the authored ceiling keeps a stacked resist build very strong rather than absolutely immune.
        Resist = MythicCombat::ClampProbability(Resist, Settings->MaxStatusResistance);
        const float SurviveChance = FMath::Clamp(1.0f - Resist, 0.0f, 1.0f);
        const bool bSurvived = MythicCombat::RollSucceeds(SurviveChance, FMath::FRand());
        if (!bSurvived) {
            bAnyStatusResisted = true;
        }
        return bSurvived;
    };
    MythicContext->SetBleed(GateStatus(Statics.BleedResistance, MythicContext->IsBleed()));
    MythicContext->SetBurn(GateStatus(Statics.BurnResistance, MythicContext->IsBurn()));
    MythicContext->SetPoison(GateStatus(Statics.PoisonResistance, MythicContext->IsPoison()));
    MythicContext->SetSlow(GateStatus(Statics.SlowResistance, MythicContext->IsSlow()));
    MythicContext->SetFreeze(GateStatus(Statics.FreezeResistance, MythicContext->IsFreeze()));
    MythicContext->SetStun(GateStatus(Statics.StunResistance, MythicContext->IsStun()));
    MythicContext->SetWeaken(GateStatus(Statics.WeakenResistance, MythicContext->IsWeaken()));
    MythicContext->SetTerrify(GateStatus(Statics.TerrifyResistance, MythicContext->IsTerrify()));

    if (bAnyStatusResisted) {
        if (UMythicAbilitySystemComponent *TargetMythicASC = Cast<UMythicAbilitySystemComponent>(TargetASC)) {
            FGameplayCueParameters CueParams;
            if (const AActor *TargetActor = TargetASC->GetAvatarActor()) {
                CueParams.Location = TargetActor->GetActorLocation();
            }
            TargetMythicASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_Resisted, CueParams);
        }
    }


    float Armor = 0.0f;
    CaptureMagnitude(Statics.Armor, EvaluateParameters, Armor);
    Armor = FMath::Max(0.0f, Armor);
    float MitigationFraction = 0.0f;
    if (GS) {
        if (const FRealCurve *Curve = GS->ArmorMitigationCurveRowHandle.GetCurve(TEXT("DamageApplication.Armor"))) {
            MitigationFraction = FMath::Clamp(Curve->Eval(Armor), 0.0f, 0.85f);
        }
    }
    FinalDamage *= (1.0f - MitigationFraction);
    FinalDamage = ApplyChipFloor(FinalDamage, Settings->MinChipDamage * (MythicContext->ActionSnapshot ? MythicContext->ActionShare : 1.0f));

    float Shield = 0.0f;
    CaptureMagnitude(Statics.Shield, EvaluateParameters, Shield);
    Shield = FMath::Max(0.0f, Shield);
    float ToShield = FMath::Min(Shield, FinalDamage);
    float ToHealth = FinalDamage - ToShield;
#if UE_WITH_CHEAT_MANAGER
    if (FinalDamage > 0.0f && SourceASC->IsOwnerActorAuthoritative()) {
        const auto *Attacker = Cast<APawn>(SourceASC->GetAvatarActor());
        const auto *Player = Attacker ? Cast<APlayerController>(Attacker->GetController()) : nullptr;
        const auto *Cheats = Player && Player->GetPawn() == Attacker ? Cast<UMythicCheatManager>(Player->CheatManager) : nullptr;
        if (Cheats && Cheats->IsOneShotEnabled()) {
            const auto *Victim = Cast<AMythicNPCCharacter>(TargetASC->GetAvatarActor());
            if (Victim && Victim->HasAuthority() && !Victim->IsPlayerControlled()) {
                const float Health = TargetASC->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute());
                if (Health > 0.0f && FMath::IsFinite(Health) && FMath::IsFinite(Shield + Health)) {
                    ToShield = Shield;
                    ToHealth = FMath::Max(ToHealth, Health);
                    MythicContext->ResolvedDamage.Attempted = FMath::Max(MythicContext->ResolvedDamage.Attempted, ToShield + ToHealth);
                }
            }
        }
    }
#endif

    UE_LOG(Myth, Verbose, TEXT("DamageApplication:: ArmorMit=%.2f Armor=%.1f -> ToShield=%.1f ToHealth=%.1f"),
           MitigationFraction, Armor, ToShield, ToHealth);

    if (ToShield > 0.0f) {
        MythicContext->OwnedShieldAbsorption.Reset();
        if (auto* ShieldASC=Cast<UMythicAbilitySystemComponent>(ExecutionParams.GetTargetAbilitySystemComponent())) ShieldASC->BeginOwnedShieldDamage();
        OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(
            UMythicAttributeSet_Defense::GetShieldAttribute(), EGameplayModOp::Additive, -ToShield));
    }
    // Emitted even when the shield ate all of it. The life set's Damage branch owns the whole on-hit chain,
    // so skipping the modifier means a shielded target never aggros and no on-hit effect fires.
    if (FinalDamage > 0.0f) {
        MythicContext->SetShieldAbsorbed(ToShield);
        OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(
            UMythicAttributeSet_Life::GetDamageAttribute(), EGameplayModOp::Additive, ToHealth));
    }

    float BuildupMultiplier = 1.0f;
    CaptureMagnitude(Statics.StatusBuildupMultiplier, EvaluateParameters, BuildupMultiplier);
    const float StatusBuildupPerProc = ComputeBuildupPerProc(Settings->StatusBuildupPerProc, BuildupMultiplier) * (MythicContext->ActionSnapshot ? MythicContext->ActionShare : 1.0f);
    auto AddBuildup = [&](bool bProcSurvived, const FGameplayAttribute &BuildupAttr) {
        if (bProcSurvived) {
            OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(
                BuildupAttr, EGameplayModOp::Additive, StatusBuildupPerProc));
        }
    };
    AddBuildup(MythicContext->IsBurn(), UMythicAttributeSet_Defense::GetBurnBuildupAttribute());
    AddBuildup(MythicContext->IsBleed(), UMythicAttributeSet_Defense::GetBleedBuildupAttribute());
    AddBuildup(MythicContext->IsPoison(), UMythicAttributeSet_Defense::GetPoisonBuildupAttribute());
    AddBuildup(MythicContext->IsSlow(), UMythicAttributeSet_Defense::GetSlowBuildupAttribute());
    AddBuildup(MythicContext->IsFreeze(), UMythicAttributeSet_Defense::GetFreezeBuildupAttribute());
    AddBuildup(MythicContext->IsStun(), UMythicAttributeSet_Defense::GetStunBuildupAttribute());
    AddBuildup(MythicContext->IsWeaken(), UMythicAttributeSet_Defense::GetWeakenBuildupAttribute());
    AddBuildup(MythicContext->IsTerrify(), UMythicAttributeSet_Defense::GetTerrifyBuildupAttribute());

    if (WeatherBonusStatusTag.IsValid()) {
        const FGameplayAttribute WeatherBuildupAttr =
            WeatherBonusStatusTag == GAS_DEBUFF_BURNING    ? UMythicAttributeSet_Defense::GetBurnBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_BLEEDING ? UMythicAttributeSet_Defense::GetBleedBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_POISONED ? UMythicAttributeSet_Defense::GetPoisonBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_SLOWED   ? UMythicAttributeSet_Defense::GetSlowBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_FROZEN   ? UMythicAttributeSet_Defense::GetFreezeBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_STUNNED  ? UMythicAttributeSet_Defense::GetStunBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_WEAKENED ? UMythicAttributeSet_Defense::GetWeakenBuildupAttribute()
            : WeatherBonusStatusTag == GAS_DEBUFF_TERRIFIED ? UMythicAttributeSet_Defense::GetTerrifyBuildupAttribute()
                                                           : FGameplayAttribute();
        if (WeatherBuildupAttr.IsValid()) {
            OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(
                WeatherBuildupAttr, EGameplayModOp::Additive, StatusBuildupPerProc));
            UE_LOG(Myth, Log, TEXT("DamageApplication:: weather bonus buildup %s (+%.0f)"),
                   *WeatherBonusStatusTag.ToString(), StatusBuildupPerProc);
        }
    }
}
