#include "MythicAttributeSet_Life.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "MythicAttributeSet_Defense.h"
#include "AbilitySystemGlobals.h"
#include "GameplayEffectExtension.h"
#include "GameplayEffectAggregator.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicTriggerState.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/Combat/MythicCombatAttribution.h"
#endif
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Feedback/MythicCombatTextTypes.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Engine/GameInstance.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

TRACE_DECLARE_INT_COUNTER(MythicCombatSettled, TEXT("Mythic/Combat/Settled"));

namespace {
FGameplayTag ResolveHealthLossOrigin(FGameplayTag Origin, float Period) {
    if (Period > 0.f) {
        return GAS_HIT_PERIODIC;
    }
    return Origin == GAS_HIT_DIRECTWEAPON || Origin == GAS_HIT_NATURALATTACK
        ? FGameplayTag{} : Origin;
}

AMythicPlayerController *ResolveCombatTextPlayerFromActor(AActor *Actor) {
    APawn *Pawn = nullptr;
    AController *Controller = nullptr;
    APlayerState *PlayerState = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(Actor, Pawn, Controller, PlayerState);
    return Cast<AMythicPlayerController>(Controller);
}

AMythicPlayerController *ResolveCombatTextPlayer(UAbilitySystemComponent *ASC, AActor *FallbackActor) {
    if (ASC) {
        if (AMythicPlayerController *OwnerPC = ResolveCombatTextPlayerFromActor(ASC->GetOwnerActor())) {
            return OwnerPC;
        }
        if (AMythicPlayerController *AvatarPC = ResolveCombatTextPlayerFromActor(ASC->GetAvatarActor())) {
            return AvatarPC;
        }
    }
    return ResolveCombatTextPlayerFromActor(FallbackActor);
}

void RouteResolvedCombatText(const FMythicResolvedCombatTextEvent &BaseEvent,
                             UAbilitySystemComponent *SourceASC,
                             UAbilitySystemComponent *TargetASC) {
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
void UMythicAttributeSet_Life::SeedHealth(UAbilitySystemComponent &System, float Value) {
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
    static const FGameplayAttribute Attributes[] = {GetDamageAttribute(), GetHealingAttribute(), GetHealthChangeAttribute(), GetEncounterStrainAttribute()};
    return Attributes;
}

UMythicGE_EncounterStrain::UMythicGE_EncounterStrain() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    auto &Modifier = Modifiers.AddDefaulted_GetRef();
    Modifier.Attribute = UMythicAttributeSet_Life::GetEncounterStrainAttribute();
    Modifier.ModifierOp = EGameplayModOp::Override;
    FSetByCallerFloat Caller;
    Caller.DataName = Modifier.Attribute.GetUProperty()->GetFName();
    Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(Caller);
}

void UMythicGE_EncounterStrain::Apply(UAbilitySystemComponent &ASC, float Value) {
    const auto *Effect = GetDefault<UMythicGE_EncounterStrain>();
    FGameplayEffectSpec Spec(Effect, ASC.MakeEffectContext(), 1.f);
    Spec.SetSetByCallerMagnitude(Effect->Modifiers[0].Attribute.GetUProperty()->GetFName(), Value);
    ASC.ApplyGameplayEffectSpecToSelf(Spec);
}

float UMythicAttributeSet_Life::ReadEncounterStrain(double Now) const {
    return MythicEncounter::DecayStrain(GetEncounterStrain(), Now - StrainWrittenAt, MythicEncounter::GetTuning());
}

void UMythicAttributeSet_Life::AddEncounterStrain(UAbilitySystemComponent &ASC, float Amount, double Now) {
    const auto *Life = ASC.GetSet<UMythicAttributeSet_Life>();
    if (!Life || !ASC.IsOwnerActorAuthoritative() || Amount <= 0.f) return;
    const float Next = FMath::Min(1.f, Life->ReadEncounterStrain(Now) + Amount);
    UMythicGE_EncounterStrain::Apply(ASC, Next);
}

void UMythicAttributeSet_Life::OnRep_MaxHealth(const FGameplayAttributeData &OldMaxHealth) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Life, MaxHealth, OldMaxHealth);
}

void UMythicAttributeSet_Life::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Life, MaxHealth, COND_None, REPNOTIFY_Always);
}

bool UMythicAttributeSet_Life::PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) {
    if (!Super::PreGameplayEffectExecute(Data)) {
        return false;
    }

    if (UMythicGE_RestoreCondition::IsNeutralWrite(Data)) return true;
    // Session rules are read at every tick, so an effect already running when PvP or friendly fire flips off
    // stops hurting without being removed. A missing or self instigator is a world or self source and always lands.
    const FGameplayModifierEvaluatedData &Mod = Data.EvaluatedData;
    if (Mod.Attribute == GetHealthChangeAttribute()
        && (!Data.Target.IsOwnerActorAuthoritative() || !FMath::IsFinite(Mod.Magnitude))) return false;
    const bool bHarmful = (Mod.Attribute == GetDamageAttribute()
                           && (Mod.ModifierOp == EGameplayModOp::Override || Mod.Magnitude > 0.0f))
        || (Mod.Attribute == GetHealthChangeAttribute() && ModifierLowersPool(Mod, GetHealth()));
    if (bHarmful) {
        UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();
        if (ASC && ASC->IsOwnerActorAuthoritative()) {
            const FGameplayEffectContextHandle ContextHandle = Data.EffectSpec.GetContext();
            AActor *Instigator = ContextHandle.GetOriginalInstigator();
            AActor *Victim = ASC->GetAvatarActor();
            FMythicGameplayEffectContext *Context = FMythicGameplayEffectContext::ExtractEffectContext(ContextHandle);
            if (!FMythicHarmScope::Allows(Data.EffectSpec, Instigator, Victim)) {
                return false;
            }
            UAbilitySystemComponent *SourceASC = ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
            if (Mod.Attribute == GetHealthChangeAttribute() && GetHealth() > 0.f && Instigator && SourceASC && Victim
                && SourceASC != ASC && SourceASC->GetAvatarActor() && SourceASC->GetAvatarActor() != Victim
                && Data.EffectSpec.GetPeriod() <= 0.f && !bInHealthLossPreHook
                && (!Context || (!Context->bDamagePreDispatched && Context->DamageOrigin != GAS_HIT_PERIODIC))) {
                const auto *Presentation = Victim->FindComponentByClass<UMythicEntityPresentationComponent>();
                const auto Instance = Presentation ? Presentation->GetPresentationInstance() : FMythicEntityPresentationInstance();
                TGuardValue<bool> Scope(bInHealthLossPreHook, true);
                if (Context) {
                    TGuardValue<FGameplayTag> Origin(Context->DamageOrigin, ResolveHealthLossOrigin(Context->DamageOrigin, 0.f));
                    SendEventToInstigator(Data, Instigator, SourceASC, ASC, GAS_EVENT_DMG_PRE, 0.f);
                } else {
                    SendEventToInstigator(Data, Instigator, SourceASC, ASC, GAS_EVENT_DMG_PRE, 0.f);
                }
                if (GetHealth() <= 0.f || !IsValid(Victim) || ASC->GetAvatarActor() != Victim
                    || (Presentation && (!IsValid(Presentation) || Presentation->GetPresentationInstance() != Instance))
                    || !FMythicHarmScope::Allows(Data.EffectSpec, Instigator, Victim)) {
                    return false;
                }
            }
        }
    }

    return true;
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
void BuildDamageEventPayload(const FGameplayEffectModCallbackData &Data, AActor *Instigator, AActor *Target,
                             const FGameplayTag EventTag, const float Magnitude, FGameplayEventData &OutPayload) {
    OutPayload.EventTag = EventTag;
    OutPayload.Instigator = Instigator;
    OutPayload.Target = Target;
    OutPayload.OptionalObject = Data.EffectSpec.Def;
    OutPayload.ContextHandle = Data.EffectSpec.GetContext();
    if (const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(OutPayload.ContextHandle);
        Context && Context->ActionGroupId.IsValid()) {
        OutPayload.InstigatorTags = Context->ActionFacets;
        OutPayload.InstigatorTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    }
    else {
        OutPayload.InstigatorTags = *Data.EffectSpec.CapturedSourceTags.GetAggregatedTags();
    }
    UMythicAttributeSet_Life::AppendHitTags(Data.EffectSpec.GetContext(), OutPayload.InstigatorTags);
    OutPayload.TargetTags = *Data.EffectSpec.CapturedTargetTags.GetAggregatedTags();
    OutPayload.EventMagnitude = Magnitude;
}
}

void UMythicAttributeSet_Life::SendEventToInstigator(const FGameplayEffectModCallbackData &Data, AActor *Instigator, UAbilitySystemComponent *InstigatorASC,
                                                     UAbilitySystemComponent *OwnerASC, FGameplayTag EventTag, float Magnitude,
                                                     const FMythicTerminalKill *TerminalKill) {
    if (InstigatorASC && OwnerASC) {
        FGameplayEventData Payload;
        BuildDamageEventPayload(Data, Instigator, TerminalKill ? TerminalKill->Victim.Get() : OwnerASC->GetAvatarActor(),
                                EventTag, Magnitude, Payload);
        DispatchHit(*InstigatorASC, Payload, TerminalKill);
    }
}

void UMythicAttributeSet_Life::DispatchHit(UAbilitySystemComponent &Source, FGameplayEventData &Event, const FMythicTerminalKill *Kill) {
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle); Kill && Context) {
        TGuardValue<const FMythicTerminalKill *> KillScope(Context->TerminalKill, Kill);
        TGuardValue<const FGameplayEventData *> EventScope(Context->TerminalKillEvent, &Event);
        Source.HandleGameplayEvent(Event.EventTag, &Event);
        return;
    }
    Source.HandleGameplayEvent(Event.EventTag, &Event);
}

void UMythicAttributeSet_Life::ReportMassPulse(AActor &Source, const FMythicStrikeTarget &Target,
        const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill &Pulse) {
    if (auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Source)) {
        FMythicMassContact Contact{Target};
        Contact.Trace.ImpactPoint = Receipt.Location;
        ReportMassHit(*ASC, nullptr, Contact, Receipt, &Pulse);
    }
}

void UMythicAttributeSet_Life::ReportMassHit(UAbilitySystemComponent &Source, const FGameplayEffectSpec *Spec,
        const FMythicMassContact &Contact, const MythicMassCombat::FReceipt &Receipt, const FMythicStatusSpill *Pulse) {
    auto *Avatar = Source.GetAvatarActor();
    if (!IsValid(Avatar) || !Avatar->HasAuthority() || !Receipt.Key.IsValid() || (!Spec && !Pulse)) return;
    const auto *Original = Spec ? FMythicGameplayEffectContext::ExtractEffectContext(Spec->GetContext()) : nullptr;
    // A sweep reuses its spec. Each window hit already owns its context.
    const bool bOccurrence = Original && Original->ActionSnapshot;
    if (!bOccurrence && (Receipt.bDodged || Receipt.Dealt <= 0.f)) return;
    FGameplayEventData Event;
    Event.ContextHandle = bOccurrence ? Spec->GetContext() : Spec ? Spec->GetContext().Duplicate() : Source.MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle);
    if (!Context) return;
    UMythicStatusEffectDefinition *Status = nullptr;
    if (Pulse) {
        Status = Avatar->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>()->FindStatus(Pulse->Status);
        if (!Status) return;
        Context->SetStatusDefinition(Status);
        Context->SourceRolls = Pulse->Rolls;
        Context->SourceActivationId = Pulse->Activation;
        Context->RollBranch = Pulse->Branch;
        Context->SetReactions(Pulse->Reactions);
        Context->StatusSource = Pulse->Source;
        Context->DamageOrigin = GAS_HIT_PERIODIC;
    }
    Context->AddHitResult(Contact.Trace, true);
    Context->MassTarget = Contact.Target.Id;
    TGuardValue<const MythicMassCombat::FEventTarget *> HitScope(Context->MassParticipant, &Receipt);
    Context->HitRolls = Receipt.Key;
    Context->HitIntents = Receipt.Intents;
    Context->SetShieldAbsorbed(Receipt.Absorbed);
    auto &Result = Context->ResolvedDamage;
    Result = {};
    Result.bAccepted = true;
    Result.Attempted = Receipt.Attempted;
    Result.Origin = Context->DamageOrigin;
    Result.bPeriodic = Pulse != nullptr;
    if (Pulse) Result.Status = Pulse->Status;
    Result.bCanStagger = GetDefault<UMythicCombatSettings>()->DamageOrigins.FindChecked(Result.Origin).bCanStagger;
    Result.HealthLost = Receipt.Lost;
    Result.ShieldAbsorbed = Receipt.Absorbed;
    Result.bKilled = Receipt.bKilled;
    Result.bDodged = Receipt.bDodged;
    Result.Force = Receipt.Force;
    Result.Direction = MythicCombat::Travel(&Contact.Trace).GetSafeNormal();
    Context->SetDodged(Receipt.bDodged);
    if (Receipt.bDodged || Receipt.Dealt <= 0.f) return;

    if (Receipt.Strain > 0.f) AddEncounterStrain(Source, Receipt.Strain, UMythicClockSubsystem::Now(*Avatar->GetWorld()));
    if (!Pulse) {
        if (auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar)) Life->MarkInCombat();
    }
    FMythicResolvedCombatTextEvent Text;
    Text.SourceActor = Avatar;
    Text.WorldLocation = Contact.Trace.ImpactPoint;
    Text.PresentationTag = ResolveRunePresentationTag(Context);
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

    Event.EventTag = GAS_EVENT_DMG_DELIVERED;
    Event.Instigator = Event.ContextHandle.GetOriginalInstigator();
    Event.OptionalObject = Spec ? Spec->Def.Get() : Status->EffectToApply.GetDefaultObject();
    Event.InstigatorTags = Spec ? *Spec->CapturedSourceTags.GetAggregatedTags() : Pulse->SourceTags;
    AppendHitTags(Event.ContextHandle, Event.InstigatorTags);
    Event.TargetTags = Receipt.Tags;
    Event.EventMagnitude = Receipt.Dealt;
    if (!Pulse) DispatchHit(Source, Event, nullptr);
    if (!IsValid(&Source) || Source.GetAvatarActor() != Avatar) return;
    auto *Mythic = Cast<UMythicAbilitySystemComponent>(&Source);
    FGameplayCueParameters Cue;
    Cue.Location = Contact.Trace.ImpactPoint;
    Cue.Instigator = Avatar;
    if (Receipt.bCritical && Mythic) Mythic->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_Crit, Cue);
    if (Receipt.bKilled) {
        FMythicTerminalKill Kill;
        Kill.Source = Avatar;
        Kill.VictimId = Contact.Target.Id;
        Kill.Location = Receipt.Location;
        Kill.NpcRole = Receipt.Role;
        Kill.bHostile = Receipt.bHostile;
        Event.EventTag = GAS_EVENT_KILL;
        Event.EventMagnitude = Receipt.Dealt - Receipt.Absorbed;
        DispatchHit(Source, Event, &Kill);
        if (IsValid(Mythic) && Mythic->GetAvatarActor() == Avatar) Mythic->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_KillConfirm, Cue);
    }
}

void UMythicAttributeSet_Life::SendEventToOwner(const FGameplayEffectModCallbackData &Data, UAbilitySystemComponent *OwnerASC, AActor *Instigator,
                                                FGameplayTag EventTag, float Magnitude) {
    if (OwnerASC) {
        FGameplayEventData Payload;
        BuildDamageEventPayload(Data, Instigator, Instigator, EventTag, Magnitude, Payload);
        OwnerASC->HandleGameplayEvent(EventTag, &Payload);
    }
}

void UMythicAttributeSet_Life::ReceiveHealing(FGameplayEventData &Event) {
    UE::MassAbilities::FResourceBalance Health{GetHealth()};
    const auto Gain = Health.Gain(Event.EventMagnitude, GetMaxHealth());
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle)) {
        Context->ResolvedHealing = {Gain.Attempted, Gain.Gained, Gain.Unused()};
    }
    if (Gain.Attempted == 0.f) return;

    auto *Owner = GetOwningAbilitySystemComponent();
    auto *Sender = Event.ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
    AActor *Instigator = Event.ContextHandle.GetOriginalInstigator();
    AActor *Victim = Owner ? Owner->GetAvatarActor() : nullptr;
    AActor *Source = Sender && Sender->GetAvatarActor() ? Sender->GetAvatarActor() : Instigator;
    if (Gain.Gained > 0.f) SetHealth(Health.Value, Event.ContextHandle);
    RefreshOutOfHealthLatch();

    // Use the captured recipient. A callback can replace the avatar before the next notification.
    if (!IsValid(Owner) || Owner->GetAvatarActor() != Victim) return;
    if (IsValid(Sender)) Sender->HandleGameplayEvent(GAS_EVENT_HEAL_DELIVERED, &Event);
    if (!IsValid(Owner) || Owner->GetAvatarActor() != Victim) return;
    Event.EventTag = GAS_EVENT_HEAL_RECEIVED;
    Event.Target = Instigator;
    Owner->HandleGameplayEvent(Event.EventTag, &Event);

    if (!IsValid(Owner) || !Owner->IsOwnerActorAuthoritative() || Owner->GetAvatarActor() != Victim
        || !IsValid(Instigator) || !IsValid(Source) || !IsValid(Victim) || Source == Victim
        || Instigator == Owner->GetOwnerActor() || Sender == Owner) return;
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

void UMythicAttributeSet_Life::PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) {
    Super::PostGameplayEffectExecute(Data);
    if (Data.EvaluatedData.Attribute == GetEncounterStrainAttribute()) {
        if (const UWorld *World = Data.Target.GetWorld()) StrainWrittenAt = UMythicClockSubsystem::Now(*World);
        return;
    }
    if (UMythicGE_RestoreCondition::IsNeutralWrite(Data)) return;

    const FGameplayEffectContextHandle &EffectContext = Data.EffectSpec.GetEffectContext();
    AActor *Instigator = EffectContext.GetOriginalInstigator();
    AActor *Causer = EffectContext.GetEffectCauser();
    auto InstigatorASC = EffectContext.GetOriginalInstigatorAbilitySystemComponent();
    auto ASC = this->GetOwningAbilitySystemComponent();
    const auto RecordAcceptedDamage = [this, ASC, InstigatorASC, &Data](float PreviousHealth, float DamageMagnitude,
        float HealthLost, bool bLethal, bool bPeriodic, bool bDirectHealth, AActor *Source, AActor *Victim,
        const FMythicGameplayEffectContext *Context, UMythicLifeComponent *VictimLife, bool bCountStrike,
        float ViolenceWeight, float StrainWeight, EMythicActionCategory ActionCategory) {
        if (!ASC || !ASC->IsOwnerActorAuthoritative() || HealthLost <= 0.0f) {
            return;
        }
        if (VictimLife) {
            if (bCountStrike && VictimLife->StrikesTaken < MAX_int32) ++VictimLife->StrikesTaken;
            if (bLethal) {
                VictimLife->CaptureLethalKillContext(&Data.EffectSpec, DamageMagnitude, PreviousHealth, !bDirectHealth);
            }
            if (Victim && Source != Victim) {
                if (ViolenceWeight > 0.f) {
                    if (auto *Actions = Victim->GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()) {
                        Actions->GetCombatIncidents().Accept(Source, *Victim, Context && !bPeriodic ? Context->HitRolls : MythicCombat::FHitRollKey{},
                            HealthLost * ViolenceWeight, bLethal, bCountStrike && Source && !bLethal ? &VictimLife->LastStrike : nullptr,
                            ActionCategory, Context && (bPeriodic || Context->MassSource) ? Context->StatusSource : FMythicEntityId{});
                    }
                }
                if (Source && InstigatorASC && StrainWeight > 0.f) {
                    if (auto *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Victim->GetWorld())) {
                        LivingWorld->RecordEncounterDamage(*InstigatorASC, *ASC, HealthLost, GetMaxHealth(), StrainWeight, bLethal);
                    }
                } else if (Context && Context->MassSource && StrainWeight > 0.f) {
                    const MythicEncounter::FWound Wound(HealthLost, GetMaxHealth(), StrainWeight, bLethal);
                    AddEncounterStrain(*ASC, Wound.Victim, UMythicClockSubsystem::Now(*Victim->GetWorld()));
                }
            }
        }
    };

    const auto SettleDamage = [&](float HealthBeforeDamage, float DamageDone, float AppliedHealthDamage, bool bDirectHealth) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DamageSettlement);
        const bool bAuthoritative = ASC && ASC->IsOwnerActorAuthoritative();
        FMythicGameplayEffectContext *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(EffectContext);
        TOptional<TGuardValue<FGameplayTag>> DirectOrigin;
        if (bDirectHealth && MythicCtx) {
            DirectOrigin.Emplace(MythicCtx->DamageOrigin, ResolveHealthLossOrigin(MythicCtx->DamageOrigin, Data.EffectSpec.GetPeriod()));
        }
        AActor *Victim = ASC ? ASC->GetAvatarActor() : nullptr;
        auto *Life = UMythicLifeComponent::FindHealthComponent(Victim);
        const bool bPractice = Life && Life->IsPracticeTarget();
        const bool bLethalHit = ComputeOutOfHealthLatch(GetHealth()) && !bOutOfHealth;
        const float LethalMagnitude = bDirectHealth ? AppliedHealthDamage : DamageDone;
        if (bLethalHit && bPractice && bAuthoritative) {
            Life->ServerSetHealthFraction(1.f);
        } else if (bLethalHit && !bInDeathPreHook && bAuthoritative) {
            TGuardValue<bool> ReentryGuard(bInDeathPreHook, true);
            SendEventToOwner(Data, ASC, Instigator, GAS_EVENT_DEATH_PRE, LethalMagnitude);
        }
        if (bLethalHit) {
            ConsumeDeathHandled();
        }

        const bool bKilledThisApplication = ComputeOutOfHealthLatch(GetHealth()) && !bOutOfHealth;
        if (bKilledThisApplication) {
            bOutOfHealth = true;
        }
        AActor *Source = InstigatorASC && InstigatorASC->GetAvatarActor() ? InstigatorASC->GetAvatarActor() : Instigator;
        const bool bExternal = Instigator && ASC && Source && Source != Victim && Instigator != ASC->GetOwnerActor() && InstigatorASC != ASC;
        const bool bPeriodic = Data.EffectSpec.GetPeriod() > 0.f || (MythicCtx && MythicCtx->DamageOrigin == GAS_HIT_PERIODIC);
        const bool bDirectExternalHit = bExternal && !bPeriodic;
        const FGameplayTag Origin = bPeriodic ? FGameplayTag(GAS_HIT_PERIODIC) : MythicCtx ? MythicCtx->DamageOrigin : FGameplayTag{};
        const auto *OriginRules = Origin.IsValid() ? GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(Origin) : nullptr;
        const auto *Rules = bDirectHealth ? nullptr : OriginRules;
        const float ViolenceWeight = Origin.IsValid() ? (OriginRules ? OriginRules->ViolenceWeight : 0.f) : 1.f;
        const float StrainWeight = Origin.IsValid() ? (OriginRules ? OriginRules->EncounterStrainWeight : 0.f) : 1.f;
        const bool bWearArmor = Rules && Rules->bWearArmor;
        const bool bCountStrike = Rules && Rules->bCountStrike;
        const auto *Status = bPeriodic ? ResolvePeriodicStatusDefinition(Data.EffectSpec.GetPeriod(), EffectContext) : nullptr;
        const EMythicActionCategory ActionCategory = UMythicCombatSettings::ResolveActionCategory(
            Origin, Status ? Status->StatusType : FGameplayTag{},
            MythicCtx ? MythicCtx->ActionFacets : FGameplayTagContainer{},
            Data.EffectSpec.CapturedSourceTags.GetAggregatedTags());
        const FMythicTerminalKill TerminalKill = bAuthoritative && bKilledThisApplication
            ? FMythicTerminalKill::Capture(Source, Victim) : FMythicTerminalKill();
        const bool bVictimHasLife = Life && Life->IsInitialized();
        const float ShieldAbsorbed = !bDirectHealth && MythicCtx ? ResolveAppliedShieldDamage(MythicCtx->GetShieldAbsorbed()) : 0.f;

        // Publish the exact settlement before callbacks can heal, kill, or recycle the recipient.
        if (MythicCtx) {
            if (bDirectHealth) {
                MythicCtx->ResolvedDamage = {};
                MythicCtx->ResolvedDamage.bAccepted = AppliedHealthDamage > 0.f;
                MythicCtx->ResolvedDamage.Attempted = DamageDone;
            }
            MythicCtx->ResolvedDamage.Origin = Origin;
            MythicCtx->ResolvedDamage.Status = Status ? Status->StatusType : FGameplayTag{};
            MythicCtx->ResolvedDamage.bPeriodic = bPeriodic;
            MythicCtx->ResolvedDamage.bCanStagger = Rules && Rules->bCanStagger;
            MythicCtx->ResolvedDamage.HealthLost = AppliedHealthDamage;
            MythicCtx->ResolvedDamage.ShieldAbsorbed = ShieldAbsorbed;
            MythicCtx->ResolvedDamage.bKilled = bKilledThisApplication;
        }
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        MythicCombatQA::RecordLife(ASC, TEXT("settled"), Source, &Data, HealthBeforeDamage,
                                   AppliedHealthDamage, ShieldAbsorbed, bKilledThisApplication, bDirectHealth);
#endif
        if (!bPractice) {
            RecordAcceptedDamage(HealthBeforeDamage, DamageDone, AppliedHealthDamage, bKilledThisApplication, bPeriodic,
                bDirectHealth, Source, Victim, MythicCtx, Life, bCountStrike, ViolenceWeight, StrainWeight, ActionCategory);
        }
        if (!bDirectHealth) {
            if (auto* MythicASC = Cast<UMythicAbilitySystemComponent>(ASC)) MythicASC->PublishOwnedShieldDamage(EffectContext);
        }
        const float TotalDealt = (bDirectHealth ? AppliedHealthDamage : DamageDone) + ShieldAbsorbed;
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
                FGameplayEventData HitEventPayload;
                BuildDamageEventPayload(Data, Instigator, ASC->GetAvatarActor(), GAS_EVENT_DMG_DELIVERED, TotalDealt,
                                        HitEventPayload);
                if (bDirectExternalHit && InstigatorASC) {
                    InstigatorASC->HandleGameplayEvent(GAS_EVENT_DMG_DELIVERED, &HitEventPayload);
                }
                HitEventPayload.EventTag = GAS_EVENT_DMG_RECEIVED;
                HitEventPayload.Target = Instigator;
                ASC->HandleGameplayEvent(GAS_EVENT_DMG_RECEIVED, &HitEventPayload);
            }

            if (bAuthoritative && (!bDirectHealth || bExternal)) {
                if (IsValid(Life) && ASC->GetAvatarActor() == Victim) Life->MarkInCombat();
                if (bDirectExternalHit) {
                    if (UMythicLifeComponent *AttackerLife = UMythicLifeComponent::FindHealthComponent(Source)) {
                        AttackerLife->MarkInCombat();
                    }
                }
            }

            if (!bDirectHealth && bAuthoritative) {
                TRACE_COUNTER_INCREMENT(MythicCombatSettled);
            }
            if (bWearArmor && bAuthoritative && ASC->GetAvatarActor() == Victim) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ArmorWear);
                if (const auto *Provider = Cast<IInventoryProviderInterface>(ASC->GetOwnerActor())) {
                    if (UMythicInventoryComponent *Inventory = Provider->GetEquipmentInventory()) {
                        Inventory->ServerApplyArmorWear();
                    }
                }
            }
        }
        if (!bKilledThisApplication || !bAuthoritative || ASC->GetAvatarActor() != Victim || !TerminalKill.IsSameVictim(Victim)) {
            return;
        }
        SendEventToOwner(Data, ASC, Instigator, GAS_EVENT_DEATH, LethalMagnitude);
        if (bVictimHasLife && !ASC->HasMatchingGameplayTag(GAS_STATE_DEAD)) {
            if (MythicCtx) MythicCtx->ResolvedDamage.bKilled = false;
            return;
        }
        if (bExternal && TerminalKill.IsSameVictim(Victim) && IsValid(InstigatorASC) && InstigatorASC->GetAvatarActor() == Source) {
            SendEventToInstigator(Data, Instigator, InstigatorASC, ASC, GAS_EVENT_KILL, LethalMagnitude, &TerminalKill);
            if (auto *KillerASC = Cast<UMythicAbilitySystemComponent>(InstigatorASC)) {
                FGameplayCueParameters CueParams;
                CueParams.Location = TerminalKill.Location;
                CueParams.Instigator = Instigator;
                KillerASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_Combat_KillConfirm, CueParams);
            }
        } else if (!IsValid(InstigatorASC) && bPeriodic && Status && MythicCtx && MythicCtx->StatusSource.IsValid()
                && TerminalKill.IsSameVictim(Victim)) {
            if (auto *Living = Victim->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                FMythicTriggerParty Other;
                Other.ReadActor(*Victim);
                Living->MassCombat().ReportStatusKill({MythicCtx->StatusSource, Status->StatusType, MythicCtx->EventRolls(),
                    MythicCtx->SourceActivationId, MythicCtx->RollBranch, MythicCtx->GetReactions()}, Other);
            }
        }
    };

    if (Data.EvaluatedData.Attribute == GetDamageAttribute()) {
        const float RawDamage = GetDamage();
        SetDamage(0.0f);
        if (bOutOfHealth) {
            return;
        }
        const float DamageDone = FMath::IsFinite(RawDamage) ? FMath::Max(0.0f, RawDamage) : 0.0f;
        const float HealthBeforeDamage = GetHealth();
        const float HealthAfterDamage = FMath::Clamp(HealthBeforeDamage - DamageDone, 0.0f, GetMaxHealth());
        SetHealth(HealthAfterDamage, EffectContext);
        SettleDamage(HealthBeforeDamage, DamageDone, ResolveAppliedHealthDamage(HealthBeforeDamage, HealthAfterDamage), false);
    }
    else if (Data.EvaluatedData.Attribute == GetHealingAttribute()) {
        const float Amount = GetHealing();
        SetHealing(0.f);
        FGameplayEventData Event;
        BuildDamageEventPayload(Data, Instigator, ASC ? ASC->GetAvatarActor() : nullptr, GAS_EVENT_HEAL_DELIVERED, Amount, Event);
        ReceiveHealing(Event);
    }
    else if (Data.EvaluatedData.Attribute == GetHealthChangeAttribute()) {
        const auto &Mod = Data.EvaluatedData;
        SetHealthChange(0.f);
        const float Before = GetHealth();
        const float Result = FAggregator::StaticExecModOnBaseValue(Before, Mod.ModifierOp, Mod.Magnitude);
        if (!FMath::IsFinite(Result)) return;
        const float After = FMath::Clamp(Result, 0.f, GetMaxHealth());
        SetHealth(After, EffectContext);
        const float Removed = ResolveAppliedHealthDamage(Before, After);
        if (Removed > 0.f) {
            SettleDamage(Before, FMath::Max(Removed, Before - Result), Removed, true);
        } else {
            RefreshOutOfHealthLatch();
        }
    }
}

void UMythicAttributeSet_Life::ResetForRespawn() {
    SetHealth(GetMaxHealth());
    bOutOfHealth = false;
    if (UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent()) {
        if (ASC->IsOwnerActorAuthoritative()) {
            if (GetEncounterStrain() > 0.f) UMythicGE_EncounterStrain::Apply(*ASC, 0.f);
            UMythicLifeComponent::SetReplicatedStateTag(ASC, GAS_STATE_DYING, false);
            UMythicLifeComponent::SetReplicatedStateTag(ASC, GAS_STATE_DEAD, false);

            if (const UMythicAttributeSet_Defense *DefenseConst = ASC->GetSet<UMythicAttributeSet_Defense>()) {
                const_cast<UMythicAttributeSet_Defense *>(DefenseConst)->ResetCcAndBuildupState();
            }
        }
    }
}

bool UMythicAttributeSet_Life::ModifierLowersPool(const FGameplayModifierEvaluatedData &Mod, float Current) {
    switch (Mod.ModifierOp) {
        case EGameplayModOp::Override:
            return Mod.Magnitude < Current;
        case EGameplayModOp::MultiplyAdditive:
        case EGameplayModOp::MultiplyCompound:
            return Current > 0.0f && Mod.Magnitude < 1.0f;
        case EGameplayModOp::DivideAdditive:
            return Current > 0.0f && Mod.Magnitude > 1.0f;
        default:
            return Mod.Magnitude < 0.0f;
    }
}

void UMythicAttributeSet_Life::RefreshOutOfHealthLatch() {
    bOutOfHealth = ComputeOutOfHealthLatch(GetHealth());
}

bool UMythicAttributeSet_Life::ConsumeDeathHandled() {
    UAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();
    if (!ASC || !ASC->IsOwnerActorAuthoritative() || !ASC->HasMatchingGameplayTag(GAS_PIPELINE_DEATH_HANDLED)) {
        return false;
    }
    SetHealth(FMath::Max(GetHealth(), 1.0f));
    RefreshOutOfHealthLatch();
    UMythicLifeComponent::SetReplicatedStateTag(ASC, GAS_PIPELINE_DEATH_HANDLED, false);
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
