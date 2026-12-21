
#include "MythicAttributeSet_Defense.h"
#include "GAS/Effects/MythicBuildupExpiry.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/Effects/MythicRestoreCondition.h"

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
    InitFallDamageTaken(1.0f);
    InitPoise(GetDefault<UMythicCombatSettings>()->BasePoise);
}

TConstArrayView<FMythicBoundedAttributePair>
UMythicAttributeSet_Defense::GetBoundedAttributePairs() const {
    static const FMythicBoundedAttributePair Pairs[] = {
        {GetShieldAttribute(), GetMaxShieldAttribute(), 0.0f, 0.0f,
         EMythicAttributeBaseOverflowPolicy::Discard}
    };
    return Pairs;
}

TConstArrayView<FGameplayAttribute>
UMythicAttributeSet_Defense::GetBuildupAttributes() {
    return UMythicStatusRegistry::BuildupAttributes();
}

void UMythicAttributeSet_Defense::PreAttributeChange(const FGameplayAttribute &Attribute, float &NewValue) {
    Super::PreAttributeChange(Attribute, NewValue);

    if (Attribute == GetShieldAttribute()) {
        ShieldBeforeChange = GetShield();
    }
}

FMythicAttributeLimits UMythicAttributeSet_Defense::GetFixedLimits(const FGameplayAttribute &Attribute) const {
    if (Attribute == GetDodgeChanceAttribute()) return {TEXT("probability"), 0.f, 1.f};
    if (Attribute == GetDecreasedDamageFromEnemiesUnderStatusEffectsAttribute()
        || UMythicStatusRegistry::ProcAttributes(EGameplayEffectAttributeCaptureSource::Target).Contains(Attribute)) {
        return {TEXT("fraction"), 0.f, 1.f};
    }
    if (GetBuildupAttributes().Contains(Attribute) || Attribute == GetArmorAttribute() || Attribute == GetPoiseAttribute()
        || Attribute == GetIncomingDamageMultiplierAttribute() || Attribute == GetFallDamageTakenAttribute()) {
        return {TEXT("non-negative")};
    }
    return {};
}

void UMythicAttributeSet_Defense::PostAttributeChange(const FGameplayAttribute& Attribute,float OldValue,float NewValue) {
    if (Attribute == GetShieldAttribute()) VitalChanged(EMythicVital::Shield, true);
    else if (Attribute == GetMaxShieldAttribute()) VitalChanged(EMythicVital::Shield, false, OldValue);
    else if (Attribute == GetShieldRegenRateAttribute()) VitalChanged(EMythicVital::Shield, false);
    else if (Attribute == GetHealthRegenRateAttribute()) VitalChanged(EMythicVital::Health, false);
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
    if (Attribute == GetShieldAttribute()) if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetOwningAbilitySystemComponent())) ASC->ReconcileOwnedShields(NewValue,FMath::Max(0.0f,OldValue-NewValue));
}

bool UMythicAttributeSet_Defense::PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) {
    if (!Super::PreGameplayEffectExecute(Data)) {
        return false;
    }
    auto &Modifier = Data.EvaluatedData;
    if (Modifier.Attribute == GetStaggerBuildupAttribute() && Modifier.ModifierOp == EGameplayModOp::Additive
        && Modifier.Magnitude > 0.f && !UMythicGE_RestoreCondition::IsNeutralWrite(Data)) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Data.EffectSpec.GetContext());
        // Life can down, kill or recycle a body while settling the preceding damage modifier.
        if (!Context || !Context->ResolvedDamage.bCanStagger || Context->ResolvedDamage.bKilled
            || bBreakingPoise || Data.Target.HasMatchingGameplayTag(GAS_BUFF_POISE_GRACE)
            || Data.Target.HasMatchingGameplayTag(GAS_STATE_DOWNED) || Data.Target.HasMatchingGameplayTag(GAS_STATE_DEAD)) return false;
    }
    if (BuildupHandle && Modifier.ModifierOp == EGameplayModOp::Additive && Modifier.Attribute != GetShieldAttribute()) {
        const int32 Index = GetBuildupAttributes().IndexOfByKey(Modifier.Attribute);
        if (Index != INDEX_NONE && BuildupEndsAt[Index] > 0.) {
            // Settle elapsed decay inside the incoming hit so observers see a single change.
            const double Now = UMythicClockSubsystem::Now(*Data.Target.GetWorld());
            Modifier.Magnitude += ReadBuildupAt(Index, Now) - Modifier.Attribute.GetNumericValue(this);
        }
    }
    if (UMythicGE_RestoreCondition::IsNeutralWrite(Data)) return true;
    // Same veto as Life: a shield drain from a source the session rules refuse never lands.
    if (Data.EvaluatedData.Attribute == GetShieldAttribute()
        && UMythicAttributeSet_Life::ModifierLowersPool(Data.EvaluatedData, GetShield())) {
        const UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();
        if (ASC && ASC->IsOwnerActorAuthoritative()
            && !FMythicHarmScope::Allows(Data.EffectSpec, Data.EffectSpec.GetContext().GetOriginalInstigator(), ASC->GetAvatarActor())) {
            return false;
        }
    }
    if (Modifier.Attribute == GetShieldAttribute() && Modifier.ModifierOp == EGameplayModOp::Additive) {
        Modifier.Magnitude += GetShield() - Shield.GetCurrentValue();
    }
    return true;
}

void UMythicAttributeSet_Defense::PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) {
    Super::PostGameplayEffectExecute(Data);
    const bool bRestoring = UMythicGE_RestoreCondition::IsNeutralWrite(Data);
    if (Data.EvaluatedData.Attribute == GetShieldAttribute()) {
        if (bRestoring) return;
        const float Absorbed = ShieldBeforeChange - GetShield();
        if (auto* MythicASC=Cast<UMythicAbilitySystemComponent>(GetOwningAbilitySystemComponent()))
            MythicASC->ConsumeOwnedShieldDamage(FMath::Max(0.0f,Absorbed),Data.EffectSpec.GetContext());
        if (Absorbed > 0.0f) {
            const UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();
            const APawn *Avatar = ASC ? Cast<APawn>(ASC->GetAvatarActor()) : nullptr;
            const bool bBroke = GetShield() <= 0.0f && ShieldBeforeChange > 0.0f;
            if (bBroke && ASC && ASC->IsOwnerActorAuthoritative()) {
                if (AMythicPlayerController *PC = Avatar ? Cast<AMythicPlayerController>(Avatar->GetController()) : nullptr) {
                    // Exact shield magnitudes travel through the bounded resolved-combat-text batch. This rare reliable
                    // RPC is retained only for the shield-break callout.
                    PC->ClientShowShieldBroken();
                }
            }
        }
        return;
    }

    if (!Data.EvaluatedData.Attribute.IsValid()) return;
    const int32 Index = GetBuildupAttributes().IndexOfByKey(Data.EvaluatedData.Attribute);
    if (Index == INDEX_NONE || !Data.Target.IsOwnerActorAuthoritative()) return;
    UAbilitySystemComponent *TargetASC = &Data.Target;
    const float CurrentBuildup = Data.EvaluatedData.Attribute.GetNumericValue(this);
    if (bRestoring || CurrentBuildup <= 0.f) {
        TrackBuildup(Index, CurrentBuildup);
        return;
    }

    const UWorld *World = TargetASC->GetWorld();
    const UGameInstance *GameInstance = World ? World->GetGameInstance() : nullptr;
    const UMythicStatusRegistry *Registry = GameInstance ? GameInstance->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Definition = Registry ? Registry->FindStatusByBuildupAttribute(Data.EvaluatedData.Attribute) : nullptr;
    if (!Definition) {
        TrackBuildup(Index, CurrentBuildup);
        return;
    }

    const auto &Handle = Data.EffectSpec.GetContext();
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    const bool bPoise = Data.EvaluatedData.Attribute == GetStaggerBuildupAttribute();
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    const auto &Rules = Settings->Poise;
    float Threshold;
    if (bPoise) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ResolvePoise);
        const auto *Life = TargetASC->GetSet<UMythicAttributeSet_Life>();
        const float Strain = Life ? Life->ReadEncounterStrain(UMythicClockSubsystem::Now(*World)) : 0.f;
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
            CcHardTrackStates.FindRef(Definition->StatusType), ControlRules(TargetASC), UMythicClockSubsystem::Now(*World));
        EffectiveThreshold *= Trigger.EffectiveThresholdMultiplier;
    }

    if (CurrentBuildup < EffectiveThreshold) {
        TrackBuildup(Index, CurrentBuildup);
        if (bPoise && Data.EvaluatedData.Magnitude > 0.f) {
            if (AActor *Avatar = TargetASC->GetAvatarActor()) {
                MythicMassRowEvents::RecordForActor(*Avatar, EMythicMassRowEventKind::Flinch);
            }
        }
        return;
    }

    // Resolving a break can synchronously fire another hit from the same target's passives.
    TGuardValue<bool> Breaking(bBreakingPoise, bBreakingPoise || bPoise);
    const float Remaining = bPoise ? 0.f : CurrentBuildup - EffectiveThreshold;
    TrackBuildup(Index, Remaining);
    TargetASC->SetNumericAttributeBase(Data.EvaluatedData.Attribute, Remaining);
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
        UMythicAttributeSet_Life::AddEncounterStrain(*TargetASC, Rules.BreakStrain, UMythicClockSubsystem::Now(*World));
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

void UMythicAttributeSet_Defense::OnRep_BurnBuildup(const FGameplayAttributeData &OldBurnBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, BurnBuildup, OldBurnBuildup);
}

void UMythicAttributeSet_Defense::OnRep_BleedBuildup(const FGameplayAttributeData &OldBleedBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, BleedBuildup, OldBleedBuildup);
}

void UMythicAttributeSet_Defense::OnRep_PoisonBuildup(const FGameplayAttributeData &OldPoisonBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, PoisonBuildup, OldPoisonBuildup);
}

void UMythicAttributeSet_Defense::OnRep_SlowBuildup(const FGameplayAttributeData &OldSlowBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, SlowBuildup, OldSlowBuildup);
}

void UMythicAttributeSet_Defense::OnRep_FreezeBuildup(const FGameplayAttributeData &OldFreezeBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, FreezeBuildup, OldFreezeBuildup);
}

void UMythicAttributeSet_Defense::OnRep_StunBuildup(const FGameplayAttributeData &OldStunBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, StunBuildup, OldStunBuildup);
}

void UMythicAttributeSet_Defense::OnRep_WeakenBuildup(const FGameplayAttributeData &OldWeakenBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, WeakenBuildup, OldWeakenBuildup);
}

void UMythicAttributeSet_Defense::OnRep_TerrifyBuildup(const FGameplayAttributeData &OldTerrifyBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, TerrifyBuildup, OldTerrifyBuildup);
}

void UMythicAttributeSet_Defense::OnRep_StaggerBuildup(const FGameplayAttributeData &OldStaggerBuildup) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, StaggerBuildup, OldStaggerBuildup);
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

void UMythicAttributeSet_Defense::OnRep_Shield(const FGameplayAttributeData &OldShield) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Defense, Shield, OldShield);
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

    DOREPLIFETIME_CONDITION(UMythicAttributeSet_Defense, BuildupEndsAt, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, BurnBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, BleedBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, PoisonBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, SlowBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, FreezeBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, StunBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, WeakenBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, TerrifyBuildup, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, StaggerBuildup, COND_OwnerOnly, REPNOTIFY_Always);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, DecreasedDamageFromEnemiesUnderStatusEffects, COND_OwnerOnly,
                                   REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, HealthRegenRate, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, MaxShield, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION(UMythicAttributeSet_Defense, VitalRate, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Defense, Shield, COND_OwnerOnly, REPNOTIFY_Always);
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

bool UMythicAttributeSet_Defense::BuildupCrossesThreshold(float NewBuildup, float ThresholdReduction) {
    return NewBuildup >= ComputeBuildupThreshold(ThresholdReduction);
}

float UMythicAttributeSet_Defense::ComputeBuildupAfterDecay(float Cur, float DecayPerSecond, float DeltaSeconds) {
    const float Decay = FMath::Max(0.0f, DecayPerSecond) * FMath::Max(0.0f, DeltaSeconds);
    return FMath::Max(0.0f, Cur - Decay);
}

float UMythicAttributeSet_Defense::ReadBuildup(const FGameplayAttribute &Attribute) const {
    const int32 Index = GetBuildupAttributes().IndexOfByKey(Attribute);
    const UWorld *World = GetWorld();
    return Index != INDEX_NONE && World ? ReadBuildupAt(Index, UMythicClockSubsystem::Now(*World)) : 0.f;
}

float UMythicAttributeSet_Defense::ReadBuildupAt(int32 Index, double Now) const {
    const auto Attributes = GetBuildupAttributes();
    if (!Attributes.IsValidIndex(Index)) return 0.f;
    const float Current = Attributes[Index].GetNumericValue(this);
    if (BuildupEndsAt[Index] <= 0.) return Current;
    const float Rate = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    return FMath::Clamp(static_cast<float>((BuildupEndsAt[Index] - Now) * Rate), 0.f, Current);
}

void UMythicAttributeSet_Defense::TrackBuildup(int32 Index, float Current) {
    const float Rate = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    if (Current <= 0.f || Rate <= 0.f) {
        BuildupEndsAt[Index] = 0.;
        return;
    }
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    BuildupEndsAt[Index] = Now + static_cast<double>(Current) / Rate;
    ArmBuildupDeadline(BuildupEndsAt[Index]);
}

void UMythicAttributeSet_Defense::ArmBuildupDeadline(double Due) {
    // Repeated hits usually delay the crossing. Keeping the earlier wake avoids a heap search on every hit.
    if (BuildupHandle && BuildupDeadline <= Due) return;
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        if (BuildupHandle) Clock->Cancel(BuildupHandle);
        BuildupDeadline = Due;
        BuildupHandle = Clock->ScheduleAt(Due, FSimpleDelegate::CreateUObject(this, &ThisClass::CommitExpiredBuildups));
    }
}

void UMythicAttributeSet_Defense::CommitExpiredBuildups() {
    BuildupHandle = 0;
    auto *ASC = GetOwningAbilitySystemComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative()) return;
    const double Now = UMythicClockSubsystem::Now(*ASC->GetWorld());
    bool bDue = false;
    double Next = TNumericLimits<double>::Max();
    for (double End : BuildupEndsAt) {
        if (End > Now) Next = FMath::Min(Next, End);
        else if (UMythicBuildupExpiry::IsDue(End, Now)) bDue = true;
    }
    if (Next < TNumericLimits<double>::Max()) ArmBuildupDeadline(Next);
    if (bDue) {
        ASC->ApplyGameplayEffectToSelf(GetDefault<UMythicGE_BuildupExpiry>(), 1.f, ASC->MakeEffectContext());
    }
}

void UMythicAttributeSet_Defense::ClearBuildupDeadlines() {
    if (BuildupHandle) {
        if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) Clock->Cancel(BuildupHandle);
        BuildupHandle = 0;
    }
    for (double &End : BuildupEndsAt) End = 0.;
}

void UMythicAttributeSet_Defense::ResetCcAndBuildupState() {
    UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative()) {
        return;
    }
    ClearBuildupDeadlines();
    ClearControl(*ASC);
    for (const FGameplayAttribute &Attribute : GetBuildupAttributes()) {
        ASC->SetNumericAttributeBase(Attribute, 0.0f);
    }
    ASC->SetNumericAttributeBase(GetShieldAttribute(), 0.0f);
}
