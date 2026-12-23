#include "GAS/AttributeSets/Shared/MythicCondition.h"

#include "Player/MythicPlayerState.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Survival/SurvivalCore.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicTags_GAS.h"
#include "Mythic.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

namespace {
FMythicEntityId ConditionSubject(const UMythicCombatComponent &ASC) {
    // PlayerState keeps the same authority ASC across a respawn and while the departing pawn is unpossessed.
    if (const auto *Player = Cast<AMythicPlayerState>(ASC.GetOwner())) return Player->GetPersistentEntityId();
    return MythicCurrency::ResolveEntityId(ASC.GetAvatarActor());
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
        if (Group.Grants(GAS_DEBUFF_STUNNED) || Group.Grants(GAS_DEBUFF_FROZEN)) {
            StoppedUntil = FMath::Max(StoppedUntil, End);
        }
        if (Group.Grants(GAS_DEBUFF_SLOWED)) {
            Slow.Add(Group.Control.Get(-1.f));
            NextSlow = FMath::Min(NextSlow, End);
        }
        if (Group.Grants(GAS_BUFF_HASTE)) {
            HastedUntil = FMath::Max(HastedUntil, End);
        }
    }
    // Nothing else can change the speed before the last immobilizing grant ends.
    if (StoppedUntil > Now) return {0.f, StoppedUntil};
    const auto &Defaults = *GetDefault<UMythicLifeComponent>();
    const bool bHasted = HastedUntil > Now;
    const float Scale = Defaults.MovementScale(MovementMultiplier, Slow.Resolve(1.f - Defaults.SlowMultiplier), bHasted, false);
    return {Scale, bHasted ? FMath::Min(NextSlow, HastedUntil) : NextSlow};
}

bool FMythicRunningEffect::Load() {
    const auto *Class = FSoftClassPath(Definition.ToString()).TryLoadClass<UGameplayEffect>();
    Effect.Reset(Class ? Class->GetDefaultObject<UGameplayEffect>() : nullptr);
    Source.Reset(Origin.TryLoad());
    return FMythicVitalSchedule::CanContinue(*this);
}

bool FMythicCondition::Capture(UMythicCombatComponent &ASC, FName *OutFailure) {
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
    const auto *Body = UMythicLifeComponent::FindHealthComponent(ASC.GetAvatarActor());
    if (Body) {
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
        Running.Reset();
        Recovery = {};
        return true;
    }

    if (!Body) return Reject(TEXT("MissingStamina"));
    StrikesTaken = Body->GetStrikeCount();
    MaxHealth = LifeSet->GetMaxHealth();
    Health = {LifeSet->GetHealth(), FMath::Max(0.f, Defense->GetHealthRegenRate())};
    // Temporary shield grants leave with their effects. They cannot become permanent points on another body.
    MaxShield = FMath::Max(0.f, Defense->GetMaxShield());
    Shield = {FMath::Max(0.f, Defense->GetShield() - ASC.GetTotalOwnedShield()), FMath::Max(0.f, Defense->GetShieldRegenRate())};
    MaxStamina = FMath::Max(0.f, Utility->GetMaxStamina());
    Stamina = {Body->GetCurrentStamina(), FMath::Max(0.f, Utility->GetStaminaRegenRate())};
    MovementMultiplier = FMath::Max(0.f, Utility->GetMovementSpeedMultiplier());
    Strain = Body->ReadEncounterStrain(WrittenAt);
    EffectivePressure = static_cast<float>(ASC.GetCachedEffectivePressure(ASC.GetWorld(), ASC.GetAvatarActor()));
    const auto &Meters = Body->GetStatusMeters();
    for (int32 Index = 0; Index < FMythicStatusMeters::Count; ++Index) {
        Buildups[Index] = Meters.Read(static_cast<EMythicStatusMeter>(Index), WrittenAt);
    }
    if (!UMythicStatusRegistry::CaptureGroups(ASC, WrittenAt, Statuses)) return Reject(TEXT("StatusPhaseUnavailable"));
    Running.Reset();
    if (const auto Clock = FMythicVitalSchedule::ForStatus(ASC); Clock && !Clock->CaptureRunning(ASC, Running)) {
        return Reject(TEXT("EffectPulsePending"));
    }
    Recovery.Changes.Reset();
    Defense->CaptureControl(Recovery, WrittenAt);
    // A full gauge with no future damage stays full regardless of its regeneration rate.
    if (Health.Value >= MaxHealth && Stamina.Value >= MaxStamina && Statuses.IsEmpty()) return true;
    if (Statuses.IsEmpty()) {
        const double Full = FMath::Max(Health.SecondsToFull(MaxHealth), Stamina.SecondsToFull(MaxStamina));
        return ASC.PlanRecovery(Recovery, WrittenAt, WrittenAt + Full) || Reject(TEXT("InvalidRecovery"));
    }
    return ASC.PlanRecovery(Recovery, WrittenAt, MAX_dbl, Statuses) || Reject(TEXT("InvalidRecovery"));
}

bool FMythicCondition::Restore(UMythicCombatComponent &ASC) const {
    if (ASC.IsConditionTransitionActive()) return false;
    TGuardValue<bool> Applying(ASC.bApplyingCondition, true);
    const auto *World = ASC.GetWorld();
    const auto *LifeSet = ASC.GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC.GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC.GetSet<UMythicAttributeSet_Utility>();
    const auto *Survival = ASC.GetSet<UMythicAttributeSet_Survival>();
    if (!World || !ASC.IsOwnerActorAuthoritative() || !LifeSet || !Defense || !Utility || !Survival
        || !Subject.IsValid() || Subject != ConditionSubject(ASC)
        || (!IsSet() && (!Statuses.IsEmpty() || !Running.IsEmpty()))) return false;

    if (!UMythicStatusRegistry::ClearCapturedGroups(ASC) || ConditionSubject(ASC) != Subject) return false;
    const double Now = UMythicClockSubsystem::Now(*World);
    const FMythicStatusProjection Projection(*this, FMath::Max(0., Now - WrittenAt));
    const double Elapsed = Projection.Elapsed;
    const auto Clock = FMythicVitalSchedule::ForStatus(ASC, !Running.IsEmpty());
    if (!Clock && !Running.IsEmpty()) return false;
    if (Clock) Clock->ClearRunning(ASC);
    if (ConditionSubject(ASC) != Subject) return false;
    const auto ContinueEffects = [&](bool bPeriodic) {
        for (const auto &Saved : Running) {
            if (Saved.Period.IsZero() == bPeriodic) continue;
            if (!Clock->Continue(ASC, Saved, FTimespan::FromSeconds(Elapsed))) {
                UE_LOG(Myth, Warning, TEXT("%s returned without %s."), *Subject.ToDebugString(), *Saved.Definition.ToString());
            }
            if (ConditionSubject(ASC) != Subject) return false;
        }
        return true;
    };
    // A buff can raise the most health, food or stamina a character can hold.
    if (!ContinueEffects(false)) return false;
    auto *Game = World->GetGameInstance();
    auto *Body = UMythicLifeComponent::FindHealthComponent(ASC.GetAvatarActor());
    if (!Body || !Body->CommitNeeds({Needs.Nourishment.Read(Elapsed, Survival->GetMaxNourishment()),
                                     Needs.Hydration.Read(Elapsed, Survival->GetMaxHydration()),
                                     Needs.Warmth, Needs.Wetness}) || ConditionSubject(ASC) != Subject) return false;
    FMythicStatusMeters Meters;
    if (IsSet()) {
        const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
        const float Threshold = Defense->ComputeBuildupThreshold(0.f);
        for (int32 Index = 0; Index < FMythicStatusMeters::Count; ++Index) {
            const float Remaining = Defense->ComputeBuildupAfterDecay(Buildups[Index], Decay, static_cast<float>(Elapsed));
            Meters.Write(static_cast<EMythicStatusMeter>(Index), Remaining, Now, Decay, Threshold);
        }
    }
    Body->PublishMeters(Meters);
    if (ConditionSubject(ASC) != Subject) return false;
    if (!ASC.RefreshSurvivalStates(Needs.StatusMask) || ConditionSubject(ASC) != Subject) return false;
    if (IsSet()) {
        // Equipment on return cannot raise the recovery ceiling for time spent away.
        const float Recovered = Recovery.Read(Stamina, Elapsed, MaxStamina, &FMythicRecovery::FChange::Stamina);
        if (!Body->CommitHealth(Projection.Health) || ConditionSubject(ASC) != Subject) return false;
        if (!Body->CommitShield(Projection.Shield) || ConditionSubject(ASC) != Subject) return false;
        if (!Body->CommitStamina(Recovered) || ConditionSubject(ASC) != Subject) return false;
    }
    Body->EditStrain() = {Now, IsSet() ? MythicEncounter::DecayStrain(Strain, Elapsed, MythicEncounter::GetTuning()) : 0.f};
    Body->LastStrike = {};
    Body->StrikesTaken = IsSet() ? StrikesTaken : 0;
    Body->RestoreLifeState(Life, Now);
    auto *MutableDefense = const_cast<UMythicAttributeSet_Defense *>(Defense);
    if (!MutableDefense->RestoreControl(Recovery, Now) || ConditionSubject(ASC) != Subject) return false;
    if (!ContinueEffects(true)) return false;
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
