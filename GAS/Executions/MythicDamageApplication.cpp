

#include "MythicDamageApplication.h"
#include "GAS/Combat/MythicCombatOutcomes.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "MythicDamageCalculation.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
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
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "AI/MythicTags_AI.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "GameModes/MythicCheatManager.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Engine/GameInstance.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Curves/RealCurve.h"
#include "Engine/World.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicCharacter.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "AbilitySystemGlobals.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GameFramework/Pawn.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Settings/MythicCombatSettings.h"
#include "MassAbilityAction.h"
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

bool FMythicTargetDamageRules::SpendHealth(float Cost, float &Health) const {
    // A price cannot be waived by invincibility, paid with shield or amplified into a lethal wound.
    if (Origin.bInvincibility || Origin.bTargetModifiers || Origin.bArmor || Origin.bShield || Origin.bChip || !(Cost > 0.f)) return false;
    return FMassAbilityCost::TrySpend(Cost, Health, true);
}

FMythicDamagePayment FMythicTargetDamageRules::Settle(float Amount, float ArmorMitigation, float Chip, float Shield) const {
    if (!FMath::IsFinite(Amount) || Amount <= 0.f) return {};
    const float AfterArmor = Origin.bArmor ? Amount * (1.f - FMath::Clamp(ArmorMitigation, 0.f, 1.f)) : Amount;
    const float Total = Origin.bChip ? UMythicDamageApplication::ApplyChipFloor(AfterArmor, Chip) : AfterArmor;
    const float Absorbed = Origin.bShield && FMath::IsFinite(Shield) ? FMath::Clamp(Shield, 0.f, Total) : 0.f;
    return {Total, Absorbed};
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
    FGameplayEffectAttributeCaptureDefinition DecreasedDamageFromEnemiesUnderStatusEffects;
    FGameplayEffectAttributeCaptureDefinition DodgeChance;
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
        DecreasedDamageFromEnemiesUnderStatusEffects = FGameplayEffectAttributeCaptureDefinition(
            UMythicAttributeSet_Defense::GetDecreasedDamageFromEnemiesUnderStatusEffectsAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);
        DodgeChance = FGameplayEffectAttributeCaptureDefinition(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(),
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

float TargetShield(const UAbilitySystemComponent &Target) {
    const auto *Defense = Target.GetSet<UMythicAttributeSet_Defense>();
    return Defense ? Defense->GetShield() : 0.f;
}

float StrikeForce(const FMythicPoiseRules &Rules, float Paid, FGameplayTag Weapon, bool bSecondary,
        const FGameplayTagContainer &Facets, const FVector &Direction, const FVector &Forward) {
    float Force = Paid * Rules.ForcePerPoint;
    if (const float *Scale = Rules.ForceScale.Find(Weapon)) Force *= *Scale;
    if (bSecondary) Force *= Rules.SecondaryScale;
    for (const FGameplayTag &Facet : Facets) {
        if (Facet != Weapon) {
            if (const float *Scale = Rules.ForceScale.Find(Facet)) Force *= *Scale;
        }
    }

    if (!Direction.IsZero() && !Forward.IsZero()) {
        Force *= Rules.DirectionScale(MythicCombat::IncomingFacing(Direction, Forward));
    }
    return FMath::IsFinite(Force) ? FMath::Max(Force, 0.f) : 0.f;
}

float ResolveBlow(const FMythicPoiseRules &Rules, UAbilitySystemComponent &Target,
                  FMythicGameplayEffectContext &Context, float Paid, FGameplayTag Weapon, bool bSecondary) {
    const AActor *Body = Target.GetAvatarActor();
    FVector Direction = MythicCombat::Travel(Context.GetHitResult()).GetSafeNormal();
    if (Direction.IsZero() && Body && Context.GetInstigator()) {
        Direction = (Body->GetActorLocation() - Context.GetInstigator()->GetActorLocation()).GetSafeNormal();
    }
    Context.ResolvedDamage.Direction = Direction;
    return StrikeForce(Rules, Paid, Weapon, bSecondary, Context.ActionFacets, Direction,
        Body ? Body->GetActorForwardVector() : FVector::ZeroVector);
}

void PrepareImpact(UAbilitySystemComponent &Target, FMythicGameplayEffectContext &Context, float ToShield, float ToHealth,
                   const FMythicDamageOriginRules &Origin, const FMythicPoiseRules &Poise, FGameplayTag Weapon = {},
                   bool bSecondary = false, TOptional<float> ImpactForce = {}) {
    Context.PendingBuildups.Reset();
    Context.OwnedShieldAbsorption.Reset();
    Context.SetShieldAbsorbed(ToShield);
    if (!Origin.bCanStagger || (ToShield <= 0.f && ToHealth <= 0.f) || !Target.IsOwnerActorAuthoritative()
        || Target.HasMatchingGameplayTag(GAS_BUFF_POISE_GRACE)) return;
    const float Force = ImpactForce.IsSet() ? ImpactForce.GetValue()
        : ResolveBlow(Poise, Target, Context, ToShield + ToHealth, Weapon, bSecondary);
    Context.ResolvedDamage.Force = Force;
    if (Force > 0.f) Context.PendingBuildups.Add({EMythicStatusMeter::Stagger, Force});
}

void EmitPaidDamage(float ToShield, float ToHealth, FGameplayEffectCustomExecutionOutput &Output) {
    if (ToShield > 0.f) {
        Output.AddOutputModifier(FGameplayModifierEvaluatedData(
            UMythicAttributeSet_Defense::GetShieldChangeAttribute(), EGameplayModOp::Additive, -ToShield));
    }
    // A shield-only impact still reaches Life for the same threat, feedback and source attribution.
    if (ToShield > 0.f || ToHealth > 0.f) {
        Output.AddOutputModifier(FGameplayModifierEvaluatedData(
            UMythicAttributeSet_Life::GetDamageAttribute(), EGameplayModOp::Additive, ToHealth));
    }
}
}

UMythicFixedDamage::UMythicFixedDamage() {
    const auto &Stats = MythicDamageApplicationStatics();
    RelevantAttributesToCapture.Add(Stats.IncomingDamageMultiplier);
    RelevantAttributesToCapture.Add(Stats.Armor);
}

void UMythicFixedDamage::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                               FGameplayEffectCustomExecutionOutput &Output) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDamageApplication_Fixed);
    if (!UMythicDamageApplication::ExecuteTargetDamage(Params.GetOwningSpec(), Params.GetTargetAbilitySystemComponent(),
            GAS_SETBYCALLER_GENERIC, &Output)) {
        UMythicDamageApplication::MarkDamageExecutionAborted(Output);
    }
}

void UMythicStatusDamage::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                                FGameplayEffectCustomExecutionOutput &Output) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDamageApplication_StatusTick);
    UMythicDamageApplication::ExecuteTargetDamage(Params.GetOwningSpec(), Params.GetTargetAbilitySystemComponent(),
        GAS_SETBYCALLER_STATUS_DAMAGE, &Output);
}

namespace {
bool AllowsDamageScope(const FGameplayEffectSpec &Spec, const FMythicGameplayEffectContext *MythicContext,
                       AActor *SourceActor, const UAbilitySystemComponent *SourceASC,
                       AActor *TargetActor, const UAbilitySystemComponent *TargetASC) {
    if (SourceActor && TargetActor) {
        return FMythicHarmScope::Allows(Spec, SourceActor, TargetActor);
    }
    const UWorld *World = TargetASC ? TargetASC->GetWorld() : nullptr;
    const FMythicEntityId SourceId = SourceActor
        ? MythicCurrency::ResolveEntityId(SourceActor)
        : (MythicContext && MythicContext->StatusSource.IsValid()
               ? MythicContext->StatusSource
               : (SourceASC ? MythicCurrency::ResolveEntityId(SourceASC->GetOwnerActor()) : FMythicEntityId()));
    const FMythicEntityId TargetId = MythicCurrency::ResolveEntityId(
        TargetActor ? TargetActor : (TargetASC ? TargetASC->GetOwnerActor() : nullptr));
    return FMythicHarmScope::Allows(Spec, World, SourceId, TargetId);
}

struct FRecipientDefense {
    float Incoming = 1.f;
    float ArmorMitigation = 0.f;
    float Shield = 0.f;
};

FRecipientDefense EvaluateRecipientDefense(const FGameplayEffectSpec &Spec, const UAbilitySystemComponent &Target,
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
    FRecipientDefense Out;
    if (Origin.bTargetModifiers) Out.Incoming = FMath::Max(0.f, Read(Stats.IncomingDamageMultiplier, 1.f));
    if (Origin.bArmor) Out.ArmorMitigation = TargetArmorMitigation(Target, Read(Stats.Armor, 0.f));
    if (bIncludeShield && Origin.bShield) Out.Shield = TargetShield(Target);
    return Out;
}
}

bool UMythicDamageApplication::CaptureStatusDefense(const FGameplayEffectSpec &Spec, const UAbilitySystemComponent &Target,
                                                    FMythicStatusSpill &Group) {
    const auto *Origin = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(GAS_HIT_PERIODIC);
    if (!Origin) return false;
    const auto Defense = EvaluateRecipientDefense(Spec, Target, *Origin, false);
    Group.Incoming = Defense.Incoming;
    Group.ArmorMitigation = Defense.ArmorMitigation;
    return FMath::IsFinite(Group.Incoming) && FMath::IsWithinInclusive(Group.ArmorMitigation, 0.f, 1.f);
}

namespace {
FGameplayEffectContextHandle ApplyImpact(AActor &Body, FGameplayTag Origin, float Input) {
    auto *Target = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Body);
    const auto *World = Body.GetWorld();
    if (!Target || !World || !Body.HasAuthority() || !FMath::IsFinite(Input) || Input <= 0.f) return {};
    const auto *Life = UMythicLifeComponent::FindHealthComponent(&Body);
    auto *Attacker = Life ? Life->ResolveFallSource() : nullptr;
    AActor *Source = Attacker ? Attacker : World->GetGameState();
    auto *Sender = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Source);
    auto *Effect = GetDefault<UMythicCombatSettings>()->FallDamageEffect.Get();
    if (!Sender || !Effect) return {};
    auto Handle = Sender->MakeEffectContext();
    Handle.AddInstigator(Source, nullptr);
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return {};
    Context->DamageOrigin = Origin;
    const auto Spec = Sender->MakeOutgoingSpec(Effect, 1.f, Handle);
    if (!Spec.IsValid()) return {};
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Input);
    Sender->ApplyGameplayEffectSpecToTarget(*Spec.Data, Target);
    return Handle;
}
}

void UMythicDamageApplication::ApplyLanding(AMythicCharacter &Body, float Speed) {
    if (!Body.HasAuthority()) return;
    const auto &Curve = GetDefault<UMythicCombatSettings>()->FallCurve;
    const auto Handle = !Curve.IsEmpty() && Speed > Curve[0].Speed ? ApplyImpact(Body, GAS_HIT_FALL, Speed)
                                                                  : FGameplayEffectContextHandle();
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    Body.OnFallDamageResolved.Broadcast(Speed, Context ? Context->ResolvedDamage.Attempted : 0.f,
                                        !Context || !Context->ResolvedDamage.bAccepted);
}

void UMythicDamageApplication::ApplyWorldBoundary(AActor &Body, float Health) {
    ApplyImpact(Body, GAS_HIT_ENVIRONMENT_KILLZ, Health);
}

bool UMythicDamageApplication::ExecuteTargetDamage(const FGameplayEffectSpec &Spec, UAbilitySystemComponent *Target,
        FGameplayTag Magnitude, FGameplayEffectCustomExecutionOutput *Output) {
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    if (!Target || !Target->IsOwnerActorAuthoritative() || !Spec.Def || !Context) return false;

    const auto *Definition = Context->GetStatusDefinition();
    if (Magnitude == GAS_SETBYCALLER_STATUS_DAMAGE) {
        if (!Definition || Context->DamageOrigin != GAS_HIT_PERIODIC || Spec.GetContext().GetSourceObject() != Definition
            || Spec.Def->GetClass() != Definition->EffectToApply.Get()) return false;
    } else {
        if (Definition || Context->DamageOrigin == GAS_HIT_PERIODIC || Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant
            || (Context->DamageOrigin == GAS_HIT_SELF && Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent() != Target)) return false;
    }

    // The persistent spec owns many pulses. A rejected pulse cannot retain a previous payment.
    Context->ResolvedDamage = {};
    Context->SetShieldAbsorbed(0.f);
    Context->OwnedShieldAbsorption.Reset();
    const auto *SourceASC = Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent();
    if (!AllowsDamageScope(Spec, Context, Context->GetOriginalInstigator(), SourceASC, Target->GetAvatarActor(), Target)) {
        return false;
    }

    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings.DamageOrigins.Find(Context->DamageOrigin);
    if (!Origin) return false;
    const FMythicTargetDamageRules Recipient{*Origin};
    const auto &Tags = Target->GetOwnedGameplayTags();
    float Aggregate = Spec.GetSetByCallerMagnitude(Magnitude, false, 0.f);
    if (Context->DamageOrigin == GAS_HIT_FALL) {
        auto *Body = Cast<AMythicCharacter>(Target->GetAvatarActor());
        if (!Body || Spec.Def->GetClass() != Settings.FallDamageEffect.Get()) return false;
        const auto *Attributes = Target->GetSet<UMythicAttributeSet_Defense>();
        const float Factor = Attributes ? Attributes->GetFallDamageTaken() : 1.f;
        const float Speed = Aggregate;
        const float Price = Recipient.Scale(Settings.LandingDamage(Speed), Factor, 1.f);
        if (!FMath::IsFinite(Price) || Price <= 0.f) return false;
        Aggregate = Body->OnFallDamageComputed(Speed, Body->ModifyFallDamage(Speed, Price));
        if (!FMath::IsFinite(Aggregate) || Aggregate <= 0.f || Target->GetAvatarActor() != Body) return false;
        Context->ResolvedDamage.Attempted = Aggregate;
        if (Tags.HasTag(GAS_IMMUNE_FALLDAMAGE)) return false;
    }
    if (Recipient.Blocks(Tags.HasTag(GAS_BUFF_INVINCIBLE))) return false;
    const auto Defense = EvaluateRecipientDefense(Spec, *Target, *Origin, true);
    const float Control = Origin->bTargetModifiers ? TargetControl(*Target, &Tags, Settings) : 1.f;
    const float Attempted = Recipient.Scale(Aggregate, Defense.Incoming, Control);
    const auto Payment = Recipient.Settle(Attempted, Defense.ArmorMitigation, Settings.MinChipDamage, Defense.Shield);
    if (Payment.Total <= 0.f) return false;
    Context->ResolvedDamage.bAccepted = true;
    Context->ResolvedDamage.Attempted = Attempted;
    PrepareImpact(*Target, *Context, Payment.Shield, Payment.Health(), *Origin, Settings.Poise);
    if (Output) {
        Output->MarkStackCountHandledManually();
        EmitPaidDamage(Payment.Shield, Payment.Health(), *Output);
        return true;
    }
    return DeliverDamage(*Target, FMythicDamageInput::From(Spec), Defense.Shield, Payment, [&] {
        return AllowsDamageScope(Spec, Context, Context->GetOriginalInstigator(), SourceASC, Target->GetAvatarActor(), Target);
    });
}

bool UMythicDamageApplication::DeliverDamage(UAbilitySystemComponent &Target, const FMythicDamageInput &Input,
        float Shield, const FMythicDamagePayment &Payment, TFunctionRef<bool()> StillAllowed) {
    auto *Life = const_cast<UMythicAttributeSet_Life *>(Target.GetSet<UMythicAttributeSet_Life>());
    if (!Life || Life->IsDead()) return false;
    if (Payment.Shield > 0.f) {
        auto *Defense = const_cast<UMythicAttributeSet_Defense *>(Target.GetSet<UMythicAttributeSet_Defense>());
        auto *Avatar = Target.GetAvatarActor();
        const auto *Body = Life->HealthBody.Get();
        const auto Id = Body ? Body->GetBoundEntityId() : FMythicEntityId{};
        if (!Defense || !Defense->ApplyShieldChange(Shield, Shield - Payment.Shield, Input.Context)) return false;
        // Shield listeners may replace the body or change who can harm it.
        if (!IsValid(&Target) || !IsValid(Avatar) || Target.GetAvatarActor() != Avatar || Life->HealthBody.Get() != Body
            || (Body && Body->GetBoundEntityId() != Id) || !StillAllowed()) return true;
    }
    Life->ReceiveDamage(Input, Payment.Health());
    return true;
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
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().DecreasedDamageFromEnemiesUnderStatusEffects);
    RelevantAttributesToCapture.Add(MythicDamageApplicationStatics().DodgeChance);
    UMythicStatusRegistry::AppendCaptures(RelevantAttributesToCapture, EGameplayEffectAttributeCaptureSource::Target);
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

namespace {
template <typename ReadStat>
float ComposeStrike(float FinalDamage, const UMythicCombatSettings &Rules, const FMythicTargetDamageRules &Recipient,
        const FGameplayTagContainer *SourceTags, const FGameplayTagContainer *SourceStateTags, const FGameplayTagContainer *TargetTags,
        float OutgoingDamageMultiplier, float IncomingDamageMultiplier, float Control, bool bCritical, float BonusDamageMultiplier,
        TConstArrayView<FGameplayEffectAttributeCaptureDefinition> Increased, TConstArrayView<FGameplayEffectAttributeCaptureDefinition> More,
        ReadStat &&Read) {
    const auto &Statics = MythicDamageApplicationStatics();
    const auto CurveBonus = [&Rules](const FGameplayAttribute &Attribute, float RawBonus) {
        return FMythicStatDiminishingRules::ApplyToBonus(Rules.StatDiminishing, Attribute, RawBonus);
    };
    if (bCritical) {
        const auto &Critical = Statics.CriticalHitDamage;
        FinalDamage = FMath::Max(0.f, FinalDamage * CurveBonus(Critical.AttributeToCapture, Read(Critical)));
    }
    if (BonusDamageMultiplier != 1.f) FinalDamage = FMath::Max(0.f, FinalDamage * BonusDamageMultiplier);
    FinalDamage *= FMath::Max(0.f, OutgoingDamageMultiplier);
    FinalDamage = Recipient.Origin.bTargetModifiers
        ? Recipient.Scale(FinalDamage, IncomingDamageMultiplier, Control) : FinalDamage * Control;

    static const FGameplayTag DebuffParent = GAS_DEBUFF;

    if (TargetTags && TargetTags->HasTag(DebuffParent)) {
        const float Bonus = Read(Statics.IncreasedDamageToEnemiesUnderStatusEffects);
        if (Bonus != 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(Statics.IncreasedDamageToEnemiesUnderStatusEffects.AttributeToCapture, Bonus));
        }
    }

    if (SourceStateTags && DebuffParent.IsValid() && SourceStateTags->HasTag(DebuffParent)) {
        const float DecreasedDamageFromEnemiesUnderStatusEffects = Read(Statics.DecreasedDamageFromEnemiesUnderStatusEffects);
        if (DecreasedDamageFromEnemiesUnderStatusEffects > 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * FMath::Max(0.0f, 1.0f - DecreasedDamageFromEnemiesUnderStatusEffects));
        }
    }

    if (SourceTags && SourceTags->HasTag(GAS_ABILITY_TYPE_SKILL)) {
        const float Bonus = Read(Statics.BonusSkillDamage);
        if (Bonus != 0.0f) {
            FinalDamage = UMythicDamageApplication::ApplySkillDamageBonus(FinalDamage, true, CurveBonus(Statics.BonusSkillDamage.AttributeToCapture, Bonus) - 1.0f);
        }
    }

    static const auto SuperiorTiers = FGameplayTagContainer::CreateFromArray(
        TArray<FGameplayTag>{AI_TIER_SUPERIOR, AI_TIER_ELITE, AI_TIER_CHAMPION, AI_TIER_BOSS});
    if (TargetTags && TargetTags->HasAny(SuperiorTiers)) {
        const float Bonus = Read(Statics.BonusDamageToSuperiorEnemies);
        if (Bonus != 0.0f) {
            FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(Statics.BonusDamageToSuperiorEnemies.AttributeToCapture, Bonus));
        }
    }

    {
        const FMythicDamageComposeConfig &ComposeCfg = Rules.DamageCompose;
        if (ComposeCfg.IsConfigured()) {
            float SumIncreased = 0.0f;
            for (const FGameplayEffectAttributeCaptureDefinition &Def : Increased) {
                SumIncreased += Read(Def);
            }
            TArray<float, TInlineAllocator<8>> MoreMultipliers;
            for (const FGameplayEffectAttributeCaptureDefinition &Def : More) {
                MoreMultipliers.Add(Read(Def));
            }
            FinalDamage = FMath::Max(0.0f, FMythicDamageComposer::ComposeDamage(FinalDamage, SumIncreased, MoreMultipliers, ComposeCfg.MoreStackCap));
        }
    }
    return FinalDamage;
}

FMythicWeatherCombatRules::FResult ApplyWeather(const UWorld *World, const UMythicCombatSettings *Settings,
        const FGameplayTagContainer *Tags, const FMythicGameplayEffectContext *Context, float &FinalDamage) {
    FMythicWeatherCombatRules::FResult Weather;
    if (World && Settings->WeatherCombat.IsConfigured()) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_Weather);
        if (const auto *Environment = World->GetSubsystem<UMythicEnvironmentSubsystem>()) {
            const auto Sky = Environment->GetWeather();
            if (Sky.IsValid()) {
                Weather = FMythicWeatherCombatRules::Resolve(Settings->WeatherCombat.Mods, Sky, Tags, Context);
                if (Weather.Multiplier != 1.f) {
                    FinalDamage = FMath::Max(0.f, FinalDamage * Weather.Multiplier);
                    UE_LOG(Myth, Verbose, TEXT("DamageApplication:: weather %s x%.2f -> %f"),
                           *Sky.ToString(), Weather.Multiplier, FinalDamage);
                }
            }
        }
    }
    return Weather;
}
}

bool UMythicDamageApplication::ValidateWeapon(const UObject *Source, const FGameplayTagContainer &Tags, bool &bSecondary) {
    bSecondary = false;
    const auto *Attack = Cast<UAttackFragment>(Source);
    if (!Attack) return !Tags.HasTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    bSecondary = Attack->IsSecondaryAttack();
    switch (MythicWeaponAction::ResolveAttackSourceDomain(Attack)) {
    case EMythicAttackSourceDomain::Weapon: {
        // A pre-hit effect can change the item after the attack's weapon tags were captured.
        const auto *Item = Attack->GetOwningItemInstance();
        return IsValid(Item) && Item->MatchesTypeTags(ITEMIZATION_TYPE_EQUIPMENT_WEAPON, Tags);
    }
    case EMythicAttackSourceDomain::HarvestTool: return !Tags.HasTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    default: return false;
    }
}

namespace {
float ActionDamage(const UMythicCombatSettings &Settings, const MythicMassCombat::FAction &Action,
        TFunctionRef<float(const FGameplayAttribute &)> Read) {
    const float Damage = Action.bScaleWithPrimaryStats
        ? FMythicStatContributionRules::ApplyToBase(Settings.StatContributions.Contributions,
            UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Action.Damage, Read)
        : Action.Damage;
    return Damage * Action.Share;
}

template <typename ReadResistance, typename Apply>
bool ApplyBuildup(TConstArrayView<FMythicStatusProc> Procs, FGameplayTagContainer &Intents,
        const UMythicCombatSettings &Settings, FGameplayTag Weather, const MythicCombat::FHitRolls &Rolls,
        float PerProc, ReadResistance &&Resistance, Apply &&Add) {
    bool bResisted = false;
    for (const auto &Proc : Procs) {
        const bool bSource = Intents.HasTagExact(Proc.Type);
        const bool bWeather = Weather == Proc.Type;
        if (!bSource && !bWeather) continue;
        const float Chance = 1.f - MythicCombat::ClampProbability(Resistance(Proc.Resistance), Settings.MaxStatusResistance);
        if (!MythicCombat::RollSucceeds(Chance, Rolls.Branch(Proc.RollId).Roll(MythicCombat::ERollLane::ResistStatus))) {
            if (bSource) Intents.RemoveTag(Proc.Type);
            bResisted = true;
            continue;
        }
        Add(Proc, bSource && bWeather ? PerProc + PerProc : PerProc);
    }
    return bResisted;
}
}

bool UMythicDamageApplication::ResolveMassStrike(const UWorld &World, const FMythicWeaponStrike &Strike,
        FMythicStrikeResult &Result) {
    Result = {};
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings.DamageOrigins.Find(Strike.Source.Origin);
    if (!Origin || !Strike.Rolls.IsValid()) return false;
    const FMythicTargetDamageRules Recipient{*Origin};
    const auto ReadStat = [&](const FGameplayAttribute &Attribute) { return Strike.Source.Read(Attribute, Strike.Target.Tags); };
    const FMythicStrikeStats From{Strike.Source.Tags, ReadStat};
    const auto &To = Strike.Target;
    if (Recipient.Blocks(To.Tags.HasTag(GAS_BUFF_INVINCIBLE))) return false;
    const auto &Stats = MythicDamageApplicationStatics();
    const auto Read = [&](const FGameplayEffectAttributeCaptureDefinition &Key) {
        return (Key.AttributeSource == EGameplayEffectAttributeCaptureSource::Source ? From : To).Read(Key.AttributeToCapture);
    };
    const auto *Action = Strike.Source.Action;
    const auto &SourceState = Action ? Action->State : From.Tags;
    const float Share = Action ? Action->Share : 1.f;
    if (!(Share > 0.f && Share <= 1.f)) return false;
    const MythicCombat::FHitRolls Rolls(Strike.Rolls);
    FMythicWeaponDamageProjection Weapon;
    float Roll;
    if (Action) {
        Roll = ActionDamage(Settings, *Action, From.Read);
    } else {
        if (!MythicCombat::ResolveWeaponDamageProjection(Read(Stats.DamagePerHit), Strike.Source.Weapon, From.Read, Weapon)) return false;
        Roll = Rolls.Damage(Weapon.EffectiveMinimumDamage, Weapon.EffectiveMaximumDamage);
    }
    const auto *Registry = World.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto Procs = Registry->GetOnHit();
    if (Strike.Source.Intents) Result.Intents = *Strike.Source.Intents;
    if ((Action || !Strike.Source.Intents)
        && !UMythicDamageCalculation::ResolveIntentTags(Action ? Action->Rolls : Strike.Rolls, Procs,
            Strike.Source.Overrides, Result.Intents, Read)) return false;
    if (auto *Outcomes = FMythicCombatOutcomes::Find(&World)) {
        Outcomes->Decide(World, {Strike.Source.Id, SourceState}, {Strike.TargetId, To.Tags}, Strike.Source.Location, Strike.Recipient,
            &Strike.Trace, Strike.Source.Facets, Strike.Source.Origin, Result.Intents, Strike.Source.Overrides);
    }
    Result.bCritical = Result.Intents.HasTagExact(GAS_HIT_CRITICAL);
    float Control = Strike.Control * Strike.Source.Control;
    if (SourceState.HasTag(GAS_BUFF_RAGE)) Control *= 1.f + Settings.RageDamageBonus;
    if (Origin->bTargetModifiers && To.Tags.HasTag(GAS_BUFF_FORTIFY)) Control *= FMath::Max(0.f, 1.f - Settings.FortifyDamageReduction);
    const auto &Layout = *GetDefault<UMythicDamageApplication>();
    float Amount = ComposeStrike(Roll, Settings, Recipient, &From.Tags, &SourceState, &To.Tags,
        Read(Stats.OutgoingDamageMultiplier), Read(Stats.IncomingDamageMultiplier), Control, Result.bCritical, Strike.Source.Bonus,
        Layout.IncreasedComposeCaptures, Layout.MoreComposeCaptures, Read);
    const auto Weather = ApplyWeather(&World, &Settings, Action ? &Strike.Source.Facets : &From.Tags, nullptr, Amount).StatusBonus;
    if (!FMath::IsFinite(Amount)) return false;
    Result.Attempted = Amount;
    const float Dodge = MythicCombat::ClampProbability(Read(Stats.DodgeChance), Settings.MaxDodgeChance);
    Result.bDodged = MythicCombat::RollSucceeds(Dodge, Rolls.Roll(MythicCombat::ERollLane::Dodge));
    if (Result.bDodged) return true;
    const auto *State = World.GetGameState<AMythicGameState>();
    const float Mitigation = Origin->bArmor && State ? State->GetArmorMitigation(FMath::Max(0.f, Read(Stats.Armor))) : 0.f;
    Result.Payment = Recipient.Settle(Amount, Mitigation, Settings.MinChipDamage * Share, Strike.Shield);
    if (Weather.IsValid() || Result.Intents.Num() > (Result.bCritical ? 1 : 0)) {
        const float AmountPerProc = ComputeBuildupPerProc(Settings.StatusBuildupPerProc, Read(Stats.StatusBuildupMultiplier)) * Share;
        ApplyBuildup(Procs, Result.Intents, Settings, Weather, Rolls, AmountPerProc, Read,
            [&](const FMythicStatusProc &Proc, float Gain) { Result.Buildups.Add({Proc.Meter, Gain}); });
    }
    if (Origin->bCanStagger && !To.Tags.HasTag(GAS_BUFF_POISE_GRACE)) {
        Result.Force = StrikeForce(Settings.Poise, Result.Payment.Total, Weapon.WeaponClassTag, Strike.Source.bSecondary,
            Strike.Source.Facets, MythicCombat::Travel(&Strike.Trace).GetSafeNormal(), Strike.Recipient.GetRotation().GetForwardVector());
    }
    return true;
}

bool UMythicDamageApplication::ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Attack,
        const FHitResult &Hit, const MythicMassCombat::FReceipt &Attacker, MythicMassCombat::FReceipt &Out) {
    auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Target);
    if (!ASC || ASC->GetAvatarActor() != &Target || !ASC->IsOwnerActorAuthoritative() || !Attacker.Key.IsValid()) return false;
    FGameplayEffectContextHandle Handle(UAbilitySystemGlobals::Get().AllocGameplayEffectContext());
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return false;
    TGuardValue<const MythicMassCombat::FAttack *> Source(Context->MassSource, &Attack);
    TGuardValue<const MythicMassCombat::FEventTarget *> Contact(Context->MassParticipant, &Attacker);
    Context->MassTarget = Attack.Id;
    Context->StatusSource = Attack.Id;
    Context->DamageOrigin = Attack.Origin;
    Context->ActionFacets = Attack.Facets;
    Context->SourceActivationId = Attack.Activation;
    Context->SetReactions(Attack.Reactions);
    Context->RollBranch = Attack.Branch;
    Context->SourceRolls = Context->HitRolls = Attacker.Key;
    Handle.AddHitResult(Hit, true);
    const auto *Effect = MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject();
    auto *System = Cast<UMythicAbilitySystemComponent>(ASC);
    auto *Life = UMythicLifeComponent::FindHealthComponent(&Target);
    if (System && Life && Life->AbilitySystemComponent == System && Life->FindPlayerValues()
        && System->GameplayEffectApplicationQueries.IsEmpty() && !System->OnGameplayEffectAppliedDelegateToSelf.IsBound()) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DirectPlayerStrike);
        const auto Body = Life->PlayerValuesEntity;
        FGameplayTagContainer SourceTags = Attack.Tags;
        SourceTags.AppendTags(Attack.Facets);
        SourceTags.AppendTags(Attack.Weapon);
        FGameplayTagContainer TargetTags = System->GetOwnedGameplayTags();
        const FMythicDamageInput Input{Handle, SourceTags, TargetTags, Effect};
        if (!ExecuteMassStrike(*System, Input, *Context, nullptr, nullptr)) return false;
        const auto &Damage = Context->ResolvedDamage;
        if (Damage.bAccepted && !Damage.bDodged && Damage.Attempted > 0.f && IsValid(System)
            && IsValid(&Target) && System->GetAvatarActor() == &Target && IsValid(Life) && Life->PlayerValuesEntity == Body) {
            FGameplayCueParameters Cue(Handle);
            Cue.AggregatedSourceTags = MoveTemp(SourceTags);
            Cue.AggregatedTargetTags = MoveTemp(TargetTags);
            System->ExecuteEffectCues(*Effect, Cue, 1.f);
        }
    } else {
        FGameplayEffectSpec Spec(Effect, Handle, 1.f);
        Spec.CapturedSourceTags.GetActorTags() = Attack.Tags;
        Spec.CapturedSourceTags.GetSpecTags() = Attack.Facets;
        Spec.AppendDynamicAssetTags(Attack.Weapon);
        ASC->ApplyGameplayEffectSpecToSelf(Spec);
    }
    const auto &Result = Context->ResolvedDamage;
    if (!Result.bAccepted) return false;
    Out.Key = Attacker.Key;
    Out.Intents = Context->HitIntents;
    Out.bCritical = Context->IsCriticalHit();
    Out.bDodged = Result.bDodged;
    Out.Attempted = Result.Attempted;
    Out.Lost = Result.HealthLost;
    Out.Absorbed = Result.ShieldAbsorbed;
    Out.Dealt = Out.Lost + Out.Absorbed;
    Out.bKilled = Result.bKilled;
    return true;
}

namespace {
void ReportDodge(UAbilitySystemComponent &Target, FMythicGameplayEffectContext &Context,
        FGameplayEffectCustomExecutionOutput *Output) {
    Context.SetDodged(true);
    Context.ResolvedDamage.bDodged = true;
    TRACE_COUNTER_INCREMENT(MythicCombatDodged);
    if (Output) UMythicDamageApplication::MarkDamageExecutionAborted(*Output);
    if (const auto *Pawn = Cast<APawn>(Target.GetAvatarActor())) {
        if (auto *PC = Cast<AMythicPlayerController>(Pawn->GetController())) PC->ClientShowDodge();
    }
}
}

bool UMythicDamageApplication::ExecuteMassStrike(UAbilitySystemComponent &Target, const FMythicDamageInput &Input,
        FMythicGameplayEffectContext &Context, const FGameplayEffectCustomExecutionParameters *Params,
        FGameplayEffectCustomExecutionOutput *Output) {
    auto *Avatar = Target.GetAvatarActor();
    const auto *Trace = Context.GetHitResult();
    if (!Avatar || !Trace || !Target.IsOwnerActorAuthoritative()) return false;
    const auto Id = MythicCombat::FIncidents::Identify(*Avatar);
    const auto &Attack = *Context.MassSource;
    const auto &World = *Avatar->GetWorld();
    const auto Allowed = [&] { return FMythicHarmScope::Allows(Input.Context, &World, Attack.Id, Id); };
    if (!Allowed()) return false;
    const auto Stats = Params ? nullptr : UMythicAbilitySystemComponent::PlayerStats(Target);
    const auto Read = [&](const FGameplayAttribute &Key) {
        float Value = 0.f;
        if (Params) {
            FAggregatorEvaluateParameters Evaluation;
            Evaluation.SourceTags = &Input.SourceTags;
            Evaluation.TargetTags = &Input.TargetTags;
            const FGameplayEffectAttributeCaptureDefinition Capture(Key, EGameplayEffectAttributeCaptureSource::Target, false);
            if (Params->AttemptCalculateCapturedAttributeMagnitude(Capture, Evaluation, Value)) return Value;
        } else if (Stats) {
            if (Stats->Read(Key, Input.SourceTags, Input.TargetTags, Value)) return Value;
        } else if (UMythicAttributeSet::ReadCombatStat(Target, Key, Input.SourceTags, Input.TargetTags, Value)) {
            return Value;
        }
        return Target.GetNumericAttribute(Key);
    };
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const float Control = Input.TargetTags.HasTag(GAS_DEBUFF_TERRIFIED)
        ? UMythicStatusRegistry::GetControlBonusMultiplier(&Target, GAS_DEBUFF_TERRIFIED, Settings.TerrifiedDamageBonus) : 1.f;
    const float Shield = TargetShield(Target);
    const FMythicStrikeStats Defense{Input.TargetTags, Read};
    const FMythicWeaponStrike Strike{Attack, Defense, Context.HitRolls, *Trace, Id, Avatar->GetActorTransform(), Shield, Control};
    FMythicStrikeResult Impact;
    if (!UMythicDamageApplication::ResolveMassStrike(World, Strike, Impact)) return false;
    TRACE_COUNTER_INCREMENT(MythicCombatAccepted);
    Context.HitIntents = MoveTemp(Impact.Intents);
    Context.ResolvedDamage.bAccepted = true;
    Context.ResolvedDamage.Attempted = Impact.Attempted;
    if (Impact.bDodged) {
        ReportDodge(Target, Context, Output);
        return true;
    }
    const auto &Origin = Settings.DamageOrigins.FindChecked(Attack.Origin);
    Context.ResolvedDamage.Direction = MythicCombat::Travel(Trace).GetSafeNormal();
    PrepareImpact(Target, Context, Impact.Payment.Shield, Impact.Payment.Health(),
        Origin, Settings.Poise, {}, Attack.bSecondary, Impact.Force);
    if (Output) {
        HandleResolvedDamageCuePolicy(Impact.Attempted, *Output);
        EmitPaidDamage(Impact.Payment.Shield, Impact.Payment.Health(), *Output);
    }
    if (Impact.Payment.Total > 0.f) {
        Context.PendingBuildups.Append(Impact.Buildups);
        return Output || DeliverDamage(Target, Input, Shield, Impact.Payment, Allowed);
    }
    if (!Impact.Buildups.IsEmpty()) UMythicAttributeSet_Defense::ReceiveBuildups(Target, Impact.Buildups, Input.Context);
    return true;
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
    if (MythicContext->MassSource) {
        if (!TargetASC || !ExecuteMassStrike(*TargetASC, FMythicDamageInput::From(*Spec), *MythicContext,
                &ExecutionParams, &OutExecutionOutput)) {
            TRACE_COUNTER_INCREMENT(MythicCombatRefused);
            MarkDamageExecutionAborted(OutExecutionOutput);
        }
        return;
    }
    if (!SourceASC || !TargetASC) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error, TEXT("DamageApplication:: missing source or target ASC - aborting damage execution"));
        return;
    }

    if (!AllowsDamageScope(*Spec, MythicContext, SourceASC->GetAvatarActor(), SourceASC,
                           TargetASC->GetAvatarActor(), TargetASC)) {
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
    const auto Procs = UMythicStatusRegistry::OnHitFor(TargetASC);
    if (MythicContext->ActionSnapshot) UMythicDamageCalculation::ResolveActionIntents(*MythicContext, TargetTags, Procs);

    FAggregatorEvaluateParameters EvaluateParameters;
    EvaluateParameters.SourceTags = SourceTags;
    EvaluateParameters.TargetTags = TargetTags;
    // Authoritative source attributes are sealed once at commit; defenses still evaluate on the recipient.
    const auto CaptureMagnitude=[&](const FGameplayEffectAttributeCaptureDefinition& Capture,const FAggregatorEvaluateParameters& Evaluation,float& Out) {
        if (ActionSource && Capture.AttributeSource==EGameplayEffectAttributeCaptureSource::Source) {
            return ActionSource->EvaluateStat(Capture.AttributeToCapture, *Evaluation.SourceTags, Evaluation.TargetTags, Out);
        }
        return MythicContext->Evaluate(ExecutionParams, Capture, Evaluation, Out);
    };

    const UWorld *World = TargetASC->GetWorld();
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();

    if (!MythicContext->DamageOrigin.IsValid()) MythicContext->DamageOrigin = GAS_HIT_ENVIRONMENT;
    const auto *Origin = Settings->DamageOrigins.Find(MythicContext->DamageOrigin);
    if (!Origin) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        return;
    }
    FMythicCombatOutcomes::Apply(*SourceASC, *TargetASC, *MythicContext);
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
    FGameplayTag ForceWeapon;
    bool bSecondary = false;
    float FinalDamage=0;
    if (MythicContext->ActionSnapshot) {
        const auto &Snapshot = *MythicContext->ActionSnapshot;
        const MythicMassCombat::FAction Action{*SourceStateTags, MythicContext->SourceRolls, Snapshot.RolledDamage,
            MythicContext->ActionShare, Snapshot.bScaleWithPrimaryStats};
        FinalDamage = ActionDamage(*Settings, Action, [&](const FGameplayAttribute &Attribute) {
            float Value = 0.f;
            ActionSource->EvaluateStat(Attribute, *SourceTags, TargetTags, Value);
            return Value;
        });
    } else {
    FMythicWeaponDamageProjection WeaponDamage;
    const auto &DynamicTags = Spec->GetDynamicAssetTags();
    if (!ValidateWeapon(Spec->GetEffectContext().GetSourceObject(), DynamicTags, bSecondary)) {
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
                float Value = 0.f;
                return MythicContext->ReadSource(*SourceASC, Attribute, *SourceTags, *TargetTags, Value) ? Value : 0.f;
            },
            WeaponDamage)) {
        MarkDamageExecutionAborted(OutExecutionOutput);
        UE_LOG(Myth, Error,
               TEXT("DamageApplication:: invalid DamagePerHit, primary-stat contribution, or weapon damage range configuration"));
        return;
    }
    ForceWeapon = WeaponDamage.WeaponClassTag;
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
    float Control = 1.f;
    if (SourceStateTags && SourceStateTags->HasTag(GAS_BUFF_RAGE)) Control *= 1.f + Settings->RageDamageBonus;
    if (SourceStateTags && SourceStateTags->HasTag(GAS_DEBUFF_WEAKENED)) {
        Control *= ActionSource ? ActionSource->ControlDamageMultiplier :
            UMythicStatusRegistry::GetControlReductionMultiplier(SourceASC, GAS_DEBUFF_WEAKENED, Settings->WeakenedDamagePenalty);
    }
    if (Origin->bTargetModifiers) Control = TargetControl(*TargetASC, TargetTags, *Settings, Control);
    FinalDamage = ComposeStrike(FinalDamage, *Settings, Recipient, SourceTags, SourceStateTags, TargetTags,
        OutgoingDamageMultiplier, IncomingDamageMultiplier, Control, MythicContext->IsCriticalHit(), MythicContext->GetBonusDamageMultiplier(),
        IncreasedComposeCaptures, MoreComposeCaptures, [&](const auto &Capture) {
            float Value = 0.f;
            CaptureMagnitude(Capture, EvaluateParameters, Value);
            return Value;
        });
    const auto *WeatherTags = SourceTags && MythicContext->ActionSnapshot ? &MythicContext->ActionFacets : SourceTags;
    const auto Weather = ApplyWeather(World, Settings, WeatherTags, MythicContext, FinalDamage);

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
        ReportDodge(*TargetASC, *MythicContext, &OutExecutionOutput);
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

    float Armor = 0.f;
    if (Origin->bArmor) CaptureMagnitude(Statics.Armor, EvaluateParameters, Armor);
    const float MitigationFraction = Origin->bArmor ? TargetArmorMitigation(*TargetASC, Armor) : 0.f;
    const float Share = MythicContext->ActionSnapshot ? MythicContext->ActionShare : 1.f;
    const float Shield = Origin->bShield ? TargetShield(*TargetASC) : 0.f;
    const auto Payment = Recipient.Settle(FinalDamage, MitigationFraction, Settings->MinChipDamage * Share, Shield);
    float ToShield = Payment.Shield;
    float ToHealth = Payment.Health();
#if UE_WITH_CHEAT_MANAGER
    if (Payment.Total > 0.f && SourceASC->IsOwnerActorAuthoritative()) {
        const auto *Attacker = Cast<APawn>(SourceASC->GetAvatarActor());
        const auto *Player = Attacker ? Cast<APlayerController>(Attacker->GetController()) : nullptr;
        const auto *Cheats = Player && Player->GetPawn() == Attacker ? Cast<UMythicCheatManager>(Player->CheatManager) : nullptr;
        if (Cheats && Cheats->IsOneShotEnabled()) {
            AActor *VictimActor = TargetASC->GetAvatarActor();
            const FMythicEntityId VictimEntity = MythicCurrency::ResolveEntityId(VictimActor);
            const APawn *VictimPawn = Cast<APawn>(VictimActor);
            const bool bPlayerControlled = (VictimPawn && VictimPawn->IsPlayerControlled())
                || UMythicCombatRelationshipLibrary::IsPlayerPawn(VictimActor)
                || UMythicCombatRelationshipLibrary::IsPlayerEntity(TargetASC->GetWorld(), VictimEntity);
            if (VictimActor && VictimActor->HasAuthority() && !bPlayerControlled) {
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

    PrepareImpact(*TargetASC, *MythicContext, ToShield, ToHealth, *Origin, Settings->Poise, ForceWeapon, bSecondary);
    EmitPaidDamage(ToShield, ToHealth, OutExecutionOutput);

    // Most blows carry no proc. Skip the multiplier capture and the whole resistance pass in that case.
    const bool bHasStatus = MythicContext->HitIntents.Num() > (MythicContext->IsCriticalHit() ? 1 : 0);
    if (!bHasStatus && !Weather.StatusBonus.IsValid()) return;

    float BuildupMultiplier = 1.f;
    CaptureMagnitude(Statics.StatusBuildupMultiplier, EvaluateParameters, BuildupMultiplier);
    const float PerProc = ComputeBuildupPerProc(Settings->StatusBuildupPerProc, BuildupMultiplier) * Share;
    const bool bAnyStatusResisted = ApplyBuildup(Procs, MythicContext->HitIntents, *Settings, Weather.StatusBonus, Rolls, PerProc,
        [&](const auto &Key) {
            float Resistance = 0.f;
            CaptureMagnitude(Key, EvaluateParameters, Resistance);
            return Resistance;
        },
        [&](const FMythicStatusProc &Proc, float Amount) {
            MythicContext->PendingBuildups.Add({Proc.Meter, Amount});
        });
    if (ToShield <= 0.f && ToHealth <= 0.f && !MythicContext->PendingBuildups.IsEmpty()) {
        // A status-only attack emits no damage modifier, so Life has no settlement callback.
        const auto Gains = MoveTemp(MythicContext->PendingBuildups);
        UMythicAttributeSet_Defense::ReceiveBuildups(*TargetASC, Gains, Spec->GetContext());
    }
    if (bAnyStatusResisted) {
        if (UMythicAbilitySystemComponent *TargetMythicASC = Cast<UMythicAbilitySystemComponent>(TargetASC)) {
            FGameplayCueParameters CueParams;
            if (const AActor *TargetActor = TargetASC->GetAvatarActor()) {
                CueParams.Location = TargetActor->GetActorLocation();
            }
            TargetMythicASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_Resisted, CueParams);
        }
    }
}
