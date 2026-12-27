#include "GAS/MythicCombatComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GAS/Abilities/MythicDamageAction.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Feedback/MythicCombatTextTypes.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Player/MythicPlayerController.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/Combat/MythicCombatAttribution.h"
#endif

TRACE_DECLARE_INT_COUNTER(MythicCombatSettled, TEXT("Mythic/Combat/Settled"));

namespace {
AMythicPlayerController *ResolveCombatTextPlayerFromActor(AActor *Actor) {
    APawn *Pawn = nullptr;
    AController *Controller = nullptr;
    APlayerState *PlayerState = nullptr;
    UMythicEffectContextLibrary::ResolveInstigator(Actor, Pawn, Controller, PlayerState);
    return Cast<AMythicPlayerController>(Controller);
}

AMythicPlayerController *ResolveCombatTextPlayer(UMythicCombatComponent *ASC, AActor *FallbackActor) {
    if (ASC) {
        if (AMythicPlayerController *OwnerPC = ResolveCombatTextPlayerFromActor(ASC->GetOwner())) {
            return OwnerPC;
        }
        if (AMythicPlayerController *AvatarPC = ResolveCombatTextPlayerFromActor(ASC->GetAvatarActor())) {
            return AvatarPC;
        }
    }
    return ResolveCombatTextPlayerFromActor(FallbackActor);
}

void RouteResolvedCombatText(const FMythicResolvedCombatTextEvent &BaseEvent,
                             UMythicCombatComponent *SourceASC,
                             UMythicCombatComponent *TargetASC) {
    AMythicPlayerController *SourcePC = ResolveCombatTextPlayer(SourceASC, BaseEvent.SourceActor);
    AMythicPlayerController *TargetPC = ResolveCombatTextPlayer(TargetASC, BaseEvent.TargetActor);
    const bool bSourceIsTargetViewer = SourcePC && SourcePC == TargetPC;

    if (UMythicCombatComponent::ShouldRouteResolvedCombatTextToSource(SourcePC != nullptr,
                                                                       bSourceIsTargetViewer)) {
        FMythicResolvedCombatTextEvent OutgoingEvent = BaseEvent;
        OutgoingEvent.bOutgoingForViewer = true;
        SourcePC->QueueResolvedCombatText(OutgoingEvent);
    }

    // A self-authored hit is still damage this viewer received. Route one incoming copy so outgoing-only mode does
    // not turn fall, survival, or other self damage into damage dealt.
    if (UMythicCombatComponent::ShouldRouteResolvedCombatTextToTarget(TargetPC != nullptr)) {
        FMythicResolvedCombatTextEvent IncomingEvent = BaseEvent;
        IncomingEvent.bOutgoingForViewer = false;
        TargetPC->QueueResolvedCombatText(IncomingEvent);
    }
}
}

FMassAbilityResourceSample UMythicCombatComponent::GetHealthSample() const {
    if (const auto *Body = BoundLife.Get()) return Body->GetHealthSample();
    return {0., GetHealth(), 0.f, GetStat(STAT_MAX_HEALTH)};
}

float UMythicCombatComponent::GetHealth() const {
    if (const auto *Body = BoundLife.Get()) return Body->GetHealth();
#if WITH_DEV_AUTOMATION_TESTS
    if (UnboundTestHealth) return UnboundTestHealth.GetValue();
#endif
    return GetStat(STAT_MAX_HEALTH);
}

void UMythicCombatComponent::SetHealth(float Value, const FMythicEffectContextHandle &Context) {
    if (auto *Body = BoundLife.Get()) {
        Body->CommitHealth(Value, Context);
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    const float Before = GetHealth();
    UnboundTestHealth = FMath::Clamp(Value, 0.f, GetStat(STAT_MAX_HEALTH));
    if (Before != UnboundTestHealth.GetValue()) OnHealthSampleChanged.Broadcast(Before, UnboundTestHealth.GetValue());
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
void UMythicCombatComponent::SeedHealth(UMythicCombatComponent &System, float Value) {
    System.SetHealth(Value);
    System.RefreshOutOfHealthLatch();
}
#endif

namespace {
void BuildDamageEventPayload(const FMythicDamageInput &Input, AActor *Instigator, AActor *Target,
                             const FGameplayTag EventTag, const float Magnitude, FMythicEventData &OutPayload) {
    OutPayload.EventTag = EventTag;
    OutPayload.Instigator = Instigator;
    OutPayload.Target = Target;
    OutPayload.OptionalObject = Input.Definition;
    OutPayload.ContextHandle = Input.Context;
    if (const auto *Context = OutPayload.ContextHandle.Get();
        Context && Context->ActionGroupId.IsValid()) {
        OutPayload.InstigatorTags = Context->ActionFacets;
        OutPayload.InstigatorTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    }
    else {
        OutPayload.InstigatorTags = Input.SourceTags;
    }
    UMythicCombatComponent::AppendHitTags(Input.Context, OutPayload.InstigatorTags);
    OutPayload.TargetTags = Input.TargetTags;
    OutPayload.EventMagnitude = Magnitude;
}
}

void UMythicCombatComponent::AppendHitTags(const FMythicEffectContextHandle &Context, FGameplayTagContainer &OutTags) {
    if (const FMythicEffectContext *MythicCtx = Context.Get()) {
        if (MythicCtx->IsCriticalHit()) {
            OutTags.AddTag(GAS_HIT_CRITICAL);
        }
        if (MythicCtx->DamageOrigin.IsValid()) OutTags.AddTag(MythicCtx->DamageOrigin);
        OutTags.AppendTags(MythicCtx->GetHitTags());
    }
}

namespace {
// The first rune hit tag on a context. Combat text styles by it; an untagged hit reads as an empty tag.
FGameplayTag ResolveRunePresentationTag(const FMythicEffectContext *MythicCtx) {
    if (MythicCtx) {
        for (const FGameplayTag &HitTag : MythicCtx->GetHitTags()) {
            if (HitTag.MatchesTag(GAS_HIT_RUNE)) {
                return HitTag;
            }
        }
    }
    return FGameplayTag();
}
}

void UMythicCombatComponent::DispatchHit(UMythicCombatComponent &Source, const FMythicTerminalKill *Kill,
        TFunctionRef<FMythicEventData *()> MakeEvent) {
    // Only the settled hit can award health. Replaying its notification cannot spend it again.
    auto *Avatar = Source.GetAvatarActor();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
    if (Life && Life == Source.BoundLife.Get() && Source.IsOwnerActorAuthoritative()) {
        Life->RecoverFromStrike(Source.GetStat(Kill ? STAT_LIFE_PER_KILL : STAT_LIFE_PER_HIT));
    }
    const FGameplayTag Tag = Kill ? GAS_EVENT_KILL : GAS_EVENT_DMG_DELIVERED;
    if (!IsValid(&Source) || Source.GetAvatarActor() != Avatar
        || !UMythicEventComponent::IsHeard(Source, Tag)) return;
    auto *Event = MakeEvent();
    if (!Event) return;
    Event->EventTag = Tag;
    if (auto *Context = Event->ContextHandle.Get(); Kill && Context) {
        TGuardValue<const FMythicTerminalKill *> KillScope(Context->TerminalKill, Kill);
        TGuardValue<const FMythicEventData *> EventScope(Context->TerminalKillEvent, Event);
        UMythicEventComponent::Send(Source, *Event);
        return;
    }
    UMythicEventComponent::Send(Source, *Event);
}

void UMythicCombatComponent::ReportMassPulse(AActor &Source, const FMythicStrikeTarget &Target,
        const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill &Pulse) {
    if (auto *ASC = UMythicCombatComponent::Find(&Source)) {
        FMythicMassContact Contact{Target};
        Contact.Trace.ImpactPoint = Receipt.Location;
        ReportMassHit(*ASC, {}, nullptr, Contact, Receipt, &Pulse);
    }
}

FMythicAbilityDamageResult UMythicCombatComponent::ReportMassHit(UMythicCombatComponent &Source,
        const FMythicEffectContextHandle &Origin, const FMythicMassDamageSource *Direct,
        const FMythicMassContact &Contact, const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill *Pulse) {
    auto *Avatar = Source.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || !Receipt.Key.IsValid() || (!Direct && !Pulse)) return {};
    auto *Original = Origin.Get();
    if (!Original && !Pulse) return {};
    UMythicStatusEffectDefinition *Status = nullptr;
    if (Pulse) {
        Status = Avatar->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>()->FindStatus(Pulse->Status);
        if (!Status) return {};
    }
    FMythicAbilityDamageResult Result;
    Result.bAccepted = true;
    Result.Attempted = Receipt.Attempted;
    Result.Origin = Pulse ? GAS_HIT_PERIODIC.GetTag() : Original->DamageOrigin;
    Result.bPeriodic = Pulse != nullptr;
    if (Pulse) Result.Status = Pulse->Status;
    Result.bCanStagger = GetDefault<UMythicCombatSettings>()->DamageOrigins.FindChecked(Result.Origin).bCanStagger;
    Result.HealthLost = Receipt.Lost;
    Result.ShieldAbsorbed = Receipt.Absorbed;
    Result.bKilled = Receipt.bKilled;
    Result.bDodged = Receipt.bDodged;
    Result.Force = Receipt.Force;
    Result.Direction = MythicCombat::Travel(&Contact.Trace).GetSafeNormal();

    const auto SetHit = [&](FMythicEffectContext &Context) {
        Context.AddHitResult(Contact.Trace);
        Context.MassTarget = Contact.Target.Id;
        Context.HitRolls = Receipt.Key;
        Context.HitIntents = Receipt.Intents;
        Context.SetShieldAbsorbed(Receipt.Absorbed);
        Context.SetDodged(Receipt.bDodged);
        Context.ResolvedDamage = Result;
    };
    // A pre-hit listener can retain its context. Other targets share the cast until a listener needs a copy.
    const bool bObservedBefore = Original && Original->ActionSnapshot && Original->ActionOccurrenceId.IsValid();
    if (bObservedBefore) SetHit(*Original);
    if (Receipt.bDodged || Receipt.Dealt <= 0.f) return Result;

    if (auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar)) {
        if (Receipt.Strain > 0.f) Life->AddEncounterStrain(Receipt.Strain, UMythicClockSubsystem::Now(*Avatar->GetWorld()));
        if (!Pulse) Life->MarkInCombat();
    }
    FMythicResolvedCombatTextEvent Text;
    Text.SourceActor = Avatar;
    Text.WorldLocation = Contact.Trace.ImpactPoint;
    Text.PresentationTag = ResolveRunePresentationTag(Original);
    if (ShouldEmitResolvedCombatText(Receipt.Lost, true)) {
        Text.Magnitude = Receipt.Lost;
        Text.StatusDefinition = Status;
        Text.Origin = Pulse ? EMythicCombatTextOrigin::StatusTick : EMythicCombatTextOrigin::DirectDamage;
        Text.bCritical = Receipt.bCritical;
        RouteResolvedCombatText(Text, &Source, nullptr);
    }
    if (ShouldEmitResolvedCombatText(Receipt.Absorbed, true)) {
        Text.Magnitude = Receipt.Absorbed;
        Text.Origin = EMythicCombatTextOrigin::ShieldAbsorption;
        Text.StatusDefinition = nullptr;
        Text.bCritical = false;
        RouteResolvedCombatText(Text, &Source, nullptr);
    }

    TOptional<FMythicEventData> Event;
    TOptional<TGuardValue<const MythicMassCombat::FEventTarget *>> HitScope;
    const auto MakeEvent = [&]() -> FMythicEventData * {
        if (Event) return &Event.GetValue();
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_CreateHitEvent);
        auto &Data = Event.Emplace();
        Data.ContextHandle = bObservedBefore ? Origin : Direct ? Origin.Duplicate() : Source.MakeEffectContext();
        auto *Context = Data.ContextHandle.Get();
        if (!Context) {
            Event.Reset();
            return nullptr;
        }
        if (Pulse) {
            Context->SetStatusDefinition(Status);
            Context->SourceRolls = Pulse->Rolls;
            Context->SourceActivationId = Pulse->Activation;
            Context->RollBranch = Pulse->Branch;
            Context->SetReactions(Pulse->Reactions);
            Context->StatusSource = Pulse->Source;
            Context->DamageOrigin = Result.Origin;
        } else if (Context->ActionSnapshot && !bObservedBefore) {
            Context->ActionOccurrenceId = FGuid::NewGuid();
            Context->bDamagePreDispatched = true;
        }
        if (!bObservedBefore) SetHit(*Context);
        HitScope.Emplace(Context->MassParticipant, &Receipt);
        Data.Instigator = Data.ContextHandle.GetInstigator();
        Data.OptionalObject = Pulse ? Status->EffectToApply.GetDefaultObject() : nullptr;
        Data.InstigatorTags = Direct ? Direct->Tags : Pulse->SourceTags;
        AppendHitTags(Data.ContextHandle, Data.InstigatorTags);
        Data.TargetTags = Receipt.Tags;
        Data.EventMagnitude = Receipt.Dealt;
        return &Data;
    };
    if (!Pulse) DispatchHit(Source, nullptr, MakeEvent);
    if (!IsValid(&Source) || Source.GetAvatarActor() != Avatar) return Result;
    FMythicCueParameters Cue;
    Cue.Location = Contact.Trace.ImpactPoint;
    Cue.Instigator = Avatar;
    if (Receipt.bCritical) Source.ExecuteCue(TAG_GameplayCue_Combat_Crit, Cue);
    if (Receipt.bKilled) {
        FMythicTerminalKill Kill;
        Kill.Source = Avatar;
        Kill.VictimId = Contact.Target.Id;
        Kill.Location = Receipt.Location;
        {
            // Kill listeners can change factions, so stop reading them before the kill is announced.
            const UMythicFactionDatabase::FReadScope Factions(*Avatar->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()->GetFactionDatabase());
            if (const auto *Faction = Factions.Find(Receipt.Faction)) Kill.NpcFaction = Faction->FactionTag;
        }
        Kill.NpcRole = Receipt.Role;
        Kill.bHostile = Receipt.bHostile;
        DispatchHit(Source, &Kill, [&]() -> FMythicEventData * {
            auto *Data = MakeEvent();
            if (Data) Data->EventMagnitude = Receipt.Dealt - Receipt.Absorbed;
            return Data;
        });
        if (IsValid(&Source) && Source.GetAvatarActor() == Avatar) Source.ExecuteCue(TAG_GameplayCue_Combat_KillConfirm, Cue);
    }
    return Result;
}

void UMythicCombatComponent::ReceiveHealing(FMythicEventData &Event) {
    UE::MassAbilities::FResourceBalance Health{GetHealth()};
    const auto Gain = Health.Gain(Event.EventMagnitude, GetStat(STAT_MAX_HEALTH));
    if (auto *Context = Event.ContextHandle.Get()) {
        Context->ResolvedHealing = {Gain.Attempted, Gain.Gained, Gain.Unused()};
    }
    if (Gain.Attempted == 0.f) return;

    auto *Sender = FMythicEffectContext::FindSource(Event.ContextHandle);
    AActor *Instigator = Event.ContextHandle.GetInstigator();
    AActor *Victim = GetAvatarActor();
    AActor *Source = Sender && Sender->GetAvatarActor() ? Sender->GetAvatarActor() : Instigator;
    if (Gain.Gained > 0.f) SetHealth(Health.Value, Event.ContextHandle);
    RefreshOutOfHealthLatch();

    // Use the captured recipient. A callback can replace the avatar before the next notification.
    if (!IsValid(this) || GetAvatarActor() != Victim) return;
    if (IsValid(Sender)) UMythicEventComponent::Send(*Sender, Event);
    if (!IsValid(this) || GetAvatarActor() != Victim) return;
    Event.EventTag = GAS_EVENT_HEAL_RECEIVED;
    Event.Target = Instigator;
    UMythicEventComponent::Send(*this, Event);

    if (!IsValid(this) || !IsOwnerActorAuthoritative() || GetAvatarActor() != Victim
        || !IsValid(Instigator) || !IsValid(Source) || !IsValid(Victim) || Source == Victim
        || Instigator == GetOwner() || Sender == this) return;
    auto *World = GetWorld();
    if (auto *Actions = World ? World->GetSubsystem<UMythicActionEventSubsystem>() : nullptr) {
        FMythicActionEvent HealAction;
        HealAction.Perpetrator = Source;
        HealAction.Victim = Victim;
        HealAction.ActionTag = TAG_LIVINGWORLD_ACTION_MERCY_TEND;
        HealAction.CategoryFlags = EMythicEventCategory::Social;
        HealAction.ActionCategory = EMythicActionCategory::Magic_Healing;
        Actions->SubmitAction(HealAction);
    }
}

void UMythicCombatComponent::SettleDamage(FMythicEventData &Event, float HealthBeforeDamage, float DamageDone,
                                            float AppliedHealthDamage, const FMythicDamageInput *Input) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageSettlement);
    const auto &EffectContext = Event.ContextHandle;
    AActor *Instigator = EffectContext.GetInstigator();
    AActor *Causer = EffectContext.GetEffectCauser();
    auto *InstigatorASC = FMythicEffectContext::FindSource(EffectContext);
    const auto NotifyOwner = [&](FGameplayTag Tag, float Amount) {
        Event.EventTag = Tag;
        Event.EventMagnitude = Amount;
        Event.Target = Instigator;
        UMythicEventComponent::Send(*this, Event);
    };
    const auto RecordAcceptedDamage = [this, Input](float PreviousHealth, float DamageMagnitude,
        float HealthLost, bool bLethal, bool bPeriodic, AActor *Source, AActor *Victim,
        const FMythicEffectContext *Context, UMythicLifeComponent *VictimLife, bool bCountStrike,
        float ViolenceWeight, float StrainWeight, EMythicActionCategory ActionCategory) {
        if (!IsOwnerActorAuthoritative() || HealthLost <= 0.0f) {
            return;
        }
        if (VictimLife) {
            if (bCountStrike && VictimLife->StrikesTaken < MAX_int32) ++VictimLife->StrikesTaken;
            if (bLethal) {
                VictimLife->CaptureLethalKillContext(Input, DamageMagnitude, PreviousHealth);
            }
            if (Victim && Source != Victim) {
                if (ViolenceWeight > 0.f) {
                    if (auto *Actions = Victim->GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()) {
                        const auto SourceId = Context ? Context->StatusSource : FMythicEntityId{};
                        const bool bCreditsFall = bCountStrike && !bLethal && (Source || SourceId.IsValid());
                        Actions->GetCombatIncidents().Accept(Source, *Victim, Context && !bPeriodic ? Context->HitRolls : MythicCombat::FHitRollKey{},
                            HealthLost * ViolenceWeight, bCreditsFall ? &VictimLife->LastStrike : nullptr, ActionCategory, SourceId);
                    }
                }
                if (StrainWeight > 0.f && Context && Context->MassSource) {
                    const MythicEncounter::FWound Wound(HealthLost, GetStat(STAT_MAX_HEALTH), StrainWeight, bLethal);
                    VictimLife->AddEncounterStrain(Wound.Victim, UMythicClockSubsystem::Now(*Victim->GetWorld()));
                } else if (StrainWeight > 0.f && Source) {
                    if (auto *Living = Victim->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                        Living->RecordEncounterDamage(Source, Victim, HealthLost, GetStat(STAT_MAX_HEALTH), StrainWeight, bLethal);
                    }
                }
            }
        }
    };

    const bool bAuthoritative = IsOwnerActorAuthoritative();
    FMythicEffectContext *MythicCtx = EffectContext.Get();
    AActor *Victim = GetAvatarActor();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Victim);
    const bool bLethalHit = ComputeOutOfHealthLatch(GetHealth()) && !bOutOfHealth;
    if (bLethalHit && !bInDeathPreHook && bAuthoritative) {
        TGuardValue<bool> ReentryGuard(bInDeathPreHook, true);
        NotifyOwner(GAS_EVENT_DEATH_PRE, DamageDone);
    }
    if (bLethalHit) {
        ConsumeDeathHandled();
    }

    const bool bKilledThisApplication = ComputeOutOfHealthLatch(GetHealth()) && !bOutOfHealth;
    if (bKilledThisApplication) {
        bOutOfHealth = true;
    }
    AActor *Source = InstigatorASC && InstigatorASC->GetAvatarActor() ? InstigatorASC->GetAvatarActor() : Instigator;
    const bool bExternal = Instigator && Source && Source != Victim && Instigator != GetOwner() && InstigatorASC != this;
    const bool bPeriodic = MythicCtx && MythicCtx->DamageOrigin == GAS_HIT_PERIODIC;
    const bool bDirectExternalHit = bExternal && !bPeriodic;
    const FGameplayTag Origin = bPeriodic ? FGameplayTag(GAS_HIT_PERIODIC) : MythicCtx ? MythicCtx->DamageOrigin : FGameplayTag{};
    const auto *Rules = Origin.IsValid() ? GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(Origin) : nullptr;
    const float ViolenceWeight = Origin.IsValid() ? (Rules ? Rules->ViolenceWeight : 0.f) : 1.f;
    const float StrainWeight = Origin.IsValid() ? (Rules ? Rules->EncounterStrainWeight : 0.f) : 1.f;
    const bool bWearArmor = Rules && Rules->bWearArmor;
    const bool bCountStrike = Rules && Rules->bCountStrike;
    const auto *Status = bPeriodic ? ResolvePeriodicStatusDefinition(EffectContext) : nullptr;
    const EMythicActionCategory ActionCategory = UMythicCombatSettings::ResolveActionCategory(
        Origin, Status ? Status->StatusType : FGameplayTag{},
        MythicCtx ? MythicCtx->ActionFacets : FGameplayTagContainer{},
        Input ? &Input->SourceTags : &Event.InstigatorTags);
    const FMythicTerminalKill TerminalKill = bAuthoritative && bKilledThisApplication
        ? FMythicTerminalKill::Capture(Source, Victim) : FMythicTerminalKill();
    const bool bVictimHasLife = Life && Life->IsInitialized();
    const float ShieldAbsorbed = MythicCtx ? ResolveAppliedShieldDamage(MythicCtx->GetShieldAbsorbed()) : 0.f;

    // Publish the exact settlement before callbacks can heal, kill, or recycle the recipient.
    if (MythicCtx) {
        MythicCtx->ResolvedDamage.Origin = Origin;
        MythicCtx->ResolvedDamage.Status = Status ? Status->StatusType : FGameplayTag{};
        MythicCtx->ResolvedDamage.bPeriodic = bPeriodic;
        MythicCtx->ResolvedDamage.bCanStagger = Rules && Rules->bCanStagger;
        MythicCtx->ResolvedDamage.HealthLost = AppliedHealthDamage;
        MythicCtx->ResolvedDamage.ShieldAbsorbed = ShieldAbsorbed;
        MythicCtx->ResolvedDamage.bKilled = bKilledThisApplication;
    }
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    MythicCombatQA::RecordLife(this, TEXT("settled"), Source, Input, HealthBeforeDamage,
                               AppliedHealthDamage, ShieldAbsorbed, bKilledThisApplication);
#endif
    RecordAcceptedDamage(HealthBeforeDamage, DamageDone, AppliedHealthDamage, bKilledThisApplication, bPeriodic,
        Source, Victim, MythicCtx, Life, bCountStrike, ViolenceWeight, StrainWeight, ActionCategory);
    PublishOwnedShieldDamage(EffectContext);
    const float TotalDealt = DamageDone + ShieldAbsorbed;
    const FGameplayTag PresentationTag = ResolveRunePresentationTag(MythicCtx);

    if (TotalDealt > 0.0f) {
        const auto *StatusDefinition = Status;
        AActor *CombatTextSource = Instigator;
        if (StatusDefinition && GetWorld() && Instigator == GetWorld()->GetGameState()) {
            // Only a truly actor-less world status uses the GameState source. Physical hazards own their source
            // identity; the causer here is therefore optional player-facing attribution for world-authored damage.
            CombatTextSource = Causer;
        }

        if (ShouldEmitResolvedCombatText(AppliedHealthDamage, bAuthoritative)) {
            FMythicResolvedCombatTextEvent CombatText;
            CombatText.SourceActor = CombatTextSource;
            CombatText.TargetActor = GetAvatarActor();
            CombatText.WorldLocation = CombatText.TargetActor
                ? CombatText.TargetActor->GetActorLocation()
                : FVector::ZeroVector;
            CombatText.Magnitude = AppliedHealthDamage;
            CombatText.StatusDefinition = const_cast<UMythicStatusEffectDefinition *>(StatusDefinition);
            CombatText.Origin = StatusDefinition
                ? EMythicCombatTextOrigin::StatusTick
                : Instigator || (MythicCtx && MythicCtx->MassSource)
                    ? EMythicCombatTextOrigin::DirectDamage
                    : EMythicCombatTextOrigin::EnvironmentalDamage;
            CombatText.bCritical = !StatusDefinition && MythicCtx && MythicCtx->IsCriticalHit();
            CombatText.PresentationTag = PresentationTag;
            RouteResolvedCombatText(CombatText, InstigatorASC, this);
        }

        if (ShouldEmitResolvedCombatText(ShieldAbsorbed, bAuthoritative)) {
            FMythicResolvedCombatTextEvent ShieldText;
            ShieldText.SourceActor = CombatTextSource;
            ShieldText.TargetActor = GetAvatarActor();
            ShieldText.WorldLocation = ShieldText.TargetActor
                ? ShieldText.TargetActor->GetActorLocation()
                : FVector::ZeroVector;
            ShieldText.Magnitude = ShieldAbsorbed;
            ShieldText.Origin = EMythicCombatTextOrigin::ShieldAbsorption;
            ShieldText.PresentationTag = PresentationTag;
            RouteResolvedCombatText(ShieldText, InstigatorASC, this);
        }

        if (bDirectExternalHit && InstigatorASC) {
            Event.Target = Victim;
            Event.EventMagnitude = TotalDealt;
            DispatchHit(*InstigatorASC, nullptr, [&] { return &Event; });
        }
        NotifyOwner(GAS_EVENT_DMG_RECEIVED, TotalDealt);

        if (bAuthoritative) {
            if (IsValid(Life) && GetAvatarActor() == Victim) Life->MarkInCombat();
            if (bDirectExternalHit) {
                if (UMythicLifeComponent *AttackerLife = UMythicLifeComponent::FindHealthComponent(Source)) {
                    AttackerLife->MarkInCombat();
                }
            }
        }

        if (bAuthoritative) {
            TRACE_COUNTER_INCREMENT(MythicCombatSettled);
        }
        if (bWearArmor && bAuthoritative && GetAvatarActor() == Victim) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ArmorWear);
            if (const auto *Provider = Cast<IInventoryProviderInterface>(GetOwner())) {
                if (UMythicInventoryComponent *Inventory = Provider->GetEquipmentInventory()) {
                    Inventory->ServerApplyArmorWear();
                }
            }
        }
    }
    if (!bKilledThisApplication || !bAuthoritative || GetAvatarActor() != Victim || !TerminalKill.IsSameVictim(Victim)) {
        return;
    }
    NotifyOwner(GAS_EVENT_DEATH, DamageDone);
    if (bVictimHasLife && IsValid(Life) && BoundLife.Get() == Life && IsValid(this)
        && GetAvatarActor() == Victim && TerminalKill.IsSameVictim(Victim)) {
        Life->ResolveLethalDamage(Instigator);
    }
    if (bVictimHasLife && (!IsValid(Life) || !Life->IsDead())) {
        if (MythicCtx) MythicCtx->ResolvedDamage.bKilled = false;
        return;
    }
    if (bExternal && TerminalKill.IsSameVictim(Victim) && IsValid(InstigatorASC) && InstigatorASC->GetAvatarActor() == Source) {
        Event.EventMagnitude = DamageDone;
        Event.Target = TerminalKill.Victim.Get();
        DispatchHit(*InstigatorASC, &TerminalKill, [&] { return &Event; });
        FMythicCueParameters CueParams;
        CueParams.Location = TerminalKill.Location;
        CueParams.Instigator = Instigator;
        InstigatorASC->ExecuteCue(TAG_GameplayCue_Combat_KillConfirm, CueParams);
    } else if (!IsValid(InstigatorASC) && bPeriodic && Status && MythicCtx && MythicCtx->StatusSource.IsValid()
            && TerminalKill.IsSameVictim(Victim)) {
        if (auto *Living = Victim->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
            FMythicTriggerParty Other;
            Other.ReadActor(*Victim);
            Living->MassCombat().ReportStatusKill({MythicCtx->StatusSource, Status->StatusType, MythicCtx->EventRolls(),
                MythicCtx->SourceActivationId, MythicCtx->RollBranch, MythicCtx->GetReactions()}, Other);
        }
    }
}

void UMythicCombatComponent::ReceiveDamage(const FMythicDamageInput &Input, float RawDamage) {
    if (bOutOfHealth) return;
    const auto &EffectContext = Input.Context;
    auto *Context = EffectContext.Get();
    // Keep this impact local before health and damage listeners can dispatch a follow-up.
    auto Gains = Context ? MoveTemp(Context->PendingBuildups) : decltype(Context->PendingBuildups){};
    const auto *Victim = GetAvatarActor();
    const auto *Body = BoundLife.Get();
    const auto Subject = Body ? Body->GetBoundEntityId() : FMythicEntityId{};
    const float DamageDone = FMath::IsFinite(RawDamage) ? FMath::Max(0.0f, RawDamage) : 0.0f;
    const float HealthBeforeDamage = GetHealth();
    const float HealthAfterDamage = FMath::Clamp(HealthBeforeDamage - DamageDone, 0.0f, GetStat(STAT_MAX_HEALTH));
    SetHealth(HealthAfterDamage, EffectContext);
    FMythicEventData Event;
    BuildDamageEventPayload(Input, EffectContext.GetInstigator(), GetAvatarActor(),
        GAS_EVENT_DMG_DELIVERED, DamageDone, Event);
    SettleDamage(Event, HealthBeforeDamage, DamageDone, ResolveAppliedHealthDamage(HealthBeforeDamage, HealthAfterDamage), &Input);
    if (!Gains.IsEmpty() && IsValid(Victim) && GetAvatarActor() == Victim && BoundLife.Get() == Body
        && (!Body || Body->GetBoundEntityId() == Subject) && !Context->ResolvedDamage.bKilled && !bOutOfHealth) {
        ReceiveBuildups(Gains, EffectContext);
    }
}

void UMythicCombatComponent::ResetForRespawn() {
    SetHealth(GetStat(STAT_MAX_HEALTH));
    bOutOfHealth = false;
    if (!IsOwnerActorAuthoritative()) return;
    if (auto *Body = BoundLife.Get()) Body->EditStrain() = {};
    UMythicTagComponent::Set(*this, GAS_STATE_DYING, false);
    UMythicTagComponent::Set(*this, GAS_STATE_DEAD, false);
    ResetCcAndBuildupState();
}

void UMythicCombatComponent::RefreshOutOfHealthLatch() {
    bOutOfHealth = ComputeOutOfHealthLatch(GetHealth());
}

bool UMythicCombatComponent::ConsumeDeathHandled() {
    if (!IsOwnerActorAuthoritative() || !UMythicTagComponent::Has(this, GAS_PIPELINE_DEATH_HANDLED)) return false;
    SetHealth(FMath::Max(GetHealth(), 1.0f));
    RefreshOutOfHealthLatch();
    UMythicTagComponent::Set(*this, GAS_PIPELINE_DEATH_HANDLED, false);
    return true;
}

bool UMythicCombatComponent::ComputeOutOfHealthLatch(float NewHealth) {
    return NewHealth <= 0.0f;
}

float UMythicCombatComponent::ResolveAppliedHealthDamage(const float OldHealth, const float NewHealth) {
    if (!FMath::IsFinite(OldHealth) || !FMath::IsFinite(NewHealth)) {
        return 0.0f;
    }
    return FMath::Max(0.0f, OldHealth - NewHealth);
}

float UMythicCombatComponent::ResolveAppliedShieldDamage(const float RawShieldAbsorbed) {
    return FMath::IsFinite(RawShieldAbsorbed) ? FMath::Max(0.0f, RawShieldAbsorbed) : 0.0f;
}

bool UMythicCombatComponent::ShouldEmitResolvedCombatText(const float ResolvedMagnitude, const bool bAuthoritative) {
    return bAuthoritative && FMath::IsFinite(ResolvedMagnitude) && ResolvedMagnitude > 0.0f;
}

bool UMythicCombatComponent::ShouldRouteResolvedCombatTextToSource(const bool bHasSourceViewer,
                                                                    const bool bSourceIsTargetViewer) {
    return bHasSourceViewer && !bSourceIsTargetViewer;
}

bool UMythicCombatComponent::ShouldRouteResolvedCombatTextToTarget(const bool bHasTargetViewer) {
    return bHasTargetViewer;
}

const UMythicStatusEffectDefinition *UMythicCombatComponent::ResolvePeriodicStatusDefinition(
    const FMythicEffectContextHandle &Context) {
    const auto *Mythic = Context.Get();
    const auto *Definition = Cast<UMythicStatusEffectDefinition>(Context.GetSourceObject());
    return Mythic && Mythic->DamageOrigin == GAS_HIT_PERIODIC && Mythic->GetStatusDefinition() == Definition
        ? Definition : nullptr;
}

EMythicLethalOutcome UMythicCombatComponent::ResolveLethalOutcome(const bool bWouldBeLethal, const bool bCoopDownStateEnabled,
                                                                    const bool bAlreadyDowned, const bool bRevivablePawn) {
    if (!bWouldBeLethal) {
        return EMythicLethalOutcome::Survive;
    }
    if (!bCoopDownStateEnabled) {
        return EMythicLethalOutcome::Die;
    }
    if (!bRevivablePawn) {
        return EMythicLethalOutcome::Die;
    }
    if (bAlreadyDowned) {
        return EMythicLethalOutcome::Die;
    }
    return EMythicLethalOutcome::EnterDownState;
}
