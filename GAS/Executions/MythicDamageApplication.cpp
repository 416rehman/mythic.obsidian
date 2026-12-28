

#include "MythicDamageApplication.h"
#include "GAS/Combat/MythicCombatOutcomes.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicStatContribution.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Mythic.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "AI/MythicTags_AI.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "Engine/GameInstance.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Curves/RealCurve.h"
#include "Engine/World.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicCharacter.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GameFramework/Pawn.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Settings/MythicCombatSettings.h"
#include "MassAbilityAction.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/Executions/MythicDamageCompose.h"
#include "GAS/MythicWeatherCombatRules.h"
#include "GAS/MythicTagComponent.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "Stats/MythicTags_Stats.h"
#include "GAS/Effects/MythicEffect.h"

TRACE_DECLARE_INT_COUNTER(MythicCombatAccepted, TEXT("Mythic/Combat/Accepted"));
TRACE_DECLARE_INT_COUNTER(MythicCombatRefused, TEXT("Mythic/Combat/Refused"));
TRACE_DECLARE_INT_COUNTER(MythicCombatDodged, TEXT("Mythic/Combat/Dodged"));

float FMythicDamageApplication::ApplyChipFloor(float Damage, float MinChipDamage) {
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

float FMythicTargetDamageRules::ElementalMultiplier(float Reduction) const {
    return Origin.bTargetModifiers && FMath::IsFinite(Reduction) ? 1.f - FMath::Clamp(Reduction, 0.f, 1.f) : 1.f;
}

bool FMythicTargetDamageRules::SpendHealth(float Cost, float &Health) const {
    // A price cannot be waived by invincibility, paid with shield or amplified into a lethal wound.
    if (Origin.bInvincibility || Origin.bTargetModifiers || Origin.bArmor || Origin.bShield || Origin.bChip || !(Cost > 0.f)) return false;
    return FMassAbilityCost::TrySpend(Cost, Health, true);
}

FMythicDamagePayment FMythicTargetDamageRules::Settle(float Amount, float ArmorMitigation, float Chip, float Shield) const {
    if (!FMath::IsFinite(Amount) || Amount <= 0.f) return {};
    const float AfterArmor = Origin.bArmor ? Amount * (1.f - FMath::Clamp(ArmorMitigation, 0.f, 1.f)) : Amount;
    const float Total = Origin.bChip ? FMythicDamageApplication::ApplyChipFloor(AfterArmor, Chip) : AfterArmor;
    const float Absorbed = Origin.bShield && FMath::IsFinite(Shield) ? FMath::Clamp(Shield, 0.f, Total) : 0.f;
    return {Total, Absorbed};
}

float FMythicDamageApplication::ComputeBuildupPerProc(float BasePerProc, float SourceMultiplier) {
    return FMath::Max(0.0f, BasePerProc) * FMath::Max(0.0f, SourceMultiplier);
}

float FMythicDamageApplication::ApplySkillDamageBonus(float Damage, bool bIsSkillHit, float BonusSkillDamage) {
    return FMath::Max(0.0f, bIsSkillHit ? Damage * (1.0f + BonusSkillDamage) : Damage);
}

namespace {
TArray<FMythicStatRead> StatReads;

void AppendStats(TConstArrayView<FMythicStat> Stats, EMythicStatSide Side) {
    for (const auto &Stat : Stats) {
        if (Stat.IsValid()) StatReads.Add({Stat, Side});
    }
}
}

const TArray<FMythicStatRead> &FMythicDamageApplication::GetStatReads() {
    if (StatReads.IsEmpty()) {
        const FMythicStat Source[] = {STAT_POWER, STAT_DAMAGE_PER_HIT, STAT_CRITICAL_HIT_CHANCE,
            STAT_CRITICAL_HIT_DAMAGE, STAT_BONUS_SKILL_DAMAGE,
            STAT_BONUS_SWORD_DAMAGE, STAT_BONUS_AXE_DAMAGE, STAT_BONUS_DAGGER_DAMAGE, STAT_BONUS_SICKLE_DAMAGE,
            STAT_BONUS_SPEAR_DAMAGE, STAT_BONUS_HAMMER_DAMAGE, STAT_INCREASED_DAMAGE_TO_ENEMIES_UNDER_STATUS_EFFECTS,
            STAT_BONUS_DAMAGE_TO_SUPERIOR_ENEMIES, STAT_OUTGOING_DAMAGE_MULTIPLIER, STAT_STATUS_BUILDUP_MULTIPLIER};
        const FMythicStat Target[] = {STAT_ARMOR, STAT_DECREASED_DAMAGE_FROM_ENEMIES_UNDER_STATUS_EFFECTS, STAT_DODGE_CHANCE,
            STAT_INCOMING_DAMAGE_MULTIPLIER, STAT_ELEMENTAL_DAMAGE_REDUCTION};
        const auto &Status = UMythicStatusRegistry::GetStats();
        AppendStats(Source, EMythicStatSide::Source);
        AppendStats(Status.Chances, EMythicStatSide::Source);
        AppendStats(Target, EMythicStatSide::Target);
        AppendStats(Status.Resistances, EMythicStatSide::Target);
        const auto &Compose = GetDefault<UMythicCombatSettings>()->DamageCompose;
        AppendStats(Compose.IncreasedBucketAttributes, EMythicStatSide::Source);
        AppendStats(Compose.MoreBucketAttributes, EMythicStatSide::Source);
    }
    return StatReads;
}

#if WITH_EDITOR
void FMythicDamageApplication::ForgetStatReads() {
    StatReads.Reset();
}
#endif

bool FMythicDamageApplication::ReadsFromSource(const FMythicStat &Stat) {
    return GetStatReads().ContainsByPredicate([&](const FMythicStatRead &Read) {
        return Read.Side == EMythicStatSide::Source && Read.Stat == Stat;
    });
}

namespace {
float TargetControl(const UMythicCombatComponent &Target, const FGameplayTagContainer *Tags, const UMythicCombatSettings &Settings, float Factor = 1.f) {
    if (Tags && Tags->HasTag(GAS_DEBUFF_TERRIFIED)) {
        Factor *= UMythicStatusRegistry::GetControlBonusMultiplier(&Target, GAS_DEBUFF_TERRIFIED, Settings.TerrifiedDamageBonus);
    }
    if (Tags && Tags->HasTag(GAS_BUFF_FORTIFY)) Factor *= FMath::Max(0.f, 1.f - Settings.FortifyDamageReduction);
    return Factor;
}

float TargetArmorMitigation(const UMythicCombatComponent &Target, float Armor) {
    const auto *World = Target.GetWorld();
    const auto *State = World ? World->GetGameState<AMythicGameState>() : nullptr;
    return State ? State->GetArmorMitigation(FMath::Max(0.f, Armor)) : 0.f;
}

float TargetShield(const UMythicCombatComponent &Target) {
    return Target.GetShield();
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

float ResolveBlow(const FMythicPoiseRules &Rules, const UMythicCombatComponent &Target,
                  FMythicEffectContext &Context, float Paid) {
    const AActor *Body = Target.GetAvatarActor();
    FVector Direction = MythicCombat::Travel(Context.GetHitResult()).GetSafeNormal();
    if (Direction.IsZero() && Body && Context.GetInstigator()) {
        Direction = (Body->GetActorLocation() - Context.GetInstigator()->GetActorLocation()).GetSafeNormal();
    }
    Context.ResolvedDamage.Direction = Direction;
    return StrikeForce(Rules, Paid, {}, false, Context.ActionFacets, Direction,
        Body ? Body->GetActorForwardVector() : FVector::ZeroVector);
}

void PrepareImpact(FMythicEffectContext &Context, float ShieldPaid, float Force) {
    Context.PendingBuildups.Reset();
    Context.OwnedShieldAbsorption.Reset();
    Context.SetShieldAbsorbed(ShieldPaid);
    Context.ResolvedDamage.Force = Force;
    if (Force > 0.f) Context.PendingBuildups.Add({EMythicStatusMeter::Stagger, Force});
}

void PlayStrikeCue(UMythicCombatComponent *Player, FGameplayTag Cue, const FVector &Location, AActor *Instigator = nullptr) {
    if (Player) Player->ExecuteCue(Cue, FMythicCueParameters(Location, Instigator));
}
}

namespace {
bool AllowsDamageScope(const FMythicEffectSpec &Spec, const FMythicEffectContext *MythicContext,
                       AActor *SourceActor, const UMythicCombatComponent *SourceASC,
                       AActor *TargetActor, const UMythicCombatComponent *TargetASC) {
    if (SourceActor && TargetActor) {
        return FMythicHarmScope::Allows(Spec, SourceActor, TargetActor);
    }
    const UWorld *World = TargetASC ? TargetASC->GetWorld() : nullptr;
    const FMythicEntityId SourceId = SourceActor
        ? MythicCurrency::ResolveEntityId(SourceActor)
        : (MythicContext && MythicContext->StatusSource.IsValid()
               ? MythicContext->StatusSource
               : (SourceASC ? MythicCurrency::ResolveEntityId(SourceASC->GetOwner()) : FMythicEntityId()));
    const FMythicEntityId TargetId = MythicCurrency::ResolveEntityId(
        TargetActor ? TargetActor : (TargetASC ? TargetASC->GetOwner() : nullptr));
    return FMythicHarmScope::Allows(Spec, World, SourceId, TargetId);
}

struct FRecipientDefense {
    float Incoming = 1.f;
    float ArmorMitigation = 0.f;
    float Shield = 0.f;
};

FRecipientDefense EvaluateRecipientDefense(const FMythicEffectSpec &Spec, UMythicCombatComponent &Target,
                                     const FMythicDamageOriginRules &Origin, bool bIncludeShield) {
    const auto &TargetTags = UMythicTagComponent::Read(&Target);
    const auto Read = [&](const FMythicStat &Stat, float Fallback) {
        float Value;
        return Target.ReadStat(Stat, Spec.SourceTags, TargetTags, Value) ? Value : Fallback;
    };
    FRecipientDefense Out;
    if (Origin.bTargetModifiers) {
        Out.Incoming = FMath::Max(0.f, Read(STAT_INCOMING_DAMAGE_MULTIPLIER, 1.f));
        const auto *Context = Spec.Context.Get();
        if (Context) {
            const auto *Status = Context->GetStatusDefinition();
            const auto Type = Status ? Status->StatusType : FGameplayTag{};
            if (GetDefault<UMythicCombatSettings>()->DealsElementalDamage(Type, Context->ActionFacets)) {
                Out.Incoming *= FMythicTargetDamageRules{Origin}.ElementalMultiplier(Read(STAT_ELEMENTAL_DAMAGE_REDUCTION, 0.f));
            }
        }
    }
    if (Origin.bArmor) Out.ArmorMitigation = TargetArmorMitigation(Target, Read(STAT_ARMOR, 0.f));
    if (bIncludeShield && Origin.bShield) Out.Shield = TargetShield(Target);
    return Out;
}
}

bool FMythicDamageApplication::CaptureStatusDefense(const FMythicEffectSpec &Spec, UMythicCombatComponent &Target,
                                                    FMythicStatusSpill &Group) {
    const auto *Origin = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(GAS_HIT_PERIODIC);
    if (!Origin) return false;
    const auto Defense = EvaluateRecipientDefense(Spec, Target, *Origin, false);
    Group.Incoming = Defense.Incoming;
    Group.ArmorMitigation = Defense.ArmorMitigation;
    return FMath::IsFinite(Group.Incoming) && FMath::IsWithinInclusive(Group.ArmorMitigation, 0.f, 1.f);
}

namespace {
FMythicEffectContextHandle ApplyImpact(AActor &Body, FGameplayTag Origin, float Input) {
    auto *Target = UMythicCombatComponent::Find(&Body);
    const auto *World = Body.GetWorld();
    if (!Target || !World || !Body.HasAuthority() || !FMath::IsFinite(Input) || Input <= 0.f) return {};
    const auto *Life = UMythicLifeComponent::FindHealthComponent(&Body);
    const auto Attacker = Life ? Life->ResolveFallSource() : FMythicEntityId{};
    AActor *Source = MythicCombat::FIncidents::ResolveSource(*World, Attacker);
    if (!Source) Source = World->GetGameState();
    const TSubclassOf<UMythicEffect> Effect = GetDefault<UMythicCombatSettings>()->FallDamageEffect.Get();
    if (!Effect) return {};
    const auto Handle = FMythicEffectContextHandle::Make();
    Handle.AddInstigator(Source, nullptr);
    Handle.Get()->DamageOrigin = Origin;
    Handle.Get()->StatusSource = Attacker;
    FMythicEffectSpec Spec(*Effect.GetDefaultObject(), Handle, 1.f);
    Spec.Supplied.Add(GAS_SETBYCALLER_GENERIC, Input);
    FMythicDamageApplication::ExecuteTargetDamage(Spec, Target, GAS_SETBYCALLER_GENERIC);
    return Handle;
}
}

void FMythicDamageApplication::ApplyLanding(AMythicCharacter &Body, float Speed) {
    if (!Body.HasAuthority()) return;
    const auto &Curve = GetDefault<UMythicCombatSettings>()->FallCurve;
    const auto Handle = !Curve.IsEmpty() && Speed > Curve[0].Speed ? ApplyImpact(Body, GAS_HIT_FALL, Speed)
                                                                  : FMythicEffectContextHandle();
    const auto *Context = Handle.Get();
    Body.OnFallDamageResolved.Broadcast(Speed, Context ? Context->ResolvedDamage.Attempted : 0.f,
                                        !Context || !Context->ResolvedDamage.bAccepted);
}

void FMythicDamageApplication::ApplyWorldBoundary(AActor &Body, float Health) {
    ApplyImpact(Body, GAS_HIT_ENVIRONMENT_KILLZ, Health);
}

bool FMythicDamageApplication::ExecuteTargetDamage(const FMythicEffectSpec &Spec, UMythicCombatComponent *Target,
        FGameplayTag Magnitude) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicDamageApplication_Fixed);
    auto *Context = Spec.Context.Get();
    if (!Target || !Target->IsOwnerActorAuthoritative() || !Spec.Def || !Context) return false;

    const auto *Definition = Context->GetStatusDefinition();
    if (Magnitude == GAS_SETBYCALLER_STATUS_DAMAGE) {
        if (!Definition || Context->DamageOrigin != GAS_HIT_PERIODIC || Spec.Context.GetSourceObject() != Definition
            || Spec.Def->GetClass() != Definition->EffectToApply.Get()) return false;
    } else {
        if (Definition || Context->DamageOrigin == GAS_HIT_PERIODIC || Spec.Def->Lifetime != EMassEffectLifetime::Instant
            || (Context->DamageOrigin == GAS_HIT_SELF && FMythicEffectContext::FindSource(Spec.Context) != Target)) return false;
    }

    // The persistent spec owns many pulses. A rejected pulse cannot retain a previous payment.
    Context->ResolvedDamage = {};
    Context->SetShieldAbsorbed(0.f);
    Context->OwnedShieldAbsorption.Reset();
    const auto *SourceASC = FMythicEffectContext::FindSource(Spec.Context);
    if (!AllowsDamageScope(Spec, Context, Context->GetInstigator(), SourceASC, Target->GetAvatarActor(), Target)) {
        return false;
    }

    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings.DamageOrigins.Find(Context->DamageOrigin);
    if (!Origin) return false;
    const FMythicTargetDamageRules Recipient{*Origin};
    const auto &Tags = UMythicTagComponent::Read(Target);
    float Aggregate = Spec.Read(Magnitude);
    if (Context->DamageOrigin == GAS_HIT_FALL) {
        auto *Body = Cast<AMythicCharacter>(Target->GetAvatarActor());
        if (!Body || Spec.Def->GetClass() != Settings.FallDamageEffect.Get()) return false;
        const float Factor = Target->GetStat(STAT_FALL_DAMAGE_TAKEN);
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
    const bool bStaggers = Origin->bCanStagger && !Tags.HasTag(GAS_BUFF_POISE_GRACE);
    PrepareImpact(*Context, Payment.Shield, bStaggers ? ResolveBlow(Settings.Poise, *Target, *Context, Payment.Total) : 0.f);
    const FMythicDamageInput Input{Spec.Context, Spec.SourceTags, Spec.TargetTags, Spec.Def};
    return DeliverDamage(*Target, Input, Defense.Shield, Payment, [&] {
        return AllowsDamageScope(Spec, Context, Context->GetInstigator(), SourceASC, Target->GetAvatarActor(), Target);
    });
}

bool FMythicDamageApplication::DeliverDamage(UMythicCombatComponent &Target, const FMythicDamageInput &Input,
        float Shield, const FMythicDamagePayment &Payment, TFunctionRef<bool()> StillAllowed) {
    if (Target.IsDead()) return false;
    if (Payment.Shield > 0.f) {
        auto *Avatar = Target.GetAvatarActor();
        const auto *Body = Target.BoundLife.Get();
        const auto Id = Body ? Body->GetBoundEntityId() : FMythicEntityId{};
        if (!Target.ApplyShieldChange(Shield, Shield - Payment.Shield, Input.Context)) return false;
        // Shield listeners may replace the body or change who can harm it.
        if (!IsValid(&Target) || !IsValid(Avatar) || Target.GetAvatarActor() != Avatar || Target.BoundLife.Get() != Body
            || (Body && Body->GetBoundEntityId() != Id) || !StillAllowed()) return true;
    }
    float Wound = Payment.Health();
    TArray<FMythicTalentBurst> Bursts;
    TArray<TWeakObjectPtr<UTalentFragment>, TInlineAllocator<1>> Changed;
    auto *Avatar = Target.GetAvatarActor();
    const auto *Context = Input.Context.Get();
    if (Context && Wound > 0.f && FMythicTriggerState::CanStore(Context->DamageOrigin)
        && Context->GetCauseOrigin() != GAS_HIT_TALENT) {
        for (auto Weak : Target.GetWornTalents()) {
            if (auto *Powers = Weak.Get(); Powers && Powers->StoreDamage(Wound, Bursts)) Changed.Add(Weak);
        }
    }
    Target.ReceiveDamage(Input, Wound);
    for (const auto &Burst : Bursts) {
        if (IsValid(&Target) && Target.GetAvatarActor() == Avatar) Burst.Release(Target);
    }
    for (auto Weak : Changed) {
        if (auto *Powers = Weak.Get()) Powers->NotifyMeterChanged();
    }
    return true;
}

void FMythicDamageApplication::CaptureActionAttributes(const UMythicCombatComponent *System, FMythicAbilityActionSource &Out) {
    Out.CaptureSourceAttributes(System, GetStatReads());
}

namespace {
/** SourceState holds the attacker's conditions alone, without the tags of the action. */
float ComposeStrike(float FinalDamage, const UMythicCombatSettings &Rules, const FMythicTargetDamageRules &Recipient,
        const FMythicStrikeStats &From, const FGameplayTagContainer &SourceState, const FMythicStrikeStats &To,
        float Control, bool bCritical, float BonusDamageMultiplier) {
    const auto CurveBonus = [&Rules](const FMythicStat &Stat, float RawBonus) {
        return FMythicStatDiminishingRules::ApplyToBonus(Rules.StatDiminishing, Stat, RawBonus);
    };
    if (bCritical) {
        FinalDamage = FMath::Max(0.f, FinalDamage * CurveBonus(STAT_CRITICAL_HIT_DAMAGE, From.Read(STAT_CRITICAL_HIT_DAMAGE)));
    }
    if (BonusDamageMultiplier != 1.f) FinalDamage = FMath::Max(0.f, FinalDamage * BonusDamageMultiplier);
    FinalDamage *= FMath::Max(0.f, From.Read(STAT_OUTGOING_DAMAGE_MULTIPLIER));
    FinalDamage = Recipient.Origin.bTargetModifiers
        ? Recipient.Scale(FinalDamage, To.Read(STAT_INCOMING_DAMAGE_MULTIPLIER), Control) : FinalDamage * Control;

    const auto AddBonus = [&](const FMythicStat &Stat) {
        const float Bonus = From.Read(Stat);
        if (Bonus != 0.0f) FinalDamage = FMath::Max(0.0f, FinalDamage * CurveBonus(Stat, Bonus));
    };
    if (To.Tags.HasTag(GAS_DEBUFF)) AddBonus(STAT_INCREASED_DAMAGE_TO_ENEMIES_UNDER_STATUS_EFFECTS);
    if (SourceState.HasTag(GAS_DEBUFF)) {
        const float Decrease = To.Read(STAT_DECREASED_DAMAGE_FROM_ENEMIES_UNDER_STATUS_EFFECTS);
        if (Decrease > 0.0f) FinalDamage = FMath::Max(0.0f, FinalDamage * FMath::Max(0.0f, 1.0f - Decrease));
    }
    if (From.Tags.HasTag(GAS_ABILITY_TYPE_SKILL)) AddBonus(STAT_BONUS_SKILL_DAMAGE);

    static const auto SuperiorTiers = FGameplayTagContainer::CreateFromArray(
        TArray<FGameplayTag>{AI_TIER_SUPERIOR, AI_TIER_ELITE, AI_TIER_CHAMPION, AI_TIER_BOSS});
    if (To.Tags.HasAny(SuperiorTiers)) AddBonus(STAT_BONUS_DAMAGE_TO_SUPERIOR_ENEMIES);

    const auto &Compose = Rules.DamageCompose;
    if (!Compose.IsConfigured()) return FinalDamage;
    float Increased = 0.0f;
    for (const auto &Stat : Compose.IncreasedBucketAttributes) {
        if (Stat.IsValid()) Increased += From.Read(Stat);
    }
    TArray<float, TInlineAllocator<8>> More;
    for (const auto &Stat : Compose.MoreBucketAttributes) {
        if (Stat.IsValid()) More.Add(From.Read(Stat));
    }
    return FMath::Max(0.0f, FMythicDamageComposer::ComposeDamage(FinalDamage, Increased, More, Compose.MoreStackCap));
}

FMythicWeatherCombatRules::FResult ApplyWeather(const UWorld *World, const UMythicCombatSettings *Settings,
        const FGameplayTagContainer *Tags, const FGameplayTagContainer &Intents, float &FinalDamage) {
    FMythicWeatherCombatRules::FResult Weather;
    if (World && Settings->WeatherCombat.IsConfigured()) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_Weather);
        if (const auto *Environment = World->GetSubsystem<UMythicEnvironmentSubsystem>()) {
            const auto Sky = Environment->GetWeather();
            if (Sky.IsValid()) {
                Weather = FMythicWeatherCombatRules::Resolve(Settings->WeatherCombat.Mods, Sky, Tags, &Intents);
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

bool FMythicDamageApplication::ValidateWeapon(const UObject *Source, const FGameplayTagContainer &Tags, bool &bSecondary) {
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
        TFunctionRef<float(const FMythicStat &)> Read) {
    const float Damage = Action.bScaleWithPrimaryStats
        ? FMythicStatContributionRules::ApplyToBase(Settings.StatContributions.Contributions,
            STAT_DAMAGE_PER_HIT, Action.Damage, Read)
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

bool FMythicDamageApplication::ResolveMassStrike(const UWorld &World, const FMythicWeaponStrike &Strike,
        FMythicStrikeResult &Result) {
    Result = {};
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const auto *Origin = Settings.DamageOrigins.Find(Strike.Source.Origin);
    if (!Origin || !Strike.Rolls.IsValid()) return false;
    const FMythicTargetDamageRules Recipient{*Origin};
    const auto ReadStat = [&](const FMythicStat &Attribute) { return Strike.Source.Read(Attribute, Strike.Target.Tags); };
    const FMythicStrikeStats From{Strike.Source.Tags, ReadStat};
    const auto &To = Strike.Target;
    if (Recipient.Blocks(To.Tags.HasTag(GAS_BUFF_INVINCIBLE))) return false;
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
        if (!MythicCombat::ResolveWeaponDamageProjection(From.Read(STAT_DAMAGE_PER_HIT), Strike.Source.Weapon, From.Read, Weapon)) return false;
        Roll = Rolls.Damage(Weapon.EffectiveMinimumDamage, Weapon.EffectiveMaximumDamage);
    }
    const auto *Registry = World.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto Procs = Registry->GetOnHit();
    if (Strike.Source.Intents) Result.Intents = *Strike.Source.Intents;
    if ((Action || !Strike.Source.Intents)
        && !FMythicDamageCalculation::ResolveIntentTags(Action ? Action->Rolls : Strike.Rolls, Procs,
            Strike.Source.Overrides, Result.Intents, From.Read)) return false;
    if (auto *Outcomes = FMythicCombatOutcomes::Find(&World)) {
        Outcomes->Decide(World, {Strike.Source.Id, SourceState}, {Strike.TargetId, To.Tags}, Strike.Source.Location, Strike.Recipient,
            &Strike.Trace, Strike.Source.Facets, Strike.Source.Origin, Result.Intents, Strike.Source.Overrides);
    }
    Result.bCritical = Result.Intents.HasTagExact(GAS_HIT_CRITICAL);
    float Control = Strike.Control * Strike.Source.Control;
    if (SourceState.HasTag(GAS_BUFF_RAGE)) Control *= 1.f + Settings.RageDamageBonus;
    if (Origin->bTargetModifiers && To.Tags.HasTag(GAS_BUFF_FORTIFY)) Control *= FMath::Max(0.f, 1.f - Settings.FortifyDamageReduction);
    if (Origin->bTargetModifiers && Settings.DealsElementalDamage({}, Strike.Source.Facets)) {
        Control *= Recipient.ElementalMultiplier(To.Read(STAT_ELEMENTAL_DAMAGE_REDUCTION));
    }
    float Amount = ComposeStrike(Roll, Settings, Recipient, From, SourceState, To, Control, Result.bCritical, Strike.Source.Bonus);
    const auto Weather = ApplyWeather(&World, &Settings, Action ? &Strike.Source.Facets : &From.Tags, Result.Intents, Amount).StatusBonus;
    if (!FMath::IsFinite(Amount)) return false;
    Result.Attempted = Amount;
    const float Dodge = MythicCombat::ClampProbability(To.Read(STAT_DODGE_CHANCE), Settings.MaxDodgeChance);
    Result.bDodged = MythicCombat::RollSucceeds(Dodge, Rolls.Roll(MythicCombat::ERollLane::Dodge));
    if (Result.bDodged) return true;
    const auto *State = World.GetGameState<AMythicGameState>();
    const float Mitigation = Origin->bArmor && State ? State->GetArmorMitigation(FMath::Max(0.f, To.Read(STAT_ARMOR))) : 0.f;
    Result.Payment = Recipient.Settle(Amount, Mitigation, Settings.MinChipDamage * Share, Strike.Shield);
    if (Weather.IsValid() || Result.Intents.Num() > (Result.bCritical ? 1 : 0)) {
        const float AmountPerProc = ComputeBuildupPerProc(Settings.StatusBuildupPerProc, From.Read(STAT_STATUS_BUILDUP_MULTIPLIER)) * Share;
        Result.bResisted = ApplyBuildup(Procs, Result.Intents, Settings, Weather, Rolls, AmountPerProc, To.Read,
            [&](const FMythicStatusProc &Proc, float Gain) { Result.Buildups.Add({Proc.Meter, Gain}); });
    }
    if (Origin->bCanStagger && !To.Tags.HasTag(GAS_BUFF_POISE_GRACE)) {
        Result.Force = StrikeForce(Settings.Poise, Result.Payment.Total, Weapon.WeaponClassTag, Strike.Source.bSecondary,
            Strike.Source.Facets, MythicCombat::Travel(&Strike.Trace).GetSafeNormal(), Strike.Recipient.GetRotation().GetForwardVector());
    }
    return true;
}

bool FMythicDamageApplication::ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Attack,
        const FHitResult &Hit, const MythicMassCombat::FReceipt &Attacker, MythicMassCombat::FReceipt &Out) {
    auto *ASC = UMythicCombatComponent::Find(&Target);
    if (!ASC || ASC->GetAvatarActor() != &Target || !ASC->IsOwnerActorAuthoritative() || !Attacker.Key.IsValid()) return false;
    const auto Handle = FMythicEffectContextHandle::Make();
    auto *Context = Handle.Get();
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
    Handle.AddHitResult(Hit);
    if (!Strike(*ASC, Attack, Handle)) return false;
    const auto &Result = Context->ResolvedDamage;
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

bool FMythicDamageApplication::Strike(UMythicCombatComponent &Target, const MythicMassCombat::FAttack &Attack,
        const FMythicEffectContextHandle &Handle) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageApplication);
    auto *Context = Handle.Get();
    auto *Avatar = Target.GetAvatarActor();
    const auto *Trace = Handle.GetHitResult();
    if (!Context || !Avatar || !Trace || !Target.IsOwnerActorAuthoritative()) return false;
    Context->ResolvedDamage = {};
    const auto Id = MythicCombat::FIncidents::Identify(*Avatar);
    const auto &World = *Avatar->GetWorld();
    auto *SourceASC = FMythicEffectContext::FindSource(Handle);
    const TWeakObjectPtr<AActor> Attacker = SourceASC ? SourceASC->GetAvatarActor() : nullptr;
    const auto Allowed = [&] {
        return Attacker.IsValid() ? FMythicHarmScope::Allows(Handle, Attacker.Get(), Avatar)
            : FMythicHarmScope::Allows(Handle, &World, Attack.Id, Id);
    };
    if (!Allowed()) {
        TRACE_COUNTER_INCREMENT(MythicCombatRefused);
        return false;
    }
    FGameplayTagContainer SourceTags = Attack.Tags;
    SourceTags.AppendTags(Attack.Facets);
    SourceTags.AppendTags(Attack.Weapon);
    FGameplayTagContainer TargetTags = UMythicTagComponent::Read(&Target);
    const FMythicDamageInput Input{Handle, SourceTags, TargetTags};
    const auto Stats = Target.GetStats();
    const auto Read = [&](const FMythicStat &Key) {
        float Value = 0.f;
        return Stats->Read(Key, SourceTags, TargetTags, Value) ? Value : Target.GetStat(Key);
    };
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    const float Control = TargetTags.HasTag(GAS_DEBUFF_TERRIFIED)
        ? UMythicStatusRegistry::GetControlBonusMultiplier(&Target, GAS_DEBUFF_TERRIFIED, Settings.TerrifiedDamageBonus) : 1.f;
    const float Shield = TargetShield(Target);
    const FMythicStrikeStats Defense{TargetTags, Read};
    FMythicStrikeResult Impact;
    if (!ResolveMassStrike(World, {Attack, Defense, Context->HitRolls, *Trace, Id, Avatar->GetActorTransform(), Shield, Control}, Impact)) {
        TRACE_COUNTER_INCREMENT(MythicCombatRefused);
        return false;
    }
    TRACE_COUNTER_INCREMENT(MythicCombatAccepted);
    Context->HitIntents = MoveTemp(Impact.Intents);
    Context->ResolvedDamage.bAccepted = true;
    Context->ResolvedDamage.Attempted = Impact.Attempted;
    if (Impact.bDodged) {
        TRACE_COUNTER_INCREMENT(MythicCombatDodged);
        Context->SetDodged(true);
        Context->ResolvedDamage.bDodged = true;
        const auto *Pawn = Cast<APawn>(Avatar);
        if (auto *Player = Pawn ? Cast<AMythicPlayerController>(Pawn->GetController()) : nullptr) Player->ClientShowDodge();
        return true;
    }
    Context->ResolvedDamage.Direction = MythicCombat::Travel(Trace).GetSafeNormal();
    PrepareImpact(*Context, Impact.Payment.Shield, Impact.Force);
    const bool bDamages = Impact.Attempted > 0.f;
    if (bDamages && Impact.bCritical) {
        PlayStrikeCue(SourceASC, TAG_GameplayCue_Combat_Crit, Trace->ImpactPoint, Attacker.Get());
    }
    if (Impact.bResisted) PlayStrikeCue(&Target, TAG_GameplayCue_Combat_Resisted, Avatar->GetActorLocation());
    if (Impact.Payment.Total > 0.f) {
        Context->PendingBuildups.Append(Impact.Buildups);
        if (!DeliverDamage(Target, Input, Shield, Impact.Payment, Allowed)) return false;
    } else if (!Impact.Buildups.IsEmpty()) {
        Target.ReceiveBuildups(Impact.Buildups, Handle);
    }
    // Shield, health and status listeners can replace the body before the hit cue plays.
    if (bDamages && IsValid(&Target) && IsValid(Avatar) && Target.GetAvatarActor() == Avatar) {
        Target.ExecuteCue(TAG_GameplayCue_Damage_Hit, FMythicCueParameters(Handle));
    }
    return true;
}
