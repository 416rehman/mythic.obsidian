#include "MythicAttributeSet_Life.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "MythicAttributeSet_Defense.h"
#include "GAS/MythicCombatComponent.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/MythicEventComponent.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/Combat/MythicCombatAttribution.h"
#endif
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Feedback/MythicCombatTextTypes.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicTagComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Engine/GameInstance.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/Clock/MythicClockSubsystem.h"

TRACE_DECLARE_INT_COUNTER(MythicCombatSettled, TEXT("Mythic/Combat/Settled"));

namespace {
AMythicPlayerController *ResolveCombatTextPlayerFromActor(AActor *Actor) {
    APawn *Pawn = nullptr;
    AController *Controller = nullptr;
    APlayerState *PlayerState = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(Actor, Pawn, Controller, PlayerState);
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

    if (UMythicAttributeSet_Life::ShouldRouteResolvedCombatTextToSource(SourcePC != nullptr,
                                                                       bSourceIsTargetViewer)) {
        FMythicResolvedCombatTextEvent OutgoingEvent = BaseEvent;
        OutgoingEvent.bOutgoingForViewer = true;
        SourcePC->QueueResolvedCombatText(OutgoingEvent);
    }

    // A self-authored hit is still damage this viewer received. Route one incoming copy so outgoing-only mode does
    // not turn fall, survival, or other self damage into damage dealt.
    if (UMythicAttributeSet_Life::ShouldRouteResolvedCombatTextToTarget(TargetPC != nullptr)) {
        FMythicResolvedCombatTextEvent IncomingEvent = BaseEvent;
        IncomingEvent.bOutgoingForViewer = false;
        TargetPC->QueueResolvedCombatText(IncomingEvent);
    }
}
}

UMythicAttributeSet_Life::UMythicAttributeSet_Life() : MaxHealth(100.f) {}

FMassAbilityResourceSample UMythicAttributeSet_Life::GetHealthSample() const {
    if (const auto *Body = HealthBody.Get()) return Body->GetHealthSample();
    return {0., GetHealth(), 0.f, GetMaxHealth()};
}

float UMythicAttributeSet_Life::GetHealth() const {
    if (const auto *Body = HealthBody.Get()) return Body->GetHealth();
#if WITH_DEV_AUTOMATION_TESTS
    if (UnboundTestHealth) return UnboundTestHealth.GetValue();
#endif
    return GetMaxHealth();
}

void UMythicAttributeSet_Life::SetHealth(float Value, const FGameplayEffectContextHandle &Context) {
    if (auto *Body = HealthBody.Get()) {
        Body->CommitHealth(Value, Context);
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    const float Before = GetHealth();
    UnboundTestHealth = FMath::Clamp(Value, 0.f, GetMaxHealth());
    if (Before != UnboundTestHealth.GetValue()) OnHealthSampleChanged.Broadcast(Before, UnboundTestHealth.GetValue());
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
void UMythicAttributeSet_Life::SeedHealth(UMythicCombatComponent &System, float Value) {
    auto *Life = const_cast<UMythicAttributeSet_Life *>(System.GetSet<UMythicAttributeSet_Life>());
    check(Life);
    Life->SetHealth(Value);
    Life->RefreshOutOfHealthLatch();
}
#endif

FMythicAttributeLimits UMythicAttributeSet_Life::GetFixedLimits(const FGameplayAttribute &Attribute) const {
    if (Attribute == GetMaxHealthAttribute()) return {TEXT("floor"), 1.f, MAX_flt, true, 1.f};
    return {};
}

TConstArrayView<FGameplayAttribute>
UMythicAttributeSet_Life::GetStateAttributes() const {
    static const FGameplayAttribute Attributes[] = {GetHealingAttribute()};
    return Attributes;
}

namespace {
void BuildDamageEventPayload(const FMythicDamageInput &Input, AActor *Instigator, AActor *Target,
                             const FGameplayTag EventTag, const float Magnitude, FGameplayEventData &OutPayload) {
    OutPayload.EventTag = EventTag;
    OutPayload.Instigator = Instigator;
    OutPayload.Target = Target;
    OutPayload.OptionalObject = Input.Definition;
    OutPayload.ContextHandle = Input.Context;
    if (const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(OutPayload.ContextHandle);
        Context && Context->ActionGroupId.IsValid()) {
        OutPayload.InstigatorTags = Context->ActionFacets;
        OutPayload.InstigatorTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    }
    else {
        OutPayload.InstigatorTags = Input.SourceTags;
    }
    UMythicAttributeSet_Life::AppendHitTags(Input.Context, OutPayload.InstigatorTags);
    OutPayload.TargetTags = Input.TargetTags;
    OutPayload.EventMagnitude = Magnitude;
}
}

void UMythicAttributeSet_Life::PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) {
    if (Attribute == GetMaxHealthAttribute()) {
#if WITH_DEV_AUTOMATION_TESTS
        if (UnboundTestHealth && UnboundTestHealth.GetValue() > NewValue) SetHealth(NewValue);
#endif
        VitalChanged(EMythicVital::Health, false, OldValue);
    }
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
}

void UMythicAttributeSet_Life::AppendHitTags(const FGameplayEffectContextHandle &Context, FGameplayTagContainer &OutTags) {
    if (const FMythicGameplayEffectContext *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
        if (MythicCtx->IsCriticalHit()) {
            OutTags.AddTag(GAS_HIT_CRITICAL);
        }
        if (MythicCtx->DamageOrigin.IsValid()) OutTags.AddTag(MythicCtx->DamageOrigin);
        OutTags.AppendTags(MythicCtx->GetHitTags());
    }
}

namespace {
// The first rune hit tag on a context. Combat text styles by it; an untagged hit reads as an empty tag.
FGameplayTag ResolveRunePresentationTag(const FMythicGameplayEffectContext *MythicCtx) {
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

void UMythicAttributeSet_Life::DispatchHit(UMythicCombatComponent &Source, const FMythicTerminalKill *Kill,
        TFunctionRef<FGameplayEventData *()> MakeEvent) {
    // Only the settled hit can award health. Replaying its notification cannot spend it again.
    auto *Avatar = Source.GetAvatarActor();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
    if (Life && Life->AbilitySystemComponent == &Source && Source.IsOwnerActorAuthoritative()) {
        if (const auto *Defense = Source.GetSet<UMythicAttributeSet_Defense>()) {
            Life->RecoverFromStrike(Kill ? Defense->GetLifePerKill() : Defense->GetLifePerHit());
        }
    }
    const FGameplayTag Tag = Kill ? GAS_EVENT_KILL : GAS_EVENT_DMG_DELIVERED;
    if (!IsValid(&Source) || Source.GetAvatarActor() != Avatar
        || !UMythicEventComponent::IsHeard(Source, Tag)) return;
    auto *Event = MakeEvent();
    if (!Event) return;
    Event->EventTag = Tag;
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle); Kill && Context) {
        TGuardValue<const FMythicTerminalKill *> KillScope(Context->TerminalKill, Kill);
        TGuardValue<const FGameplayEventData *> EventScope(Context->TerminalKillEvent, Event);
        UMythicEventComponent::Send(Source, *Event);
        return;
    }
    UMythicEventComponent::Send(Source, *Event);
}

void UMythicAttributeSet_Life::ReportMassPulse(AActor &Source, const FMythicStrikeTarget &Target,
        const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill &Pulse) {
    if (auto *ASC = UMythicCombatComponent::Find(&Source)) {
        FMythicMassContact Contact{Target};
        Contact.Trace.ImpactPoint = Receipt.Location;
        ReportMassHit(*ASC, {}, nullptr, Contact, Receipt, &Pulse);
    }
}

FMythicAbilityDamageResult UMythicAttributeSet_Life::ReportMassHit(UMythicCombatComponent &Source,
        const FGameplayEffectContextHandle &Origin, const FMythicMassDamageSource *Direct,
        const FMythicMassContact &Contact, const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill *Pulse) {
    auto *Avatar = Source.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || !Receipt.Key.IsValid() || (!Direct && !Pulse)) return {};
    auto *Original = FMythicGameplayEffectContext::ExtractEffectContext(Origin);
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

    const auto SetHit = [&](FMythicGameplayEffectContext &Context) {
        Context.AddHitResult(Contact.Trace, true);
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

    TOptional<FGameplayEventData> Event;
    TOptional<TGuardValue<const MythicMassCombat::FEventTarget *>> HitScope;
    const auto MakeEvent = [&]() -> FGameplayEventData * {
        if (Event) return &Event.GetValue();
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_CreateHitEvent);
        auto &Data = Event.Emplace();
        Data.ContextHandle = bObservedBefore ? Origin : Direct ? Origin.Duplicate() : Source.MakeEffectContext();
        auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Data.ContextHandle);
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
        Data.Instigator = Data.ContextHandle.GetOriginalInstigator();
        Data.OptionalObject = Direct ? Direct->Effect : Status->EffectToApply.GetDefaultObject();
        Data.InstigatorTags = Direct ? *Direct->Tags.GetAggregatedTags() : Pulse->SourceTags;
        AppendHitTags(Data.ContextHandle, Data.InstigatorTags);
        Data.TargetTags = Receipt.Tags;
        Data.EventMagnitude = Receipt.Dealt;
        return &Data;
    };
    if (!Pulse) DispatchHit(Source, nullptr, MakeEvent);
    if (!IsValid(&Source) || Source.GetAvatarActor() != Avatar) return Result;
    FGameplayCueParameters Cue;
    Cue.Location = Contact.Trace.ImpactPoint;
    Cue.Instigator = Avatar;
    if (Receipt.bCritical) Source.ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_Crit, Cue);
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
        DispatchHit(Source, &Kill, [&]() -> FGameplayEventData * {
            auto *Data = MakeEvent();
            if (Data) Data->EventMagnitude = Receipt.Dealt - Receipt.Absorbed;
            return Data;
        });
        if (IsValid(&Source) && Source.GetAvatarActor() == Avatar) Source.ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_KillConfirm, Cue);
    }
    return Result;
}

void UMythicAttributeSet_Life::ReceiveHealing(FGameplayEventData &Event) {
    UE::MassAbilities::FResourceBalance Health{GetHealth()};
    const auto Gain = Health.Gain(Event.EventMagnitude, GetMaxHealth());
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle)) {
        Context->ResolvedHealing = {Gain.Attempted, Gain.Gained, Gain.Unused()};
    }
    if (Gain.Attempted == 0.f) return;

    auto *Owner = GetCombatComponent();
    auto *Sender = FMythicGameplayEffectContext::FindSource(Event.ContextHandle);
    AActor *Instigator = Event.ContextHandle.GetOriginalInstigator();
    AActor *Victim = Owner ? Owner->GetAvatarActor() : nullptr;
    AActor *Source = Sender && Sender->GetAvatarActor() ? Sender->GetAvatarActor() : Instigator;
    if (Gain.Gained > 0.f) SetHealth(Health.Value, Event.ContextHandle);
    RefreshOutOfHealthLatch();

    // Use the captured recipient. A callback can replace the avatar before the next notification.
    if (!IsValid(Owner) || Owner->GetAvatarActor() != Victim) return;
    if (IsValid(Sender)) UMythicEventComponent::Send(*Sender, Event);
    if (!IsValid(Owner) || Owner->GetAvatarActor() != Victim) return;
    Event.EventTag = GAS_EVENT_HEAL_RECEIVED;
    Event.Target = Instigator;
    UMythicEventComponent::Send(*Owner, Event);

    if (!IsValid(Owner) || !Owner->IsOwnerActorAuthoritative() || Owner->GetAvatarActor() != Victim
        || !IsValid(Instigator) || !IsValid(Source) || !IsValid(Victim) || Source == Victim
        || Instigator == Owner->GetOwner() || Sender == Owner) return;
    auto *World = Owner->GetWorld();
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

void UMythicAttributeSet_Life::SettleDamage(FGameplayEventData &Event, float HealthBeforeDamage, float DamageDone,
                                            float AppliedHealthDamage, const FMythicDamageInput *Input) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageSettlement);
    const auto &EffectContext = Event.ContextHandle;
    const float Period = Input ? Input->Period : 0.f;
    AActor *Instigator = EffectContext.GetOriginalInstigator();
    AActor *Causer = EffectContext.GetEffectCauser();
    auto *InstigatorASC = FMythicGameplayEffectContext::FindSource(EffectContext);
    auto *ASC = GetCombatComponent();
    const auto NotifyOwner = [&](FGameplayTag Tag, float Amount) {
        Event.EventTag = Tag;
        Event.EventMagnitude = Amount;
        Event.Target = Instigator;
        UMythicEventComponent::Send(*ASC, Event);
    };
    const auto RecordAcceptedDamage = [this, ASC, Input](float PreviousHealth, float DamageMagnitude,
        float HealthLost, bool bLethal, bool bPeriodic, AActor *Source, AActor *Victim,
        const FMythicGameplayEffectContext *Context, UMythicLifeComponent *VictimLife, bool bCountStrike,
        float ViolenceWeight, float StrainWeight, EMythicActionCategory ActionCategory) {
        if (!ASC || !ASC->IsOwnerActorAuthoritative() || HealthLost <= 0.0f) {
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
                    const MythicEncounter::FWound Wound(HealthLost, GetMaxHealth(), StrainWeight, bLethal);
                    VictimLife->AddEncounterStrain(Wound.Victim, UMythicClockSubsystem::Now(*Victim->GetWorld()));
                } else if (StrainWeight > 0.f && Source) {
                    if (auto *Living = Victim->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                        Living->RecordEncounterDamage(Source, Victim, HealthLost, GetMaxHealth(), StrainWeight, bLethal);
                    }
                }
            }
        }
    };

    const bool bAuthoritative = ASC && ASC->IsOwnerActorAuthoritative();
    FMythicGameplayEffectContext *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(EffectContext);
    AActor *Victim = ASC ? ASC->GetAvatarActor() : nullptr;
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
    const bool bExternal = Instigator && ASC && Source && Source != Victim && Instigator != ASC->GetOwner() && InstigatorASC != ASC;
    const bool bPeriodic = Period > 0.f || (MythicCtx && MythicCtx->DamageOrigin == GAS_HIT_PERIODIC);
    const bool bDirectExternalHit = bExternal && !bPeriodic;
    const FGameplayTag Origin = bPeriodic ? FGameplayTag(GAS_HIT_PERIODIC) : MythicCtx ? MythicCtx->DamageOrigin : FGameplayTag{};
    const auto *Rules = Origin.IsValid() ? GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(Origin) : nullptr;
    const float ViolenceWeight = Origin.IsValid() ? (Rules ? Rules->ViolenceWeight : 0.f) : 1.f;
    const float StrainWeight = Origin.IsValid() ? (Rules ? Rules->EncounterStrainWeight : 0.f) : 1.f;
    const bool bWearArmor = Rules && Rules->bWearArmor;
    const bool bCountStrike = Rules && Rules->bCountStrike;
    const auto *Status = bPeriodic ? ResolvePeriodicStatusDefinition(Period, EffectContext) : nullptr;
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
    MythicCombatQA::RecordLife(ASC, TEXT("settled"), Source, Input, HealthBeforeDamage,
                               AppliedHealthDamage, ShieldAbsorbed, bKilledThisApplication);
#endif
    RecordAcceptedDamage(HealthBeforeDamage, DamageDone, AppliedHealthDamage, bKilledThisApplication, bPeriodic,
        Source, Victim, MythicCtx, Life, bCountStrike, ViolenceWeight, StrainWeight, ActionCategory);
    if (ASC) ASC->PublishOwnedShieldDamage(EffectContext);
    const float TotalDealt = DamageDone + ShieldAbsorbed;
    const FGameplayTag PresentationTag = ResolveRunePresentationTag(MythicCtx);

    if (TotalDealt > 0.0f) {
        const auto *StatusDefinition = Status;
        AActor *CombatTextSource = Instigator;
        if (ASC && StatusDefinition && ASC->GetWorld()
            && Instigator == ASC->GetWorld()->GetGameState()) {
            // Only a truly actor-less world status uses the GameState source. Physical hazards own their source
            // identity; the causer here is therefore optional player-facing attribution for world-authored damage.
            CombatTextSource = Causer;
        }

        if (ShouldEmitResolvedCombatText(AppliedHealthDamage, bAuthoritative)) {
            FMythicResolvedCombatTextEvent CombatText;
            CombatText.SourceActor = CombatTextSource;
            CombatText.TargetActor = ASC->GetAvatarActor();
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
            RouteResolvedCombatText(CombatText, InstigatorASC, ASC);
        }

        if (ShouldEmitResolvedCombatText(ShieldAbsorbed, bAuthoritative)) {
            FMythicResolvedCombatTextEvent ShieldText;
            ShieldText.SourceActor = CombatTextSource;
            ShieldText.TargetActor = ASC->GetAvatarActor();
            ShieldText.WorldLocation = ShieldText.TargetActor
                ? ShieldText.TargetActor->GetActorLocation()
                : FVector::ZeroVector;
            ShieldText.Magnitude = ShieldAbsorbed;
            ShieldText.Origin = EMythicCombatTextOrigin::ShieldAbsorption;
            ShieldText.PresentationTag = PresentationTag;
            RouteResolvedCombatText(ShieldText, InstigatorASC, ASC);
        }

        if (ASC) {
            if (bDirectExternalHit && InstigatorASC) {
                Event.Target = Victim;
                Event.EventMagnitude = TotalDealt;
                DispatchHit(*InstigatorASC, nullptr, [&] { return &Event; });
            }
            NotifyOwner(GAS_EVENT_DMG_RECEIVED, TotalDealt);
        }

        if (bAuthoritative) {
            if (IsValid(Life) && ASC->GetAvatarActor() == Victim) Life->MarkInCombat();
            if (bDirectExternalHit) {
                if (UMythicLifeComponent *AttackerLife = UMythicLifeComponent::FindHealthComponent(Source)) {
                    AttackerLife->MarkInCombat();
                }
            }
        }

        if (bAuthoritative) {
            TRACE_COUNTER_INCREMENT(MythicCombatSettled);
        }
        if (bWearArmor && bAuthoritative && ASC->GetAvatarActor() == Victim) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ArmorWear);
            if (const auto *Provider = Cast<IInventoryProviderInterface>(ASC->GetOwner())) {
                if (UMythicInventoryComponent *Inventory = Provider->GetEquipmentInventory()) {
                    Inventory->ServerApplyArmorWear();
                }
            }
        }
    }
    if (!bKilledThisApplication || !bAuthoritative || ASC->GetAvatarActor() != Victim || !TerminalKill.IsSameVictim(Victim)) {
        return;
    }
    NotifyOwner(GAS_EVENT_DEATH, DamageDone);
    if (bVictimHasLife && IsValid(Life) && HealthBody.Get() == Life && IsValid(ASC)
        && ASC->GetAvatarActor() == Victim && TerminalKill.IsSameVictim(Victim)) {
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
        FGameplayCueParameters CueParams;
        CueParams.Location = TerminalKill.Location;
        CueParams.Instigator = Instigator;
        InstigatorASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_KillConfirm, CueParams);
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

void UMythicAttributeSet_Life::ReceiveDamage(const FMythicDamageInput &Input, float RawDamage) {
    if (bOutOfHealth) return;
    const auto &EffectContext = Input.Context;
    auto *ASC = GetCombatComponent();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(EffectContext);
    // Keep this impact local before health and damage listeners can dispatch a follow-up.
    auto Gains = Context ? MoveTemp(Context->PendingBuildups) : decltype(Context->PendingBuildups){};
    const auto *Victim = ASC ? ASC->GetAvatarActor() : nullptr;
    const auto *Body = HealthBody.Get();
    const auto Subject = Body ? Body->GetBoundEntityId() : FMythicEntityId{};
    const float DamageDone = FMath::IsFinite(RawDamage) ? FMath::Max(0.0f, RawDamage) : 0.0f;
    const float HealthBeforeDamage = GetHealth();
    const float HealthAfterDamage = FMath::Clamp(HealthBeforeDamage - DamageDone, 0.0f, GetMaxHealth());
    SetHealth(HealthAfterDamage, EffectContext);
    FGameplayEventData Event;
    BuildDamageEventPayload(Input, EffectContext.GetOriginalInstigator(), ASC ? ASC->GetAvatarActor() : nullptr,
        GAS_EVENT_DMG_DELIVERED, DamageDone, Event);
    SettleDamage(Event, HealthBeforeDamage, DamageDone, ResolveAppliedHealthDamage(HealthBeforeDamage, HealthAfterDamage), &Input);
    if (!Gains.IsEmpty() && ASC && IsValid(Victim) && ASC->GetAvatarActor() == Victim && HealthBody.Get() == Body
        && (!Body || Body->GetBoundEntityId() == Subject) && !Context->ResolvedDamage.bKilled && !bOutOfHealth) {
        UMythicAttributeSet_Defense::ReceiveBuildups(*ASC, Gains, EffectContext);
    }
}

void UMythicAttributeSet_Life::ResetForRespawn() {
    SetHealth(GetMaxHealth());
    bOutOfHealth = false;
    if (UMythicCombatComponent *ASC = GetCombatComponent()) {
        if (ASC->IsOwnerActorAuthoritative()) {
            if (auto *Body = HealthBody.Get()) Body->EditStrain() = {};
            UMythicTagComponent::Set(*ASC, GAS_STATE_DYING, false);
            UMythicTagComponent::Set(*ASC, GAS_STATE_DEAD, false);

            if (const UMythicAttributeSet_Defense *DefenseConst = ASC->GetSet<UMythicAttributeSet_Defense>()) {
                const_cast<UMythicAttributeSet_Defense *>(DefenseConst)->ResetCcAndBuildupState();
            }
        }
    }
}

void UMythicAttributeSet_Life::RefreshOutOfHealthLatch() {
    bOutOfHealth = ComputeOutOfHealthLatch(GetHealth());
}

bool UMythicAttributeSet_Life::ConsumeDeathHandled() {
    UMythicCombatComponent *ASC = GetCombatComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative() || !UMythicTagComponent::Has(ASC, GAS_PIPELINE_DEATH_HANDLED)) {
        return false;
    }
    SetHealth(FMath::Max(GetHealth(), 1.0f));
    RefreshOutOfHealthLatch();
    UMythicTagComponent::Set(*ASC, GAS_PIPELINE_DEATH_HANDLED, false);
    return true;
}

bool UMythicAttributeSet_Life::ComputeOutOfHealthLatch(float NewHealth) {
    return NewHealth <= 0.0f;
}

float UMythicAttributeSet_Life::ResolveAppliedHealthDamage(const float OldHealth, const float NewHealth) {
    if (!FMath::IsFinite(OldHealth) || !FMath::IsFinite(NewHealth)) {
        return 0.0f;
    }
    return FMath::Max(0.0f, OldHealth - NewHealth);
}

float UMythicAttributeSet_Life::ResolveAppliedShieldDamage(const float RawShieldAbsorbed) {
    return FMath::IsFinite(RawShieldAbsorbed) ? FMath::Max(0.0f, RawShieldAbsorbed) : 0.0f;
}

bool UMythicAttributeSet_Life::ShouldEmitResolvedCombatText(const float ResolvedMagnitude, const bool bAuthoritative) {
    return bAuthoritative && FMath::IsFinite(ResolvedMagnitude) && ResolvedMagnitude > 0.0f;
}

bool UMythicAttributeSet_Life::ShouldRouteResolvedCombatTextToSource(const bool bHasSourceViewer,
                                                                    const bool bSourceIsTargetViewer) {
    return bHasSourceViewer && !bSourceIsTargetViewer;
}

bool UMythicAttributeSet_Life::ShouldRouteResolvedCombatTextToTarget(const bool bHasTargetViewer) {
    return bHasTargetViewer;
}

const UMythicStatusEffectDefinition *UMythicAttributeSet_Life::ResolvePeriodicStatusDefinition(
    const float Period, const FGameplayEffectContextHandle &Context) {
    if (!FMath::IsFinite(Period) || Period < 0.f || !Context.IsValid()) return nullptr;
    const auto *Definition = Cast<UMythicStatusEffectDefinition>(Context.GetSourceObject());
    if (Period > 0.f) return Definition;
    const auto *Mythic = FMythicGameplayEffectContext::ExtractEffectContext(Context);
    return Mythic && Mythic->DamageOrigin == GAS_HIT_PERIODIC && Mythic->GetStatusDefinition() == Definition
        ? Definition : nullptr;
}

EMythicLethalOutcome UMythicAttributeSet_Life::ResolveLethalOutcome(const bool bWouldBeLethal, const bool bCoopDownStateEnabled,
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
