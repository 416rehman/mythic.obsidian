

#include "MythicDamageApplication.h"
#include "MythicDamageCalculation.h"
#include "GAS/MythicStatContribution.h"
#include "AbilitySystemComponent.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Mythic.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/MythicTags_AI.h"
#include "GameModes/MythicCheatManager.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Curves/RealCurve.h"
#include "Engine/World.h"
#include "Player/MythicPlayerController.h"
#include "GameFramework/Pawn.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/Executions/MythicDamageCompose.h"
#include "GAS/MythicWeatherCombatRules.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"

TRACE_DECLARE_INT_COUNTER(MythicCombatAccepted, TEXT("Mythic/Combat/Accepted"));
TRACE_DECLARE_INT_COUNTER(MythicCombatRefused, TEXT("Mythic/Combat/Refused"));
TRACE_DECLARE_INT_COUNTER(MythicCombatDodged, TEXT("Mythic/Combat/Dodged"));

struct FMythicGameplayEffectContext;

float UMythicDamageApplication::ApplyChipFloor(float Damage, float MinChipDamage) {
    if (Damage <= 0.0f) {
        return 0.0f;
    }
    return FMath::Max(MinChipDamage, Damage);
}

bool FMythicTargetDamageRules::Blocks(bool bInvincible) const {
    return Origin.bInvincibility && bInvincible;
}

float FMythicTargetDamageRules::Scale(float Base, float Incoming, float Control) const {
    if (Base <= 0.f) return 0.f;
    if (!Origin.bTargetModifiers) return Base;
    if (!FMath::IsFinite(Incoming) || !FMath::IsFinite(Control) || Incoming <= 0.f || Control <= 0.f) return 0.f;
    return Base * Incoming * Control;
}

float FMythicTargetDamageRules::Mitigate(float Amount, float ArmorMitigation, float Chip) const {
    if (!FMath::IsFinite(Amount) || Amount <= 0.f) return 0.f;
    const float AfterArmor = Origin.bArmor ? Amount * (1.f - FMath::Clamp(ArmorMitigation, 0.f, 1.f)) : Amount;
    return Origin.bChip ? UMythicDamageApplication::ApplyChipFloor(AfterArmor, Chip) : AfterArmor;
}

float FMythicTargetDamageRules::Absorb(float Amount, float Shield) const {
    return Origin.bShield && FMath::IsFinite(Shield) ? FMath::Min(Amount, FMath::Max(0.f, Shield)) : 0.f;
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

namespace {
float TargetControl(const UAbilitySystemComponent &Target, const FGameplayTagContainer *Tags, const UMythicCombatSettings &Settings, float Factor = 1.f) {
    if (Tags && Tags->HasTag(GAS_DEBUFF_TERRIFIED)) {
        Factor *= UMythicStatusRegistry::GetControlBonusMultiplier(&Target, GAS_DEBUFF_TERRIFIED, Settings.TerrifiedDamageBonus);
    }
    if (Tags && Tags->HasTag(GAS_BUFF_FORTIFY)) Factor *= FMath::Max(0.f, 1.f - Settings.FortifyDamageReduction);
    return Factor;
}

float TargetArmorMitigation(const UAbilitySystemComponent &Target, float Armor) {
    const auto *World = Target.GetWorld();
    const auto *State = World ? World->GetGameState<AMythicGameState>() : nullptr;
    return State ? State->GetArmorMitigation(FMath::Max(0.f, Armor)) : 0.f;
}

float TargetShield(const UAbilitySystemComponent &Target, float Captured) {
    if (const auto *Defense = Target.GetSet<UMythicAttributeSet_Defense>()) {
        return Defense->GetVitalRate().Read(*Defense, Captured, Defense->GetMaxShield());
    }
    return Captured;
}

void EmitPaidDamage(UAbilitySystemComponent &Target, FMythicGameplayEffectContext &Context,
                    float ToShield, float ToHealth, FGameplayEffectCustomExecutionOutput &Output) {
    Context.OwnedShieldAbsorption.Reset();
    Context.SetShieldAbsorbed(ToShield);
    if (ToShield > 0.f) {
        if (auto *ASC = Cast<UMythicAbilitySystemComponent>(&Target)) ASC->BeginOwnedShieldDamage();
        Output.AddOutputModifier(FGameplayModifierEvaluatedData(
            UMythicAttributeSet_Defense::GetShieldAttribute(), EGameplayModOp::Additive, -ToShield));
    }
    // A shield-only impact still reaches Life for the same threat, feedback and source attribution.
    if (ToShield > 0.f || ToHealth > 0.f) {
        Output.AddOutputModifier(FGameplayModifierEvaluatedData(
            UMythicAttributeSet_Life::GetDamageAttribute(), EGameplayModOp::Additive, ToHealth));
    }
}
}

UMythicStatusDamage::UMythicStatusDamage() {
    const auto &Stats = MythicDamageApplicationStatics();
    RelevantAttributesToCapture.Add(Stats.IncomingDamageMultiplier);
    RelevantAttributesToCapture.Add(Stats.Armor);
    RelevantAttributesToCapture.Add(Stats.Shield);
}

void UMythicStatusDamage::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                                FGameplayEffectCustomExecutionOutput &Output) const {
    UMythicDamageApplication::ExecuteStatusTick(Params, Output);
}

namespace {
struct FStatusDefense {
    float Incoming = 1.f;
    float ArmorMitigation = 0.f;
    float Shield = 0.f;
};

FStatusDefense EvaluateStatusDefense(const FGameplayEffectSpec &Spec, const UAbilitySystemComponent &Target,
                                     const FMythicDamageOriginRules &Origin, bool bIncludeShield) {
    const auto &Stats = MythicDamageApplicationStatics();
    FAggregatorEvaluateParameters Tags;
    Tags.SourceTags = Spec.CapturedSourceTags.GetAggregatedTags();
    Tags.TargetTags = &Target.GetOwnedGameplayTags();
    const auto Read = [&](const FGameplayEffectAttributeCaptureDefinition &Attribute, float Fallback) {
        const auto *Capture = Spec.CapturedRelevantAttributes.FindCaptureSpecByDefinition(Attribute, true);
        float Value = Fallback;
        return Capture && Capture->AttemptCalculateAttributeMagnitude(Tags, Value) ? Value : Fallback;
    };
    FStatusDefense Out;
    if (Origin.bTargetModifiers) Out.Incoming = FMath::Max(0.f, Read(Stats.IncomingDamageMultiplier, 1.f));
    if (Origin.bArmor) Out.ArmorMitigation = TargetArmorMitigation(Target, Read(Stats.Armor, 0.f));
    if (bIncludeShield && Origin.bShield) Out.Shield = TargetShield(Target, Read(Stats.Shield, 0.f));
    return Out;
}
}

bool UMythicDamageApplication::CaptureStatusDefense(const FGameplayEffectSpec &Spec, const UAbilitySystemComponent &Target,
                                                    FMythicStatusSpill &Group) {
    const auto *Origin = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(GAS_HIT_PERIODIC);
    if (!Origin) return false;
    const auto Defense = EvaluateStatusDefense(Spec, Target, *Origin, false);
    Group.Incoming = Defense.Incoming;
    Group.ArmorMitigation = Defense.ArmorMitigation;
    return FMath::IsFinite(Group.Incoming) && FMath::IsWithinInclusive(Group.ArmorMitigation, 0.f, 1.f);
}

void UMythicDamageApplication::ExecuteStatusTick(const FGameplayEffectCustomExecutionParameters &Params,
                                                 FGameplayEffectCustomExecutionOutput &Output) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDamageApplication_StatusTick);
    const auto &Spec = Params.GetOwningSpec();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    const auto *Definition = Context ? Context->GetStatusDefinition() : nullptr;
    auto *Target = Params.GetTargetAbilitySystemComponent();
    if (!Target || !Target->IsOwnerActorAuthoritative() || !Definition || Context->DamageOrigin != GAS_HIT_PERIODIC
        || Spec.GetContext().GetSourceObject() != Definition || !Spec.Def || Spec.Def->GetClass() != Definition->EffectToApply.Get()) return;

    // The persistent spec owns many pulses. A rejected pulse cannot retain a previous payment.
    Context->ResolvedDamage = {};
    Context->SetShieldAbsorbed(0.f);
    Context->OwnedShieldAbsorption.Reset();
    if (!FMythicHarmScope::Allows(Spec, Context->GetOriginalInstigator(), Target->GetAvatarActor())) return;

    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings.DamageOrigins.Find(Context->DamageOrigin);
    if (!Origin) return;
    const FMythicTargetDamageRules Recipient{*Origin};
    const auto &Tags = Target->GetOwnedGameplayTags();
    if (Recipient.Blocks(Tags.HasTag(GAS_BUFF_INVINCIBLE))) return;
    const auto Defense = EvaluateStatusDefense(Spec, *Target, *Origin, true);
    const float Aggregate = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    const float Control = Origin->bTargetModifiers ? TargetControl(*Target, &Tags, Settings) : 1.f;
    const float Attempted = Recipient.Scale(Aggregate, Defense.Incoming, Control);
    const float Damage = Recipient.Mitigate(Attempted, Defense.ArmorMitigation, Settings.MinChipDamage);
    if (Damage <= 0.f) return;
    const float Paid = Recipient.Absorb(Damage, Defense.Shield);
    Context->ResolvedDamage.bAccepted = true;
    Context->ResolvedDamage.Attempted = Attempted;
    Output.MarkStackCountHandledManually();
    EmitPaidDamage(*Target, *Context, Paid, Damage - Paid, Output);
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
    Out.CaptureSourceAttributes(ASC, RelevantAttributesToCapture);
}

void UMythicDamageApplication::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &ExecutionParams,
                                                      FGameplayEffectCustomExecutionOutput &OutExecutionOutput) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageApplication);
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

    if (!FMythicHarmScope::Allows(*Spec, SourceASC->GetAvatarActor(), TargetASC->GetAvatarActor())) {
        TRACE_COUNTER_INCREMENT(MythicCombatRefused);
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Verbose, TEXT("DamageApplication:: session rules refuse this source/target pair - hit negated"));
        return;
    }

    using MythicCombat::ERollLane;
    if (!MythicContext->HitRolls.IsValid()) {
        MythicContext->HitRolls = FMythicHarmScope::ClaimHit(Spec->GetContext(), SourceASC->GetAvatarActor(), TargetASC->GetAvatarActor());
    }
    const MythicCombat::FHitRolls Rolls(MythicContext->HitRolls);
    FGameplayTagContainer ActionEvaluationTags;
    const auto *ActionSource = MythicContext->ActionSnapshot ? MythicContext->ActionSnapshot->Source.Get() : nullptr;
    const FGameplayTagContainer *SourceStateTags = ActionSource ? &ActionSource->StateTags : Spec->CapturedSourceTags.GetAggregatedTags();
    const FGameplayTagContainer *SourceTags = ActionSource
        ? &ActionSource->GetEvaluationTags(MythicContext->ActionFacets, ActionEvaluationTags) : SourceStateTags;
    const FGameplayTagContainer *TargetTags = Spec->CapturedTargetTags.GetAggregatedTags();
    if (MythicContext->ActionSnapshot) UMythicDamageCalculation::ResolveActionIntents(*MythicContext,TargetTags);

    FAggregatorEvaluateParameters EvaluateParameters;
    EvaluateParameters.SourceTags = SourceTags;
    EvaluateParameters.TargetTags = TargetTags;
    // Authoritative source attributes are sealed once at commit; defenses still evaluate on the recipient.
    const auto CaptureMagnitude=[&](const FGameplayEffectAttributeCaptureDefinition& Capture,const FAggregatorEvaluateParameters& Evaluation,float& Out) {
        if (ActionSource && Capture.AttributeSource==EGameplayEffectAttributeCaptureSource::Source) {
            return ActionSource->EvaluateStat(Capture.AttributeToCapture, *Evaluation.SourceTags, Evaluation.TargetTags, Out);
        }
        return ExecutionParams.AttemptCalculateCapturedAttributeMagnitude(Capture,Evaluation,Out);
    };

    const UWorld *World = TargetASC->GetWorld();
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();

    if (!MythicContext->DamageOrigin.IsValid()) MythicContext->DamageOrigin = GAS_HIT_ENVIRONMENT;
    const auto *Origin = Settings->DamageOrigins.Find(MythicContext->DamageOrigin);
    if (!Origin) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        return;
    }
    const FMythicTargetDamageRules Recipient{*Origin};
    const auto &Statics = MythicDamageApplicationStatics();
    float OutgoingDamageMultiplier = 1.0f;
    CaptureMagnitude(Statics.OutgoingDamageMultiplier, EvaluateParameters, OutgoingDamageMultiplier);
    OutgoingDamageMultiplier = FMath::Max(0.0f, OutgoingDamageMultiplier);

    float IncomingDamageMultiplier = 1.0f;
    if (Origin->bTargetModifiers) CaptureMagnitude(Statics.IncomingDamageMultiplier, EvaluateParameters, IncomingDamageMultiplier);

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
    const UAttackFragment *ExactAttackSource = Cast<UAttackFragment>(
        Spec->GetEffectContext().GetSourceObject());
    const auto &DynamicTags = Spec->GetDynamicAssetTags();
    bool bAttackSourceInvalid = false;
    if (ExactAttackSource) {
        switch (UMythicWeaponAttackAbility::ResolveAttackSourceDomain(
            ExactAttackSource)) {
        case EMythicAttackSourceDomain::Weapon: {
            // A pre-hit effect may have transformed the item since GAS sealed the spec.
            const auto *Item = ExactAttackSource->GetOwningItemInstance();
            bAttackSourceInvalid = !IsValid(Item) || !Item->MatchesTypeTags(ITEMIZATION_TYPE_EQUIPMENT_WEAPON, DynamicTags);
            break;
        }
        case EMythicAttackSourceDomain::HarvestTool:
            bAttackSourceInvalid = DynamicTags.HasTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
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
        bAttackSourceInvalid = DynamicTags.HasTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    }
    if (bAttackSourceInvalid) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error,
               TEXT("DamageApplication:: attack source fragment and sealed dynamic weapon-class tags disagree"));
        return;
    }
    float DmgPerHit = 0.0f;
    CaptureMagnitude(Statics.DamagePerHit, EvaluateParameters, DmgPerHit);
    if (!MythicCombat::ResolveWeaponDamageProjection(
            DmgPerHit,
            DynamicTags,
            [&](const FGameplayAttribute &Attribute) -> float {
                for (const auto *Capture : {&Statics.Power, &Statics.BonusSwordDamage, &Statics.BonusAxeDamage,
                        &Statics.BonusDaggerDamage, &Statics.BonusSickleDamage, &Statics.BonusSpearDamage, &Statics.BonusHammerDamage}) {
                    if (Capture->AttributeToCapture == Attribute) {
                        float Value = 0.0f;
                        CaptureMagnitude(*Capture, EvaluateParameters, Value);
                        return Value;
                    }
                }
                return Attribute.IsValid()
                    && SourceASC->HasAttributeSetForAttribute(Attribute)
                    ? SourceASC->GetNumericAttribute(Attribute) : 0.0f;
            },
            WeaponDamage)) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error,
               TEXT("DamageApplication:: invalid DamagePerHit, primary-stat contribution, or weapon damage range configuration"));
        return;
    }
    FinalDamage = Rolls.Damage(
        WeaponDamage.EffectiveMinimumDamage,
        WeaponDamage.EffectiveMaximumDamage);
    UE_LOG(Myth, Verbose,
           TEXT("DamageApplication:: Damage %f from effective range (%f - %f, expected %f); base (%f - %f), primary +%.1f%%, weapon class %s x%.3f"),
           FinalDamage,
           WeaponDamage.EffectiveMinimumDamage,
           WeaponDamage.EffectiveMaximumDamage,
           WeaponDamage.EffectiveAverageDamage,
           WeaponDamage.BaseMinimumDamage,
           WeaponDamage.BaseMaximumDamage,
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
        float CriticalHitDamage = 0.0f;
        CaptureMagnitude(Statics.CriticalHitDamage, EvaluateParameters, CriticalHitDamage);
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

    FinalDamage *= OutgoingDamageMultiplier;

    {
        float StatusMult = 1.0f;
        if (SourceTags) {
            if (SourceStateTags->HasTag(GAS_BUFF_RAGE)) { StatusMult *= (1.0f + Settings->RageDamageBonus); }
            if (SourceStateTags->HasTag(GAS_DEBUFF_WEAKENED)) { StatusMult *= MythicContext->ActionSnapshot ? MythicContext->ActionSnapshot->Source->ControlDamageMultiplier : UMythicStatusRegistry::GetControlReductionMultiplier(SourceASC, GAS_DEBUFF_WEAKENED, Settings->WeakenedDamagePenalty); }
        }
        if (Origin->bTargetModifiers) {
            StatusMult = TargetControl(*TargetASC, TargetTags, *Settings, StatusMult);
            FinalDamage = Recipient.Scale(FinalDamage, IncomingDamageMultiplier, StatusMult);
        } else {
            FinalDamage *= StatusMult;
        }
    }

    static const FGameplayTag DebuffParent = GAS_DEBUFF;

    if (TargetTags && TargetTags->HasTag(DebuffParent)) {
        float Bonus = 0.0f;
        CaptureMagnitude(Statics.IncreasedDamageToEnemiesUnderStatusEffects, EvaluateParameters, Bonus);
        if (Bonus != 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(Statics.IncreasedDamageToEnemiesUnderStatusEffects.AttributeToCapture, Bonus));
        }
    }

    if (SourceStateTags && DebuffParent.IsValid() && SourceStateTags->HasTag(DebuffParent)) {
        float DecreasedDamageFromEnemiesUnderStatusEffects = 0.0f;
        CaptureMagnitude(Statics.DecreasedDamageFromEnemiesUnderStatusEffects,
                                                                   EvaluateParameters, DecreasedDamageFromEnemiesUnderStatusEffects);
        if (DecreasedDamageFromEnemiesUnderStatusEffects > 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * FMath::Max(0.0f, 1.0f - DecreasedDamageFromEnemiesUnderStatusEffects));
        }
    }

    if (SourceTags && SourceTags->HasTag(GAS_ABILITY_TYPE_SKILL)) {
        float Bonus = 0.0f;
        CaptureMagnitude(Statics.BonusSkillDamage, EvaluateParameters, Bonus);
        if (Bonus != 0.0f) {
            FinalDamage = ApplySkillDamageBonus(FinalDamage, true, CurveBonus(Statics.BonusSkillDamage.AttributeToCapture, Bonus) - 1.0f);
        }
    }

    static const auto SuperiorTiers = FGameplayTagContainer::CreateFromArray(
        TArray<FGameplayTag>{AI_TIER_SUPERIOR, AI_TIER_ELITE, AI_TIER_CHAMPION, AI_TIER_BOSS});
    if (TargetTags && TargetTags->HasAny(SuperiorTiers)) {
        float Bonus = 0.0f;
        CaptureMagnitude(Statics.BonusDamageToSuperiorEnemies, EvaluateParameters, Bonus);
        if (Bonus != 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(Statics.BonusDamageToSuperiorEnemies.AttributeToCapture, Bonus));
        }
    }

    {
        const FMythicDamageComposeConfig &ComposeCfg = Settings->DamageCompose;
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
            UE_LOG(Myth, Verbose, TEXT("DamageApplication:: compose ΣIncreased=%.3f MoreCount=%d -> %f"), SumIncreased, MoreMultipliers.Num(), FinalDamage);
        }
    }

    FMythicWeatherCombatRules::FResult Weather;
    const auto *Game = World ? World->GetGameInstance() : nullptr;
    if (World && Settings->WeatherCombat.IsConfigured()) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_Weather);
        if (const auto *Environment = World->GetSubsystem<UMythicEnvironmentSubsystem>()) {
            const auto Sky = Environment->GetWeather();
            if (Sky.IsValid()) {
                // Action facets describe this strike. Other source states can affect the GAS captures independently.
                const auto *Tags = SourceTags && MythicContext->ActionSnapshot ? &MythicContext->ActionFacets : SourceTags;
                Weather = FMythicWeatherCombatRules::Resolve(Settings->WeatherCombat.Mods, Sky, Tags, MythicContext);
                if (Weather.Multiplier != 1.f) {
                    FinalDamage = FMath::Max(0.f, FinalDamage * Weather.Multiplier);
                    UE_LOG(Myth, Verbose, TEXT("DamageApplication:: weather %s x%.2f -> %f"),
                           *Sky.ToString(), Weather.Multiplier, FinalDamage);
                }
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

    if (Recipient.Blocks(TargetTags && TargetTags->HasTag(GAS_BUFF_INVINCIBLE))) {
        TRACE_COUNTER_INCREMENT(MythicCombatRefused);
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Verbose, TEXT("DamageApplication:: Target INVINCIBLE - hit negated"));
        return;
    }

    MythicContext->ResolvedDamage.bAccepted=true;
    TRACE_COUNTER_INCREMENT(MythicCombatAccepted);
    MythicContext->ResolvedDamage.Attempted=FinalDamage;
    float DodgeChance = 0.0f;
    CaptureMagnitude(Statics.DodgeChance, EvaluateParameters, DodgeChance);
    DodgeChance = MythicCombat::ClampProbability(DodgeChance, Settings->MaxDodgeChance);
    if (MythicCombat::RollSucceeds(DodgeChance, Rolls.Roll(ERollLane::Dodge))) {
        MythicContext->SetDodged(true);
        MythicContext->ResolvedDamage.bDodged=true;
        TRACE_COUNTER_INCREMENT(MythicCombatDodged);
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Verbose, TEXT("DamageApplication:: Attack DODGED (chance %.2f)"), DodgeChance);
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
    auto GateStatus = [&](const FGameplayEffectAttributeCaptureDefinition &ResistDef, bool bSourceIntent, ERollLane Lane) -> bool {
        if (!bSourceIntent) {
            return false;
        }
        float Resist = 0.0f;
        CaptureMagnitude(ResistDef, EvaluateParameters, Resist);
        // Total resistance would make the status structurally impossible - no proc lands and no buildup accrues -
        // so the authored ceiling keeps a stacked resist build very strong rather than absolutely immune.
        Resist = MythicCombat::ClampProbability(Resist, Settings->MaxStatusResistance);
        const float SurviveChance = FMath::Clamp(1.0f - Resist, 0.0f, 1.0f);
        const bool bSurvived = MythicCombat::RollSucceeds(SurviveChance, Rolls.Roll(Lane));
        if (!bSurvived) {
            bAnyStatusResisted = true;
        }
        return bSurvived;
    };
    MythicContext->SetBleed(GateStatus(Statics.BleedResistance, MythicContext->IsBleed(), ERollLane::ResistBleed));
    MythicContext->SetBurn(GateStatus(Statics.BurnResistance, MythicContext->IsBurn(), ERollLane::ResistBurn));
    MythicContext->SetPoison(GateStatus(Statics.PoisonResistance, MythicContext->IsPoison(), ERollLane::ResistPoison));
    MythicContext->SetSlow(GateStatus(Statics.SlowResistance, MythicContext->IsSlow(), ERollLane::ResistSlow));
    MythicContext->SetFreeze(GateStatus(Statics.FreezeResistance, MythicContext->IsFreeze(), ERollLane::ResistFreeze));
    MythicContext->SetStun(GateStatus(Statics.StunResistance, MythicContext->IsStun(), ERollLane::ResistStun));
    MythicContext->SetWeaken(GateStatus(Statics.WeakenResistance, MythicContext->IsWeaken(), ERollLane::ResistWeaken));
    MythicContext->SetTerrify(GateStatus(Statics.TerrifyResistance, MythicContext->IsTerrify(), ERollLane::ResistTerrify));

    if (bAnyStatusResisted) {
        if (UMythicAbilitySystemComponent *TargetMythicASC = Cast<UMythicAbilitySystemComponent>(TargetASC)) {
            FGameplayCueParameters CueParams;
            if (const AActor *TargetActor = TargetASC->GetAvatarActor()) {
                CueParams.Location = TargetActor->GetActorLocation();
            }
            TargetMythicASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_Resisted, CueParams);
        }
    }


    float Armor = 0.f;
    if (Origin->bArmor) CaptureMagnitude(Statics.Armor, EvaluateParameters, Armor);
    const float MitigationFraction = Origin->bArmor ? TargetArmorMitigation(*TargetASC, Armor) : 0.f;
    const float Share = MythicContext->ActionSnapshot ? MythicContext->ActionShare : 1.f;
    FinalDamage = Recipient.Mitigate(FinalDamage, MitigationFraction, Settings->MinChipDamage * Share);

    float Shield = 0.f;
    if (Origin->bShield) {
        CaptureMagnitude(Statics.Shield, EvaluateParameters, Shield);
        Shield = TargetShield(*TargetASC, Shield);
    }
    float ToShield = Recipient.Absorb(FinalDamage, Shield);
    float ToHealth = FinalDamage - ToShield;
#if UE_WITH_CHEAT_MANAGER
    if (FinalDamage > 0.0f && SourceASC->IsOwnerActorAuthoritative()) {
        const auto *Attacker = Cast<APawn>(SourceASC->GetAvatarActor());
        const auto *Player = Attacker ? Cast<APlayerController>(Attacker->GetController()) : nullptr;
        const auto *Cheats = Player && Player->GetPawn() == Attacker ? Cast<UMythicCheatManager>(Player->CheatManager) : nullptr;
        if (Cheats && Cheats->IsOneShotEnabled()) {
            const auto *Victim = Cast<AMythicNPCCharacter>(TargetASC->GetAvatarActor());
            if (Victim && Victim->HasAuthority() && !Victim->IsPlayerControlled()) {
                const auto *Life = TargetASC->GetSet<UMythicAttributeSet_Life>();
                const float Health = Life ? Life->GetHealth() : 0.f;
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

    EmitPaidDamage(*TargetASC, *MythicContext, ToShield, ToHealth, OutExecutionOutput);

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

    if (Game && Weather.StatusBonus.IsValid()) {
        const auto *Registry = Game->GetSubsystem<UMythicStatusRegistry>();
        if (const auto *Attribute = Registry ? Registry->FindBuildupByState(Weather.StatusBonus) : nullptr) {
            AddBuildup(true, *Attribute);
            UE_LOG(Myth, Verbose, TEXT("DamageApplication:: weather bonus buildup %s (+%.0f)"),
                   *Weather.StatusBonus.ToString(), StatusBuildupPerProc);
        }
    }
}
