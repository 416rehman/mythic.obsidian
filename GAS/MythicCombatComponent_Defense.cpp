#include "GAS/MythicCombatComponent.h"

#include "AI/MythicTags_AI.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Pawn.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Life/MythicCondition.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Mass/MythicMassRowEvents.h"
#include "MassAbilityStatSnapshot.h"
#include "Player/MythicPlayerController.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Stats/MythicTags_Stats.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
    int32 ResolveTargetTierInt(const UMythicCombatComponent *ASC) {
        if (!ASC) {
            return -1;
        }
        for (const FGameplayTag &T : UMythicTagComponent::Read(ASC)) {
            const int32 TierInt = GetAITierInt(T);
            if (TierInt > 0) {
                return TierInt;
            }
        }
        return -1;
    }

    FMythicCcEscalationConfig ControlRules(const UMythicCombatComponent *ASC) {
        return FMythicCrowdControlRules::ConfigForTier(GetDefault<UMythicCombatSettings>()->CcEscalationByTier, ResolveTargetTierInt(ASC));
    }
}

FMassAbilityResourceSample UMythicCombatComponent::GetShieldSample() const {
    if (const auto *Body = BoundLife.Get()) return Body->GetShieldSample();
    FMassAbilityResourceSample Sample;
    Sample.Maximum = GetStat(STAT_MAX_SHIELD);
#if WITH_DEV_AUTOMATION_TESTS
    Sample.Value = UnboundTestShield;
#endif
    return Sample;
}

float UMythicCombatComponent::GetShield() const {
    const auto Sample = GetShieldSample();
    return Sample.PerSecond != 0.f ? Sample.Read(UMythicClockSubsystem::Now(*GetWorld())) : Sample.Value;
}

bool UMythicCombatComponent::SetShield(float Value, const FMythicEffectContextHandle &Context) {
    if (auto *Body = BoundLife.Get()) return Body->CommitShield(Value, Context);
#if WITH_DEV_AUTOMATION_TESTS
    if (!FMath::IsFinite(Value)) return false;
    const float Before = UnboundTestShield;
    UnboundTestShield = FMath::Clamp(Value, 0.f, GetStat(STAT_MAX_SHIELD));
    if (Before > UnboundTestShield) SettleShieldLoss(Before, UnboundTestShield, Context);
    return true;
#else
    return false;
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
void UMythicCombatComponent::SeedShield(UMythicCombatComponent &System, float Value, const FMythicEffectContextHandle &Context) {
    System.SetShield(Value, Context);
}
#endif

bool UMythicCombatComponent::ProjectShieldCapacity(float Extra, float &Out) const {
    const auto Rule = CaptureStat(STAT_MAX_SHIELD);
    if (!Rule) return false;
    // Capacity joins the base before any percentage, override or minimum is applied.
    const float Base = Rule->GetBase() + Extra;
    float Value;
    if (!Rule->Evaluate({}, {}, Value, &Base)) return false;
    Out = FMath::Max(0.f, Value);
    return true;
}

bool UMythicCombatComponent::ApplyShieldChange(float Before, float After, const FMythicEffectContextHandle &Context) {
    auto *Pawn = Before > 0.f && After <= 0.f ? Cast<APawn>(GetAvatarActor()) : nullptr;
    if (!SetShield(After, Context)) return false;
    if (IsValid(Pawn) && IsValid(this) && Pawn == GetAvatarActor()) {
        if (auto *PC = Cast<AMythicPlayerController>(Pawn->GetController())) PC->ClientShowShieldBroken();
    }
    return true;
}

void UMythicCombatComponent::ReceiveBuildups(TConstArrayView<FMythicBuildup> Gains, const FMythicEffectContextHandle &Handle) {
    if (!IsOwnerActorAuthoritative()) return;
    const auto *Body = GetAvatarActor();
    const auto *Life = BoundLife.Get();
    const auto Subject = Life ? Life->GetBoundEntityId() : FMythicEntityId{};
    for (const auto &Gain : Gains) {
        // Reactions can retire the recipient before the next status is delivered.
        if (!IsValid(Body) || Body != GetAvatarActor() || BoundLife.Get() != Life
            || (Life && Life->GetBoundEntityId() != Subject)) break;
        ReceiveBuildup(Gain.Meter, Gain.Amount, Handle);
    }
}

void UMythicCombatComponent::ReceiveBuildup(EMythicStatusMeter Meter, float Amount, const FMythicEffectContextHandle &Handle) {
    if (!IsOwnerActorAuthoritative() || !(Amount > 0.f) || Meter >= EMythicStatusMeter::None
        || UMythicTagComponent::Has(this, GAS_STATE_DOWNED) || UMythicTagComponent::Has(this, GAS_STATE_DEAD)) return;
    const auto *Context = Handle.Get();
    const bool bPoise = Meter == EMythicStatusMeter::Stagger;
    if (bPoise && (!Context || !Context->ResolvedDamage.bCanStagger || Context->ResolvedDamage.bKilled
        || bBreakingPoise || UMythicTagComponent::Has(this, GAS_BUFF_POISE_GRACE))) return;

    const auto *World = GetWorld();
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
        Threshold = Rules.Threshold(GetStat(STAT_POISE), GetStat(STAT_STRENGTH), GetStat(STAT_ARMOR), Strain, UMythicTagComponent::Read(this));
    } else {
        // Resistance already gates the proc. Only the attacker's threshold bonus applies here.
        float Reduction = 0.f;
        if (Context && (Context->MassSource || Context->HitBases || (Context->ActionSnapshot && Context->ActionSnapshot->Source))) {
            UMythicStatusRegistry::TryReadApplierStat(Handle.GetInstigator(),
                STAT_STATUS_THRESHOLD_REDUCTION, Reduction, Handle);
        } else if (const auto *Source = FMythicEffectContext::FindSource(Handle)) {
            Reduction = Source->GetStat(STAT_STATUS_THRESHOLD_REDUCTION);
        }
        Threshold = ComputeBuildupThreshold(Reduction);
    }
    const bool bHardCC = Definition->bHardCrowdControl;
    const bool bImmune = bHardCC && UMythicTagComponent::Has(this, GAS_IMMUNE_HARDCC);
    float EffectiveThreshold = Threshold;
    if (bHardCC && !bImmune) {
        const auto Trigger = FMythicCrowdControlRules::ResolveCcTrigger(
            CcHardTrackStates.FindRef(Definition->StatusType), ControlRules(this), Now);
        EffectiveThreshold *= Trigger.EffectiveThresholdMultiplier;
    }

    const auto &Scale = Definition->IncomingBuildupMultiplier;
    const float Multiplier = Scale.IsValid() ? GetStat(Scale) : 1.f;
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
            if (auto *Body = GetAvatarActor()) MythicMassRowEvents::RecordForActor(*Body, EMythicMassRowEventKind::Flinch);
        }
        return;
    }
    if (bImmune) {
        UMythicStatusRegistry::PlayStatusCue(this, TAG_GameplayCue_Combat_Immune);
        return;
    }

    AActor *Instigator = Handle.GetInstigator();
    AActor *Causer = Handle.GetEffectCauser();
    float Duration = 0.f;
    bool bBuckle = false;
    if (bPoise) {
        const auto *Grace = Registry->FindStatus(GAS_STATUS_POISE_GRACE);
        if (!Grace || !Definition->bHardCrowdControl || !Context) return;
        const auto *Pawn = Cast<APawn>(GetAvatarActor());
        bBuckle = GetDefault<UMythicDecisionSettings>()->Utility.BucklesOnBreak(
            Pawn && !Pawn->IsPlayerControlled(), UMythicTagComponent::Has(this, GAS_STATE_EXHAUSTED),
            Context->ResolvedDamage.Force, EffectiveThreshold, Rules.HeavyBand);
        Duration = bBuckle ? Rules.HeavySeconds : Rules.BriefSeconds;
        // Admit recovery first. A full spill budget must never leave an unprotected break.
        if (!UMythicStatusRegistry::ApplyStatusEffect(this, Grace, Instigator, Causer,
                                                      Duration + Rules.GraceSeconds, Handle)) return;
    }
    const bool bApplied = UMythicStatusRegistry::ApplyStatusEffect(this, Definition, Instigator, Causer, Duration, Handle);
    if (bPoise && bApplied) {
        if (auto *Life = BoundLife.Get()) Life->AddEncounterStrain(Rules.BreakStrain, UMythicClockSubsystem::Now(*World));
        if (auto *Body = GetAvatarActor()) {
            MythicMassRowEvents::RecordForActor(*Body, EMythicMassRowEventKind::Stagger, bBuckle ? 1 : 0, Duration);
        }
    }
}

bool UMythicCombatComponent::TryAdmitHardCrowdControl(FGameplayTag Status) {
    if (!IsOwnerActorAuthoritative() || !GetWorld()) return false;
    if (!UMythicTagComponent::Has(this, GAS_IMMUNE_HARDCC)) {
        const auto Config = ControlRules(this);
        const auto Trigger = FMythicCrowdControlRules::ResolveCcTrigger(CcHardTrackStates.FindRef(Status),
            Config, UMythicClockSubsystem::Now(*GetWorld()));
        if (!Trigger.bGrantImmunity) {
            CcHardTrackStates.Add(Status, Trigger.NextState);
            return true;
        }
        CcHardTrackStates.Remove(Status);
        GrantControlImmunity(Config.ImmuneSeconds);
    }
    UMythicStatusRegistry::PlayStatusCue(this, TAG_GameplayCue_Combat_Immune);
    return false;
}

void UMythicCombatComponent::GrantControlImmunity(double Seconds) {
    FMythicVitalSchedule::Drop(GetWorld(), ControlImmunity);
    const auto Clock = Seconds > 0. ? FMythicVitalSchedule::ForStatus(*this, true) : nullptr;
    if (Clock) ControlImmunity = Clock->Hold(*this, FMythicHeldEffect(*GetDefault<UMythicGE_CCImmune>(), FTimespan::FromSeconds(Seconds)));
}

void UMythicCombatComponent::CaptureControl(FMythicRecovery &Recovery, double Now) const {
    Recovery.Controls.Reset();
    Recovery.ImmuneUntil = 0.;
    if (!CcHardTrackStates.IsEmpty()) {
        const auto Config = ControlRules(this);
        for (const auto &[Status, Track] : CcHardTrackStates) {
            if (Track.ActiveAt(Now, Config)) Recovery.Controls.Add({Status, Track});
        }
    }
    // A rune can grant the same tag. Only the repeat-control effect travels with this window.
    const auto Clock = FMythicVitalSchedule::ForStatus(*this);
    if (const double Ends = Clock ? Clock->EndsAt(ControlImmunity) : 0.; Ends > Now) Recovery.ImmuneUntil = Ends;
}

void UMythicCombatComponent::RestoreControl(const FMythicRecovery &Recovery, double Now) {
    CcHardTrackStates.Reset();
    if (!Recovery.Controls.IsEmpty()) {
        const auto Config = ControlRules(this);
        for (const auto &Control : Recovery.Controls) {
            if (Control.Track.ActiveAt(Now, Config)) CcHardTrackStates.Add(Control.Status, Control.Track);
        }
    }
    GrantControlImmunity(Recovery.ImmuneUntil - Now);
}

float UMythicCombatComponent::ComputeBuildupThreshold(float ThresholdReduction) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const float Cut = FMath::Clamp(ThresholdReduction, 0.0f, Settings->MaxStatusThresholdReduction);
    return FMath::Max(1.0f, Settings->StatusBuildupThreshold * (1.0f - Cut));
}

float UMythicCombatComponent::ComputeBuildupAfterDecay(float Cur, float DecayPerSecond, float DeltaSeconds) {
    const float Decay = FMath::Max(0.0f, DecayPerSecond) * FMath::Max(0.0f, DeltaSeconds);
    return FMath::Max(0.0f, Cur - Decay);
}

const FMythicStatusMeters *UMythicCombatComponent::GetMeters() const {
    if (const auto *Life = BoundLife.Get()) return &Life->GetStatusMeters();
#if WITH_DEV_AUTOMATION_TESTS
    return &UnboundTestMeters;
#else
    return nullptr;
#endif
}

void UMythicCombatComponent::PublishMeters(const FMythicStatusMeters &Meters) {
    if (auto *Life = BoundLife.Get()) {
        Life->PublishMeters(Meters);
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    UnboundTestMeters = Meters;
    OnBuildupChanged.Broadcast();
#endif
}

float UMythicCombatComponent::ReadBuildup(EMythicStatusMeter Meter) const {
    const auto *World = GetWorld();
    const auto *Meters = GetMeters();
    return World && Meters ? Meters->Read(Meter, UMythicClockSubsystem::Now(*World)) : 0.f;
}

void UMythicCombatComponent::ClearBuildups() {
    if (IsOwnerActorAuthoritative()) PublishMeters({});
}

void UMythicCombatComponent::ResetCcAndBuildupState() {
    if (!IsOwnerActorAuthoritative()) return;
    CcHardTrackStates.Reset();
    FMythicVitalSchedule::Drop(GetWorld(), ControlImmunity);
    PublishMeters({});
    SetShield(0.f);
}
