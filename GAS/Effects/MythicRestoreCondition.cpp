#include "GAS/Effects/MythicRestoreCondition.h"

#include "AI/NPCs/MythicNpcHusk.h"
#include "Player/MythicPlayerState.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Survival/SurvivalCore.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameplayEffectExtension.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicRestoreCondition)

namespace {
FMythicEntityId ConditionSubject(const UMythicAbilitySystemComponent &ASC) {
    // PlayerState keeps the same authority ASC across a respawn and while the departing pawn is unpossessed.
    if (const auto *Player = Cast<AMythicPlayerState>(ASC.GetOwner())) return Player->GetPersistentEntityId();
    return MythicCurrency::ResolveEntityId(ASC.GetAvatarActor());
}
}

UMythicGE_PredationMeal::UMythicGE_PredationMeal() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    FAttributeBasedFloat Portion;
    Portion.BackingAttribute = FGameplayEffectAttributeCaptureDefinition(
        UMythicAttributeSet_Survival::GetMaxNourishmentAttribute(), EGameplayEffectAttributeCaptureSource::Target, false);
    Portion.Coefficient.SetValue(UMythicValuesSettings::Get().PredationMealFraction);
    auto &Meal = Modifiers.AddDefaulted_GetRef();
    Meal.Attribute = UMythicAttributeSet_Survival::GetNourishmentAttribute();
    Meal.ModifierOp = EGameplayModOp::Additive;
    Meal.ModifierMagnitude = FGameplayEffectModifierMagnitude(Portion);
}

UMythicGE_RestoreCondition::UMythicGE_RestoreCondition() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    Executions.AddDefaulted_GetRef().CalculationClass = UMythicVitalBoundary::StaticClass();
}

bool UMythicGE_RestoreCondition::IsNeutralWrite(const FGameplayEffectModCallbackData &Data) {
    return Data.EvaluatedData.ModifierOp == EGameplayModOp::Override && Data.EffectSpec.Def
        && (Data.EffectSpec.Def->IsA<UMythicGE_RestoreCondition>() || Data.EffectSpec.Def->IsA<UMythicGE_VitalBoundary>());
}

UMythicGE_VitalBoundary::UMythicGE_VitalBoundary() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    Executions.AddDefaulted_GetRef().CalculationClass = UMythicVitalBoundary::StaticClass();
}

TConstArrayView<FGameplayAttribute> UMythicVitalBoundary::WritableAttributes(bool bRestore) {
    const auto Collect = [](bool bIncludeHistory) {
        TArray<FGameplayAttribute> Attributes;
        Attributes.Add(UMythicAttributeSet_Life::GetHealthAttribute());
        Attributes.Add(UMythicAttributeSet_Defense::GetShieldAttribute());
        Attributes.Add(UMythicAttributeSet_Utility::GetCurrentStaminaAttribute());
        if (bIncludeHistory) {
            Attributes.Add(UMythicAttributeSet_Life::GetEncounterStrainAttribute());
            Attributes.Append(UMythicAttributeSet_Defense::GetBuildupAttributes());
            Attributes.Add(UMythicAttributeSet_Survival::GetNourishmentDecayRateAttribute());
            Attributes.Add(UMythicAttributeSet_Survival::GetHydrationDecayRateAttribute());
        }
        Attributes.Add(UMythicAttributeSet_Survival::GetWarmthPerSecondAttribute());
        Attributes.Add(UMythicAttributeSet_Survival::GetWetnessPerSecondAttribute());
        Attributes.Add(UMythicAttributeSet_Survival::GetWarmthGoalAttribute());
        Attributes.Add(UMythicAttributeSet_Survival::GetWarmthAttribute());
        Attributes.Add(UMythicAttributeSet_Survival::GetWetnessAttribute());
        Attributes.Add(UMythicAttributeSet_Survival::GetNourishmentAttribute());
        Attributes.Add(UMythicAttributeSet_Survival::GetHydrationAttribute());
        return Attributes;
    };
    static const auto Boundary = Collect(false);
    static const auto Restore = Collect(true);
    return bRestore ? Restore : Boundary;
}

void UMythicVitalBoundary::Execute_Implementation(const FGameplayEffectCustomExecutionParameters &Params,
                                                 FGameplayEffectCustomExecutionOutput &Output) const {
    const auto &Spec = Params.GetOwningSpec();
    for (const auto &Attribute : WritableAttributes(Spec.Def && Spec.Def->IsA<UMythicGE_RestoreCondition>())) {
        if (const float *Value = Spec.SetByCallerNameMagnitudes.Find(Attribute.GetUProperty()->GetFName())) {
            Output.AddOutputModifier(FGameplayModifierEvaluatedData(Attribute, EGameplayModOp::Override, *Value));
        }
    }
}

FMythicMovementProjection FMythicConditionValues::ProjectMovement(TConstArrayView<FMythicStatusSpill> Groups, double Now) const {
    if (!Life.IsAlive()) return {0.f};
    if (Groups.IsEmpty()) return {MovementMultiplier};

    const auto &Combat = *GetDefault<UMythicCombatSettings>();
    FMythicControlMagnitudes Slow{false, Combat.MaxControlReduction, Combat.MinControlMultiplier};
    double StoppedUntil = Now;
    double HastedUntil = Now;
    double NextSlow = MAX_dbl;
    for (const auto &Group : Groups) {
        const double End = WrittenAt + Group.Remaining;
        if (End <= Now || Group.bInhibited) continue;
        const auto Tag = Group.GrantedState;
        if (Tag.MatchesTag(GAS_DEBUFF_STUNNED) || Tag.MatchesTag(GAS_DEBUFF_FROZEN)) {
            StoppedUntil = FMath::Max(StoppedUntil, End);
        } else if (Tag.MatchesTag(GAS_DEBUFF_SLOWED)) {
            Slow.Add(Group.Control.Get(-1.f));
            NextSlow = FMath::Min(NextSlow, End);
        } else if (Tag.MatchesTag(GAS_BUFF_HASTE)) {
            HastedUntil = FMath::Max(HastedUntil, End);
        }
    }
    // Nothing else can change the speed before the last immobilizing grant ends.
    if (StoppedUntil > Now) return {0.f, StoppedUntil};
    const auto &Defaults = GetDefault<AMythicNpcHusk>()->Health();
    const bool bHasted = HastedUntil > Now;
    const float Scale = Defaults.MovementScale(MovementMultiplier, Slow.Resolve(1.f - Defaults.SlowMultiplier), bHasted, false);
    return {Scale, bHasted ? FMath::Min(NextSlow, HastedUntil) : NextSlow};
}

bool FMythicCondition::Capture(UMythicAbilitySystemComponent &ASC, FName *OutFailure) {
    if (OutFailure) *OutFailure = NAME_None;
    const auto Reject = [OutFailure](const TCHAR *Reason) {
        if (OutFailure) *OutFailure = FName(Reason);
        return false;
    };
    if (ASC.IsConditionTransitionActive()) return Reject(TEXT("TransitionInProgress"));
    const auto *LifeSet = ASC.GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC.GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC.GetSet<UMythicAttributeSet_Utility>();
    const auto *World = ASC.GetWorld();
    const auto *Survival = ASC.GetSet<UMythicAttributeSet_Survival>();
    if (!World || !ASC.IsOwnerActorAuthoritative() || !LifeSet || !Defense || !Utility || !Survival) return Reject(TEXT("MissingAuthoritativeValues"));
    const FMythicEntityId Id = ConditionSubject(ASC);
    if (!Id.IsValid() || (Subject.IsValid() && Subject != Id)) return Reject(TEXT("SubjectMismatch"));
    // Clock owns due changes. Keep the live body until the budgeted pass has settled them.
    WrittenAt = UMythicClockSubsystem::Now(*World);
    if (ASC.NextNeedBoundary() <= WrittenAt) return Reject(TEXT("NeedBoundaryPending"));
    Subject = Id;
    Needs = FMythicMetabolism::Capture(*Survival);
    Needs.StatusMask = ASC.ActiveSurvivalMask;
    if (const auto *Body = UMythicLifeComponent::FindHealthComponent(ASC.GetAvatarActor())) {
        Life = Body->GetLifeState();
    } else if (const auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>()) {
        if (const FMythicEntityLifeState *StoredLife = Actions->GetCombatLifeStates().FindState(Id)) {
            Life = *StoredLife;
        }
    }
    StrikesTaken = 0;
    if (LifeSet->GetHealth() <= 0.f) {
        // Death owns the respawn gauges. A disconnect must not refill food or water.
        if (Subject.GetDomain() != EMythicEntityDomain::PlayerCharacter) return Reject(TEXT("DeadNpcBody"));
        Health = {};
        Shield = {};
        Stamina = {};
        MaxHealth = MaxShield = MaxStamina = 0.f;
        Statuses.Reset();
        Recovery.Changes.Reset();
        return true;
    }

    if (const auto *Body = UMythicLifeComponent::FindHealthComponent(ASC.GetAvatarActor())) {
        StrikesTaken = Body->GetStrikeCount();
    }
    MaxHealth = LifeSet->GetMaxHealth();
    Health = {LifeSet->GetHealth(), FMath::Max(0.f, Defense->GetHealthRegenRate())};
    // Temporary shield grants leave with their effects. They cannot become permanent points on another body.
    MaxShield = FMath::Max(0.f, Defense->GetMaxShield());
    Shield = {FMath::Max(0.f, Defense->GetShield() - ASC.GetTotalOwnedShield()), FMath::Max(0.f, Defense->GetShieldRegenRate())};
    MaxStamina = FMath::Max(0.f, Utility->GetMaxStamina());
    Stamina = {Utility->GetCurrentStamina(), FMath::Max(0.f, Utility->GetStaminaRegenRate())};
    MovementMultiplier = FMath::Max(0.f, Utility->GetMovementSpeedMultiplier());
    Strain = LifeSet->ReadEncounterStrain(WrittenAt);
    EffectivePressure = static_cast<float>(ASC.GetCachedEffectivePressure(ASC.GetWorld(), ASC.GetAvatarActor()));
    const auto Attributes = UMythicAttributeSet_Defense::GetBuildupAttributes();
    for (int32 Index = 0; Index < Attributes.Num(); ++Index) {
        Buildups[Index] = Defense->ReadBuildupAt(Index, WrittenAt);
    }
    if (!UMythicStatusRegistry::CaptureGroups(ASC, WrittenAt, Statuses)) return Reject(TEXT("StatusPhaseUnavailable"));
    Recovery.Changes.Reset();
    // A full gauge with no future damage stays full regardless of its regeneration rate.
    if (Health.Value >= MaxHealth && Stamina.Value >= MaxStamina && Statuses.IsEmpty()) return true;
    if (Statuses.IsEmpty()) {
        const auto FullAt = [](const FMythicRateAttribute &Gauge, float Cap) {
            if (Gauge.Value >= Cap) return 0.;
            return Gauge.PerSecond > 0.f ? (static_cast<double>(Cap) - Gauge.Value) / Gauge.PerSecond : MAX_dbl;
        };
        const double Full = FMath::Max(FullAt(Health, MaxHealth), FullAt(Stamina, MaxStamina));
        return ASC.PlanRecovery(Recovery, WrittenAt, WrittenAt + Full) || Reject(TEXT("InvalidRecovery"));
    }
    return ASC.PlanRecovery(Recovery, WrittenAt, MAX_dbl, Statuses) || Reject(TEXT("InvalidRecovery"));
}

bool FMythicCondition::Restore(UMythicAbilitySystemComponent &ASC) const {
    if (ASC.IsConditionTransitionActive()) return false;
    TGuardValue<bool> Applying(ASC.bApplyingCondition, true);
    const auto *World = ASC.GetWorld();
    const auto *LifeSet = ASC.GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC.GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC.GetSet<UMythicAttributeSet_Utility>();
    const auto *Survival = ASC.GetSet<UMythicAttributeSet_Survival>();
    if (!World || !ASC.IsOwnerActorAuthoritative() || !LifeSet || !Defense || !Utility || !Survival
        || !Subject.IsValid() || Subject != ConditionSubject(ASC) || (!IsSet() && !Statuses.IsEmpty())) return false;

    const bool bPlayer = Subject.GetDomain() == EMythicEntityDomain::PlayerCharacter;
    if (bPlayer && (!UMythicStatusRegistry::ClearCapturedGroups(ASC) || ConditionSubject(ASC) != Subject)) return false;
    auto Spec = ASC.MakeOutgoingSpec(UMythicGE_RestoreCondition::StaticClass(), 1.f, ASC.MakeEffectContext());
    if (!Spec.IsValid()) return false;
    const auto SetGauge = [&Spec](const FGameplayAttribute &Attribute, float Value) {
        Spec.Data->SetSetByCallerMagnitude(Attribute.GetUProperty()->GetFName(), Value);
    };
    const FMythicStatusProjection Projection(*this, FMath::Max(0., UMythicClockSubsystem::Now(*World) - WrittenAt));
    const double Elapsed = Projection.Elapsed;
    auto *Game = World->GetGameInstance();
    const auto *Husk = Cast<AMythicNpcHusk>(ASC.GetAvatarActor());
    const auto *Living = Husk ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    const auto Initial = bPlayer ? FMythicMetabolism{} :
        FMythicMetabolism::Initial(Subject, Living && Living->GetKindRelations().Hunts(Living->GetKindRelations().Find(Husk->GetKind())));
    const auto &Metabolism = IsSet() || bPlayer ? Needs : Initial;
    // Players keep the rates granted by their own equipment and progression. Only a pooled NPC needs its initial bases.
    if (!bPlayer) {
        SetGauge(Survival->GetNourishmentDecayRateAttribute(), -Initial.Nourishment.PerSecond);
        SetGauge(Survival->GetHydrationDecayRateAttribute(), -Initial.Hydration.PerSecond);
    }
    SetGauge(Survival->GetNourishmentAttribute(), Metabolism.Nourishment.Read(Elapsed, Survival->GetMaxNourishment()));
    SetGauge(Survival->GetHydrationAttribute(), Metabolism.Hydration.Read(Elapsed, Survival->GetMaxHydration()));
    if (IsSet() || bPlayer) {
        SetGauge(Survival->GetWarmthAttribute(), Metabolism.Warmth);
        SetGauge(Survival->GetWetnessAttribute(), Metabolism.Wetness);
    }
    if (IsSet()) {
        SetGauge(LifeSet->GetHealthAttribute(), FMath::Min(Projection.Health, LifeSet->GetMaxHealth()));
        SetGauge(Defense->GetShieldAttribute(), FMath::Min(Projection.Shield, Defense->GetMaxShield()));
        // Gear equipped on return cannot raise the recovery ceiling for time already spent away.
        const float Recovered = Recovery.Read(Stamina, Elapsed, MaxStamina, &FMythicRecovery::FChange::Stamina);
        SetGauge(Utility->GetCurrentStaminaAttribute(), FMath::Min(Recovered, Utility->GetMaxStamina()));
        SetGauge(LifeSet->GetEncounterStrainAttribute(), MythicEncounter::DecayStrain(Strain, Elapsed, MythicEncounter::GetTuning()));
        const auto Attributes = Defense->GetBuildupAttributes();
        const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
        for (int32 Index = 0; Index < Attributes.Num(); ++Index) {
            SetGauge(Attributes[Index], Defense->ComputeBuildupAfterDecay(Buildups[Index], Decay, static_cast<float>(Elapsed)));
        }
    }
    if (!ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data).WasSuccessfullyApplied() || ConditionSubject(ASC) != Subject) return false;
    const uint8 PreviousMask = IsSet() || bPlayer ? Needs.StatusMask
        : (Initial.MaxNourishment > 0.f && Initial.Nourishment.Value / Initial.MaxNourishment > FSurvivalThresholds().WellFedEnter
            ? ESSB_WellFed : ESSB_None);
    if (!ASC.RefreshSurvivalStates(PreviousMask) || ConditionSubject(ASC) != Subject) return false;
    if (auto *Body = UMythicLifeComponent::FindHealthComponent(ASC.GetAvatarActor())) {
        Body->LastStrike = {};
        Body->StrikesTaken = IsSet() ? StrikesTaken : 0;
        Body->RestoreLifeState(Life, UMythicClockSubsystem::Now(*World));
    }
    if (Statuses.IsEmpty()) return true;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry) return false;
    for (int32 Index = 0; Index < Statuses.Num(); ++Index) {
        const auto &Group = Statuses[Index];
        const double Remaining = Group.Remaining - Elapsed;
        if (Remaining <= 0. && Index != Projection.LethalGroup) continue;
        const double Delay = Group.Period > 0. ? FMath::Clamp(Projection.Next[Index] - Elapsed, 0., Group.Period) : 0.;
        if (!Registry->ResumeGroup(ASC, Group, Remaining, Delay) || ConditionSubject(ASC) != Subject) return false;
    }
    return true;
}
