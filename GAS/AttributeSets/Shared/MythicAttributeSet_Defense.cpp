
#include "MythicAttributeSet_Defense.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "GameplayEffectExtension.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/Pawn.h"
#include "Player/MythicPlayerController.h"
#include "NativeGameplayTags.h"
#include "Engine/GameInstance.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "GAS/MythicTags_GAS.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameplayEffectAggregator.h"
#include "MassAbilityStatSnapshot.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "AI/MythicTags_AI.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Mass/MythicMassRowEvents.h"

namespace {
    int32 ResolveTargetTierInt(const UAbilitySystemComponent *ASC) {
        if (!ASC) {
            return -1;
        }
        for (const FGameplayTag &T : ASC->GetOwnedGameplayTags()) {
            const int32 TierInt = GetAITierInt(T);
            if (TierInt > 0) {
                return TierInt;
            }
        }
        return -1;
    }

    FMythicCcEscalationConfig ControlRules(const UAbilitySystemComponent *ASC) {
        return FMythicCrowdControlRules::ConfigForTier(GetDefault<UMythicCombatSettings>()->CcEscalationByTier, ResolveTargetTierInt(ASC));
    }
}

UE_DEFINE_GAMEPLAY_TAG(TAG_Status_Type_Burn, "Status.Type.Burn");
UE_DEFINE_GAMEPLAY_TAG(TAG_Status_Type_Poison, "Status.Type.Poison");
UE_DEFINE_GAMEPLAY_TAG(TAG_Status_Type_Bleed, "Status.Type.Bleed");
UE_DEFINE_GAMEPLAY_TAG(TAG_Status_Type_Slow, "Status.Type.Slow");
UE_DEFINE_GAMEPLAY_TAG(TAG_Status_Type_Freeze, "Status.Type.Freeze");
UE_DEFINE_GAMEPLAY_TAG(TAG_Status_Type_Stun, "Status.Type.Stun");
UE_DEFINE_GAMEPLAY_TAG(TAG_Status_State_Poisoned, "Status.State.Poisoned");
UE_DEFINE_GAMEPLAY_TAG(TAG_Reaction_ExplosiveToxin, "Reaction.ExplosiveToxin");

UMythicAttributeSet_Defense::UMythicAttributeSet_Defense() {
    InitIncomingDamageMultiplier(1.0f);
    InitBleedBuildup(1.f);
    InitPoisonBuildup(1.f);
    InitFallDamageTaken(1.0f);
    InitPoise(GetDefault<UMythicCombatSettings>()->BasePoise);
}

FMassAbilityResourceSample UMythicAttributeSet_Defense::GetShieldSample() const {
    if (const auto *Body = BoundLife.Get()) return Body->GetShieldSample();
    FMassAbilityResourceSample Sample;
    Sample.Maximum = GetMaxShield();
#if WITH_DEV_AUTOMATION_TESTS
    Sample.Value = UnboundTestShield;
#endif
    return Sample;
}

float UMythicAttributeSet_Defense::GetShield() const {
    const auto Sample = GetShieldSample();
    return Sample.PerSecond != 0.f ? Sample.Read(UMythicClockSubsystem::Now(*GetWorld())) : Sample.Value;
}

bool UMythicAttributeSet_Defense::SetShield(float Value, const FGameplayEffectContextHandle &Context) {
    if (auto *Body = BoundLife.Get()) return Body->CommitShield(Value, Context);
#if WITH_DEV_AUTOMATION_TESTS
    if (!FMath::IsFinite(Value)) return false;
    const float Before = UnboundTestShield;
    UnboundTestShield = FMath::Clamp(Value, 0.f, GetMaxShield());
    if (Before > UnboundTestShield) {
        if (auto *ASC = Cast<UMythicAbilitySystemComponent>(GetOwningAbilitySystemComponent())) {
            ASC->SettleShieldLoss(Before, UnboundTestShield, Context);
        }
    }
    return true;
#else
    return false;
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
void UMythicAttributeSet_Defense::SeedShield(UAbilitySystemComponent &System, float Value, const FGameplayEffectContextHandle &Context) {
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(System.GetSet<UMythicAttributeSet_Defense>());
    check(Defense);
    Defense->SetShield(Value, Context);
}
#endif

TConstArrayView<FGameplayAttribute> UMythicAttributeSet_Defense::GetStateAttributes() const {
    static const FGameplayAttribute State[] = { GetShieldChangeAttribute() };
    return State;
}

FMythicAttributeLimits UMythicAttributeSet_Defense::GetFixedLimits(const FGameplayAttribute &Attribute) const {
    if (Attribute == GetMaxShieldAttribute()) return {TEXT("non-negative"), 0.f, MAX_flt, true, 0.f};
    if (Attribute == GetDodgeChanceAttribute()) return {TEXT("probability"), 0.f, 1.f};
    if (Attribute == GetDecreasedDamageFromEnemiesUnderStatusEffectsAttribute()
        || UMythicStatusRegistry::ProcAttributes(EGameplayEffectAttributeCaptureSource::Target).Contains(Attribute)) {
        return {TEXT("fraction"), 0.f, 1.f};
    }
    if (Attribute == GetBleedBuildupAttribute() || Attribute == GetPoisonBuildupAttribute()
        || Attribute == GetArmorAttribute() || Attribute == GetPoiseAttribute()
        || Attribute == GetIncomingDamageMultiplierAttribute() || Attribute == GetFallDamageTakenAttribute()) {
        return {TEXT("non-negative")};
    }
    return {};
}

bool UMythicAttributeSet_Defense::ProjectShieldCapacity(UAbilitySystemComponent &System, float Extra, float &Out) {
    const auto Rule = CaptureCombatStat(System, GetMaxShieldAttribute());
    if (!Rule) return false;
    // Capacity joins the base before any percentage, override or minimum is applied.
    const float Base = Rule->GetBase() + Extra;
    float Value;
    if (!Rule->Evaluate({}, {}, Value, &Base)) return false;
    Out = FMath::Max(0.f, Value);
    return true;
}

void UMythicAttributeSet_Defense::PreAttributeChange(const FGameplayAttribute &Attribute, float &NewValue) {
    Super::PreAttributeChange(Attribute, NewValue);
    // Stat previews can evaluate an attribute set without a character.
    if (Attribute != GetMaxShieldAttribute() || !Cast<AActor>(GetOuter())) return;
    if (auto *System = Cast<UMythicAbilitySystemComponent>(GetOwningAbilitySystemComponent())) {
        const float Extra = System->ExtraShieldCapacity();
        if (Extra > 0.f) ensure(ProjectShieldCapacity(*System, Extra, NewValue));
    }
}

void UMythicAttributeSet_Defense::PostAttributeChange(const FGameplayAttribute& Attribute,float OldValue,float NewValue) {
    if (Attribute == GetMaxShieldAttribute()) {
#if WITH_DEV_AUTOMATION_TESTS
        if (!BoundLife.IsValid() && UnboundTestShield > NewValue) SetShield(NewValue);
#endif
        VitalChanged(EMythicVital::Shield, false, OldValue);
    }
    else if (Attribute == GetShieldRegenRateAttribute()) VitalChanged(EMythicVital::Shield, false);
    else if (Attribute == GetHealthRegenRateAttribute()) VitalChanged(EMythicVital::Health, false);
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
}

bool UMythicAttributeSet_Defense::PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) {
    if (!Super::PreGameplayEffectExecute(Data)) {
        return false;
    }
    auto &Modifier = Data.EvaluatedData;
    if (Modifier.Attribute == GetShieldChangeAttribute()) {
        if (!Data.Target.IsOwnerActorAuthoritative() || !FMath::IsFinite(Modifier.Magnitude)) return false;
        return !UMythicAttributeSet_Life::ModifierLowersPool(Modifier, GetShield())
            || FMythicHarmScope::Allows(Data.EffectSpec, Data.EffectSpec.GetContext().GetOriginalInstigator(), Data.Target.GetAvatarActor());
    }
    return true;
}

void UMythicAttributeSet_Defense::PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) {
    Super::PostGameplayEffectExecute(Data);
    const auto &Mod = Data.EvaluatedData;
    if (Mod.Attribute == GetShieldChangeAttribute()) {
        SetShieldChange(0.f);
        const float Before = GetShield();
        const float Result = FAggregator::StaticExecModOnBaseValue(Before, Mod.ModifierOp, Mod.Magnitude);
        ApplyShieldChange(Before, Result, Data.EffectSpec.GetContext());
    }
}

bool UMythicAttributeSet_Defense::ApplyShieldChange(float Before, float After, const FGameplayEffectContextHandle &Context) {
    auto *Target = GetOwningAbilitySystemComponent();
    auto *Pawn = Target && Before > 0.f && After <= 0.f ? Cast<APawn>(Target->GetAvatarActor()) : nullptr;
    if (!SetShield(After, Context)) return false;
    if (IsValid(Pawn) && IsValid(Target) && Pawn == Target->GetAvatarActor()) {
        if (auto *PC = Cast<AMythicPlayerController>(Pawn->GetController())) PC->ClientShowShieldBroken();
    }
    return true;
}

void UMythicAttributeSet_Defense::ReceiveBuildups(UAbilitySystemComponent &Target, TConstArrayView<FMythicBuildup> Gains,
                                                 const FGameplayEffectContextHandle &Handle) {
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(Target.GetSet<UMythicAttributeSet_Defense>());
    if (!Defense || !Target.IsOwnerActorAuthoritative()) return;
    const auto *Avatar = Target.GetAvatarActor();
    const auto *Life = Defense->BoundLife.Get();
    const auto Subject = Life ? Life->GetBoundEntityId() : FMythicEntityId{};
    for (const auto &Gain : Gains) {
        // Reactions can retire the recipient before the next status is delivered.
        if (!IsValid(Avatar) || Avatar != Target.GetAvatarActor() || Defense->BoundLife.Get() != Life
            || (Life && Life->GetBoundEntityId() != Subject)) break;
        Defense->ReceiveBuildup(Gain.Meter, Gain.Amount, Handle);
    }
}

void UMythicAttributeSet_Defense::ReceiveBuildup(EMythicStatusMeter Meter, float Amount, const FGameplayEffectContextHandle &Handle) {
    auto *TargetASC = GetOwningAbilitySystemComponent();
    if (!TargetASC || !TargetASC->IsOwnerActorAuthoritative() || !(Amount > 0.f) || Meter >= EMythicStatusMeter::None
        || TargetASC->HasMatchingGameplayTag(GAS_STATE_DOWNED) || TargetASC->HasMatchingGameplayTag(GAS_STATE_DEAD)) return;
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    const bool bPoise = Meter == EMythicStatusMeter::Stagger;
    if (bPoise && (!Context || !Context->ResolvedDamage.bCanStagger || Context->ResolvedDamage.bKilled
        || bBreakingPoise || TargetASC->HasMatchingGameplayTag(GAS_BUFF_POISE_GRACE))) return;

    const auto *World = TargetASC->GetWorld();
    const auto *Game = World ? World->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Definition = Registry ? Registry->FindStatusByMeter(Meter) : nullptr;
    const auto *Current = GetMeters();
    if (!Definition || !Current) return;
    const double Now = UMythicClockSubsystem::Now(*World);
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    const auto &Rules = Settings->Poise;
    float Threshold;
    if (bPoise) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ResolvePoise);
        const auto *Life = BoundLife.Get();
        const float Strain = Life ? Life->ReadEncounterStrain(Now) : 0.f;
        Threshold = Rules.Threshold(GetPoise(), GetStrength(), GetArmor(), Strain, TargetASC->GetOwnedGameplayTags());
    } else {
        // Resistance already gates the proc. Only the attacker's threshold bonus applies here.
        float Reduction = 0.f;
        if (Context && (Context->MassSource || Context->HitBases || (Context->ActionSnapshot && Context->ActionSnapshot->Source))) {
            UMythicStatusRegistry::TryReadApplierStat(Handle.GetOriginalInstigator(),
                UMythicAttributeSet_Offense::GetStatusThresholdReductionAttribute(), Reduction, Handle);
        } else if (const auto *Source = Handle.GetInstigatorAbilitySystemComponent()) {
            if (const auto *Offense = Source->GetSet<UMythicAttributeSet_Offense>()) Reduction = Offense->GetStatusThresholdReduction();
        }
        Threshold = ComputeBuildupThreshold(Reduction);
    }
    const bool bHardCC = Definition->bHardCrowdControl;
    const bool bImmune = bHardCC && TargetASC->HasMatchingGameplayTag(GAS_IMMUNE_HARDCC);
    float EffectiveThreshold = Threshold;
    if (bHardCC && !bImmune) {
        const auto Trigger = FMythicCrowdControlRules::ResolveCcTrigger(
            CcHardTrackStates.FindRef(Definition->StatusType), ControlRules(TargetASC), Now);
        EffectiveThreshold *= Trigger.EffectiveThresholdMultiplier;
    }

    const auto &Scale = Definition->IncomingBuildupMultiplier;
    const float Multiplier = Scale.IsValid() ? TargetASC->GetNumericAttribute(Scale) : 1.f;
    float Points = Current->Read(Meter, Now);
    const auto Result = FMythicStatusMeters::Accumulate(Points, Amount, Multiplier, EffectiveThreshold, bPoise);
    if (Result == FMythicStatusMeters::EResult::Ignored) return;
    // A break can synchronously fire another hit from the same target's passives.
    const bool bTriggered = Result == FMythicStatusMeters::EResult::Triggered;
    TGuardValue<bool> Breaking(bBreakingPoise, bBreakingPoise || (bPoise && bTriggered));
    auto Next = *Current;
    Next.Write(Meter, Points, Now, Settings->StatusBuildupDecayPerSecond, EffectiveThreshold);
    PublishMeters(Next);
    if (!bTriggered) {
        if (bPoise) {
            if (AActor *Avatar = TargetASC->GetAvatarActor()) {
                MythicMassRowEvents::RecordForActor(*Avatar, EMythicMassRowEventKind::Flinch);
            }
        }
        return;
    }
    if (bImmune) {
        UMythicStatusRegistry::PlayStatusCue(TargetASC, TAG_GameplayCue_Combat_Immune);
        return;
    }

    AActor *Instigator = Handle.GetInstigator();
    AActor *Causer = Handle.GetEffectCauser();
    float Duration = 0.f;
    bool bBuckle = false;
    if (bPoise) {
        const auto *Grace = Registry->FindStatus(GAS_STATUS_POISE_GRACE);
        if (!Grace || !Definition->bHardCrowdControl || !Context) return;
        const auto *Pawn = Cast<APawn>(TargetASC->GetAvatarActor());
        bBuckle = GetDefault<UMythicDecisionSettings>()->Utility.BucklesOnBreak(
            Pawn && !Pawn->IsPlayerControlled(), TargetASC->HasMatchingGameplayTag(GAS_STATE_EXHAUSTED),
            Context->ResolvedDamage.Force, EffectiveThreshold, Rules.HeavyBand);
        Duration = bBuckle ? Rules.HeavySeconds : Rules.BriefSeconds;
        // Admit recovery first. A full spill budget must never leave an unprotected break.
        if (!UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Grace, Instigator, Causer,
                                                      Duration + Rules.GraceSeconds, Handle)) return;
    }
    const bool bApplied = UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Definition, Instigator, Causer, Duration, Handle);
    if (bPoise && bApplied) {
        if (auto *Life = BoundLife.Get()) Life->AddEncounterStrain(Rules.BreakStrain, UMythicClockSubsystem::Now(*World));
        if (AActor *Avatar = TargetASC->GetAvatarActor()) {
            MythicMassRowEvents::RecordForActor(*Avatar, EMythicMassRowEventKind::Stagger, bBuckle ? 1 : 0, Duration);
        }
    }
}

bool UMythicAttributeSet_Defense::TryAdmitHardCrowdControl(FGameplayTag Status, AActor *Instigator, AActor *Causer) {
    auto *ASC = GetOwningAbilitySystemComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative() || !GetWorld()) return false;
    if (!ASC->HasMatchingGameplayTag(GAS_IMMUNE_HARDCC)) {
        const auto Config = ControlRules(ASC);
        const auto Trigger = FMythicCrowdControlRules::ResolveCcTrigger(CcHardTrackStates.FindRef(Status),
            Config, UMythicClockSubsystem::Now(*GetWorld()));
        if (!Trigger.bGrantImmunity) {
            CcHardTrackStates.Add(Status, Trigger.NextState);
            return true;
        }
        CcHardTrackStates.Remove(Status);
        auto Context = ASC->MakeEffectContext();
        Context.AddInstigator(Instigator, Causer);
        GrantControlImmunity(*ASC, Config.ImmuneSeconds, Context);
    }
    UMythicStatusRegistry::PlayStatusCue(ASC, TAG_GameplayCue_Combat_Immune);
    return false;
}

bool UMythicAttributeSet_Defense::GrantControlImmunity(UAbilitySystemComponent &ASC, float Seconds, FGameplayEffectContextHandle Context) {
    if (Seconds <= 0.f) return true;
    auto Spec = ASC.MakeOutgoingSpec(UMythicGE_CCImmune::StaticClass(), 1.f, Context);
    if (!Spec.IsValid()) return false;
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_CCIMMUNE_DURATION, Seconds);
    ControlImmunity = ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data);
    return ControlImmunity.IsValid();
}

void UMythicAttributeSet_Defense::CaptureControl(FMythicRecovery &Recovery, double Now) const {
    Recovery.Controls.Reset();
    Recovery.ImmuneUntil = 0.;
    const auto *ASC = GetOwningAbilitySystemComponent();
    if (!ASC) return;
    if (!CcHardTrackStates.IsEmpty()) {
        const auto Config = ControlRules(ASC);
        for (const auto &[Status, Track] : CcHardTrackStates) {
            if (Track.ActiveAt(Now, Config)) Recovery.Controls.Add({Status, Track});
        }
    }
    // A rune can grant the same tag. Only the repeat-control effect travels with this window.
    if (const auto *Effect = ControlImmunity.IsValid() ? ASC->GetActiveGameplayEffect(ControlImmunity) : nullptr) {
        const float Remaining = Effect->GetTimeRemaining(GetWorld()->GetTimeSeconds());
        if (Remaining > 0.f) Recovery.ImmuneUntil = Now + Remaining;
    }
}

void UMythicAttributeSet_Defense::ClearControl(UAbilitySystemComponent &ASC) {
    CcHardTrackStates.Reset();
    if (ControlImmunity.IsValid()) {
        const auto Previous = ControlImmunity;
        ControlImmunity = {};
        ASC.RemoveActiveGameplayEffect(Previous);
    }
}

bool UMythicAttributeSet_Defense::RestoreControl(const FMythicRecovery &Recovery, double Now) {
    auto *ASC = GetOwningAbilitySystemComponent();
    if (!ASC) return false;
    ClearControl(*ASC);
    if (!Recovery.Controls.IsEmpty()) {
        const auto Config = ControlRules(ASC);
        for (const auto &Control : Recovery.Controls) {
            if (Control.Track.ActiveAt(Now, Config)) CcHardTrackStates.Add(Control.Status, Control.Track);
        }
    }
    return Recovery.ImmuneUntil <= Now
        || GrantControlImmunity(*ASC, static_cast<float>(Recovery.ImmuneUntil - Now), ASC->MakeEffectContext());
}

void UMythicAttributeSet_Defense::OnRep_Armor(const FGameplayAttributeData &OldArmor) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, Armor, OldArmor);
}

void UMythicAttributeSet_Defense::OnRep_Strength(const FGameplayAttributeData &OldStrength) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, Strength, OldStrength);
}

void UMythicAttributeSet_Defense::OnRep_DodgeChance(const FGameplayAttributeData &OldDodgeChance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, DodgeChance, OldDodgeChance);
}

void UMythicAttributeSet_Defense::OnRep_BurnResistance(const FGameplayAttributeData &OldBurnResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, BurnResistance, OldBurnResistance);
}

void UMythicAttributeSet_Defense::OnRep_BleedResistance(const FGameplayAttributeData &OldBleedResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, BleedResistance, OldBleedResistance);
}

void UMythicAttributeSet_Defense::OnRep_PoisonResistance(const FGameplayAttributeData &OldPoisonResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, PoisonResistance, OldPoisonResistance);
}

void UMythicAttributeSet_Defense::OnRep_SlowResistance(const FGameplayAttributeData &OldSlowResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, SlowResistance, OldSlowResistance);
}

void UMythicAttributeSet_Defense::OnRep_FreezeResistance(const FGameplayAttributeData &OldFreezeResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, FreezeResistance, OldFreezeResistance);
}

void UMythicAttributeSet_Defense::OnRep_StunResistance(const FGameplayAttributeData &OldStunResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, StunResistance, OldStunResistance);
}

void UMythicAttributeSet_Defense::OnRep_WeakenResistance(const FGameplayAttributeData &OldWeakenResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, WeakenResistance, OldWeakenResistance);
}

void UMythicAttributeSet_Defense::OnRep_TerrifyResistance(const FGameplayAttributeData &OldTerrifyResistance) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, TerrifyResistance, OldTerrifyResistance);
}

void UMythicAttributeSet_Defense::OnRep_Poise(const FGameplayAttributeData &OldPoise) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, Poise, OldPoise);
}

void UMythicAttributeSet_Defense::OnRep_BleedBuildup(const FGameplayAttributeData &OldBleedBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, BleedBuildup, OldBleedBuildup);
}

void UMythicAttributeSet_Defense::OnRep_PoisonBuildup(const FGameplayAttributeData &OldPoisonBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, PoisonBuildup, OldPoisonBuildup);
}

void UMythicAttributeSet_Defense::OnRep_DecreasedDamageFromEnemiesUnderStatusEffects(
    const FGameplayAttributeData &OldDecreasedDamageFromEnemiesUnderStatusEffects) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, DecreasedDamageFromEnemiesUnderStatusEffects,
                                OldDecreasedDamageFromEnemiesUnderStatusEffects);
}

void UMythicAttributeSet_Defense::OnRep_HealthRegenRate(const FGameplayAttributeData &OldHealthRegenRate) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, HealthRegenRate, OldHealthRegenRate);
}

void UMythicAttributeSet_Defense::OnRep_MaxShield(const FGameplayAttributeData &OldMaxShield) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, MaxShield, OldMaxShield);
}

void UMythicAttributeSet_Defense::OnRep_ShieldRegenRate(const FGameplayAttributeData &OldShieldRegenRate) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, ShieldRegenRate, OldShieldRegenRate);
}

void UMythicAttributeSet_Defense::OnRep_LifePerHit(const FGameplayAttributeData &OldLifePerHit) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, LifePerHit, OldLifePerHit);
}

void UMythicAttributeSet_Defense::OnRep_LifePerKill(const FGameplayAttributeData &OldLifePerKill) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, LifePerKill, OldLifePerKill);
}

void UMythicAttributeSet_Defense::OnRep_IncomingDamageMultiplier(const FGameplayAttributeData &OldIncomingDamageMultiplier) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, IncomingDamageMultiplier, OldIncomingDamageMultiplier);
}

void UMythicAttributeSet_Defense::OnRep_FallDamageTaken(const FGameplayAttributeData &OldFallDamageTaken) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, FallDamageTaken, OldFallDamageTaken);
}

void UMythicAttributeSet_Defense::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, Armor, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, Strength, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, DodgeChance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, BurnResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, BleedResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, PoisonResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, SlowResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, FreezeResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, StunResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, WeakenResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, TerrifyResistance, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, Poise, COND_OwnerOnly, REPNOTIFY_Always);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, BleedBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, PoisonBuildup, COND_OwnerOnly, REPNOTIFY_Always);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, DecreasedDamageFromEnemiesUnderStatusEffects, COND_OwnerOnly,
                                   REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, HealthRegenRate, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, MaxShield, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, ShieldRegenRate, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, LifePerHit, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, LifePerKill, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, IncomingDamageMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, FallDamageTaken, COND_OwnerOnly, REPNOTIFY_Always);
}

float UMythicAttributeSet_Defense::ComputeBuildupThreshold(float ThresholdReduction) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Cut = FMath::Clamp(ThresholdReduction, 0.0f, Settings->MaxStatusThresholdReduction);
    return FMath::Max(1.0f, Settings->StatusBuildupThreshold * (1.0f - Cut));
}

float UMythicAttributeSet_Defense::ComputeBuildupAfterDecay(float Cur, float DecayPerSecond, float DeltaSeconds) {
    const float Decay = FMath::Max(0.0f, DecayPerSecond) * FMath::Max(0.0f, DeltaSeconds);
    return FMath::Max(0.0f, Cur - Decay);
}

const FMythicStatusMeters *UMythicAttributeSet_Defense::GetMeters() const {
    if (const auto *Life = BoundLife.Get()) return &Life->GetStatusMeters();
#if WITH_DEV_AUTOMATION_TESTS
    return &UnboundTestMeters;
#else
    return nullptr;
#endif
}

void UMythicAttributeSet_Defense::PublishMeters(const FMythicStatusMeters &Meters) {
    if (auto *Life = BoundLife.Get()) {
        Life->PublishMeters(Meters);
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    UnboundTestMeters = Meters;
    OnBuildupChanged.Broadcast();
#endif
}

float UMythicAttributeSet_Defense::ReadBuildup(EMythicStatusMeter Meter) const {
    const auto *World = GetWorld();
    const auto *Meters = GetMeters();
    return World && Meters ? Meters->Read(Meter, UMythicClockSubsystem::Now(*World)) : 0.f;
}

void UMythicAttributeSet_Defense::ClearBuildups() {
    const auto *ASC = GetOwningAbilitySystemComponent();
    if (ASC && ASC->IsOwnerActorAuthoritative()) PublishMeters({});
}

void UMythicAttributeSet_Defense::ResetCcAndBuildupState() {
    UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative()) {
        return;
    }
    ClearControl(*ASC);
    PublishMeters({});
    SetShield(0.f);
}
