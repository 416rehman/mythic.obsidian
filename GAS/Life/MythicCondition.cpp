#include "GAS/Life/MythicCondition.h"

#include "Player/MythicPlayerState.h"
#include "GAS/MythicCombatComponent.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Survival/SurvivalCore.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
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
#include "Stats/MythicTags_Stats.h"

namespace {
FMythicEntityId ConditionSubject(const UMythicCombatComponent &ASC) {
    // PlayerState keeps the same authority ASC across a respawn and while the departing pawn is unpossessed.
    if (const auto *Player = Cast<AMythicPlayerState>(ASC.GetOwner())) return Player->GetPersistentEntityId();
    return MythicCurrency::ResolveEntityId(ASC.GetAvatarActor());
}
}

float FMythicMetabolism::PredationMeal(float Capacity) {
    return UMythicValuesSettings::Get().PredationMealFraction * Capacity;
}

FMythicMetabolism FMythicMetabolism::Initial(const FMythicEntityId &Id, bool bHunter) {
    const auto &Values = UMythicValuesSettings::Get();
    FMythicMetabolism Result;
    Result.MaxNourishment = Values.NourishmentCapacity;
    Result.MaxHydration = Values.HydrationCapacity;
    Result.Nourishment.Value = Result.MaxNourishment;
    Result.Hydration.Value = Result.MaxHydration;
    Result.Warmth = Values.NeutralWarmthFraction * Values.WarmthCapacity;
    if (!Values.bSurvivalNeedsEnabled) return Result;

    Result.Hydration.PerSecond = -Values.HydrationDecayPerSecond;
    Result.Nourishment.PerSecond = -Values.NourishmentDecayPerSecond;
    if (bHunter && Values.HunterAppetiteSteps > 1) {
        const uint32 Steps = static_cast<uint32>(Values.HunterAppetiteSteps);
        const float Fraction = static_cast<float>(GetTypeHash(Id) % Steps) / static_cast<float>(Steps - 1);
        const float Hunger = FMath::Lerp(Values.InitialHunterHungerMin, Values.InitialHunterHungerMax, Fraction);
        Result.Nourishment.Value = (1.f - Hunger) * Result.MaxNourishment;
        Result.Nourishment.PerSecond = -Values.HunterHungerPerSecond * Result.MaxNourishment;
    }
    return Result;
}

FMythicMetabolism FMythicMetabolism::Capture(const UMythicCombatComponent &System) {
    FMythicMetabolism Result;
    Result.MaxNourishment = System.GetStat(STAT_MAX_NOURISHMENT);
    Result.MaxHydration = System.GetStat(STAT_MAX_HYDRATION);
    const auto Levels = System.GetLevels();
    Result.Nourishment = {Levels.Nourishment, -FMath::Max(0.f, System.GetStat(STAT_NOURISHMENT_DECAY_RATE))};
    Result.Hydration = {Levels.Hydration, -FMath::Max(0.f, System.GetStat(STAT_HYDRATION_DECAY_RATE))};
    Result.Warmth = Levels.Warmth;
    Result.Wetness = Levels.Wetness;
    return Result;
}

float FMythicMetabolism::Hunger(double Elapsed) const {
    return MaxNourishment > 0.f ? 1.f - Nourishment.Read(Elapsed, MaxNourishment) / MaxNourishment : 0.f;
}

float FMythicMetabolism::Thirst(double Elapsed) const {
    return MaxHydration > 0.f ? 1.f - Hydration.Read(Elapsed, MaxHydration) / MaxHydration : 0.f;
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
    const auto *Class = FSoftClassPath(Definition.ToString()).TryLoadClass<UMythicEffect>();
    Effect.Reset(Class ? Class->GetDefaultObject<UMythicEffect>() : nullptr);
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
    const auto *World = ASC.GetWorld();
    if (!World || !ASC.IsOwnerActorAuthoritative()) return Reject(TEXT("MissingAuthoritativeValues"));
    const FMythicEntityId Id = ConditionSubject(ASC);
    if (!Id.IsValid() || (Subject.IsValid() && Subject != Id)) return Reject(TEXT("SubjectMismatch"));
    // Clock owns due changes. Keep the live body until the budgeted pass has settled them.
    WrittenAt = UMythicClockSubsystem::Now(*World);
    if (ASC.NextNeedBoundary() <= WrittenAt) return Reject(TEXT("NeedBoundaryPending"));
    Subject = Id;
    Needs = FMythicMetabolism::Capture(ASC);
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
    if (ASC.GetHealth() <= 0.f) {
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
    MaxHealth = ASC.GetStat(STAT_MAX_HEALTH);
    Health = {ASC.GetHealth(), FMath::Max(0.f, ASC.GetStat(STAT_HEALTH_REGEN_RATE))};
    // Temporary shield grants leave with their effects. They cannot become permanent points on another body.
    MaxShield = FMath::Max(0.f, ASC.GetStat(STAT_MAX_SHIELD));
    Shield = {FMath::Max(0.f, ASC.GetShield() - ASC.GetTotalOwnedShield()), FMath::Max(0.f, ASC.GetStat(STAT_SHIELD_REGEN_RATE))};
    MaxStamina = FMath::Max(0.f, ASC.GetStat(STAT_MAX_STAMINA));
    Stamina = {Body->GetCurrentStamina(), FMath::Max(0.f, ASC.GetStat(STAT_STAMINA_REGEN_RATE))};
    MovementMultiplier = FMath::Max(0.f, ASC.GetStat(STAT_MOVEMENT_SPEED_MULTIPLIER));
    Concealment = ASC.GetStat(STAT_CONCEALMENT);
    Noise = ASC.GetStat(STAT_NOISE);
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
    ASC.CaptureControl(Recovery, WrittenAt);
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
    if (!World || !ASC.IsOwnerActorAuthoritative() || !Subject.IsValid() || Subject != ConditionSubject(ASC)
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
    if (!Body || !Body->CommitNeeds({Needs.Nourishment.Read(Elapsed, ASC.GetStat(STAT_MAX_NOURISHMENT)),
                                     Needs.Hydration.Read(Elapsed, ASC.GetStat(STAT_MAX_HYDRATION)),
                                     Needs.Warmth, Needs.Wetness}) || ConditionSubject(ASC) != Subject) return false;
    FMythicStatusMeters Meters;
    if (IsSet()) {
        const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
        const float Threshold = ASC.ComputeBuildupThreshold(0.f);
        for (int32 Index = 0; Index < FMythicStatusMeters::Count; ++Index) {
            const float Remaining = ASC.ComputeBuildupAfterDecay(Buildups[Index], Decay, static_cast<float>(Elapsed));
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
    ASC.RestoreControl(Recovery, Now);
    if (ConditionSubject(ASC) != Subject) return false;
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
