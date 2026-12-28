#include "GAS/Combat/MythicTriggerState.h"

#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/Abilities/MythicDamageAction.h"
#include "Stats/MythicTags_Stats.h"
#include "Settings/MythicCombatSettings.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/MythicHealthBands.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTagComponent.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"

bool FMythicTriggerCondition::Matches(const FGameplayTagContainer &WorldTags, const FGameplayTagContainer &EventTags,
        const FGameplayTagContainer &SourceTags, const FGameplayTagContainer &TargetTags,
        float SourceHealth, float TargetHealth) const {
    return SourceHealth >= SourceHealthMin && SourceHealth <= SourceHealthMax
        && TargetHealth >= TargetHealthMin && TargetHealth <= TargetHealthMax
        && (!RequiredWorldTag.IsValid() || WorldTags.HasTag(RequiredWorldTag))
        && (!RequiredEventTag.IsValid() || EventTags.HasTag(RequiredEventTag))
        && (SourceQuery.IsEmpty() || SourceQuery.Matches(SourceTags))
        && (TargetQuery.IsEmpty() || TargetQuery.Matches(TargetTags));
}

EMythicTriggerFacing FMythicTriggerCondition::ResolveFacing(const FVector &OtherForward, const FVector &OtherToOwner, float Threshold) {
    const auto Facing = MythicCombat::OtherFacingOwner(OtherForward, OtherToOwner);
    if (!Facing.IsSet()) return EMythicTriggerFacing::Any;
    const float Dot = Facing.GetValue();
    const float Bound = FMath::Clamp(Threshold, 0.0f, 1.0f);
    if (Dot >= Bound) {
        return EMythicTriggerFacing::Front;
    }
    if (Dot <= -Bound) {
        return EMythicTriggerFacing::Behind;
    }
    return EMythicTriggerFacing::Flank;
}

const FMythicTriggerParty *FMythicTriggerParty::ResolveTarget(const FMythicTriggerSpec &Rule,
        const FMythicTriggerParty &Owner, const FMythicTriggerParty &Other) {
    const auto &Origin = Rule.Target == EMythicTriggerTarget::Self ? Owner : Other;
    return Origin.IsPresent() ? &Origin : nullptr;
}

FMythicTalentBurst::FMythicTalentBurst(const UTalentDefinition &Definition)
    : Damage(Definition.Reservoir.Capacity * Definition.Reservoir.Multiplier), Radius(Definition.Reservoir.Radius),
      Roll{FGuid::NewGuid()}, Source(&Definition) {}

void FMythicTalentBurst::Gather(UWorld &World, const FMythicTriggerParty &Owner, TArray<FMythicCombatQueryHit> &Out) const {
    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = Owner.Contact.Actor.Get();
    Filter.SourceEntityId = Owner.Contact.EntityId;
    Filter.bFilterByHarm = true;
    Filter.bSpareBystanders = true;
    Filter.bExcludeDowned = true;
    Filter.bRequireAbilityTarget = true;
    Filter.bRequireLineOfSight = true;
    FMythicCombatQueryResolver::QuerySphere(World, Owner.Contact.ImpactPoint, Radius, Filter, Out);
}

void FMythicTalentBurst::Release(UMythicCombatComponent &Owner) const {
    auto *Body = Owner.GetAvatarActor();
    if (!IsValid(Body) || !Body->HasAuthority() || !Source.IsValid()) return;
    auto &World = *Body->GetWorld();
    FMythicTriggerParty Wearer;
    Wearer.ReadActor(*Body);
    TArray<FMythicCombatQueryHit> Hits;
    Gather(World, Wearer, Hits);
    if (Hits.IsEmpty()) return;

    // A reaction from the first enemy must not alter the damage to the next.
    const auto Stats = Owner.GetStats();
    if (!Stats) return;
    auto From = MakeShared<FMythicAbilityActionSource>();
    From->StateTags = Wearer.Tags;
    if (!From->CaptureCombatStats(*Stats)) return;
    From->ControlDamageMultiplier = UMythicStatusRegistry::GetControlReductionMultiplier(
        &Owner, GAS_DEBUFF_WEAKENED, GetDefault<UMythicCombatSettings>()->WeakenedDamagePenalty);
    auto Action = MakeShared<FMythicAbilityActionSnapshot>();
    Action->Source = From;
    Action->RolledDamage = Damage;
    Action->ActionId = Source->GetFName();
    FMythicMassDamageSource Packet;
    Packet.Capture(Owner, {});
    auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    for (const auto &Hit : Hits) {
        if (!IsValid(Body) || Owner.GetAvatarActor() != Body) break;
        auto Handle = Owner.MakeEffectContext();
        Handle.AddSourceObject(Source.Get());
        const auto Trace = Hit.ToHitResult(Wearer.Contact.ImpactPoint);
        Handle.AddHitResult(Trace);
        auto *Context = Handle.Get();
        if (!Context) break;
        Context->ActionSnapshot = Action;
        Context->ActionShare = 1.f;
        Context->ActionId = Action->ActionId;
        Context->SourceRolls = Roll;
        Context->SourceActivationId = Roll.IncidentId;
        Context->DamageOrigin = GAS_HIT_TALENT;
        if (Hit.Kind == EMythicCombatQueryHitKind::MassEntity && Living && Mass) {
            MythicCombat::ApplyMassContact(Living->MassCombat(), Mass->GetMutableEntityManager(),
                {{Hit.MassEntity, Hit.EntityId}, Trace}, Wearer.Contact.EntityId, {}, Owner, Handle, Packet);
        } else if (auto *Other = Hit.Actor.Get()) {
            MythicCombat::ApplyActorContact(Owner, *Other, Handle, Packet);
        }
    }
}

bool FMythicTriggerState::CanStore(FGameplayTag Origin) {
    return Origin == GAS_HIT_DIRECTWEAPON || Origin == GAS_HIT_NATURALATTACK || Origin == GAS_HIT_SKILL
        || Origin == GAS_HIT_PERIODIC || Origin.MatchesTag(GAS_HIT_RUNE);
}

void FMythicTriggerParty::ReadActor(AActor &Actor) {
    Contact.Actor = &Actor;
    Contact.EntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(&Actor);
    Contact.ImpactPoint = Actor.GetActorLocation();
    Forward = Actor.GetActorForwardVector();
    const auto *ASC = UMythicCombatComponent::Find(&Actor);
    if (!ASC) return;
    Tags = UMythicTagComponent::Read(ASC);
    Health = FMythicHealthBandRules::FractionOf(ASC->GetHealth(), ASC->GetStat(STAT_MAX_HEALTH));
}

struct FMythicPowerState {
    FMythicTalentMeter Meter;
    FGuid Well;
    float Fraction = 0.f;
    TArray<TWeakObjectPtr<UTalentDefinition>> Eligible;
    TSharedPtr<FMythicTriggerState> Active;
    bool bDraws = false;

    bool Resume(FGuid Item, TConstArrayView<FMythicTalentProgress> Progress) {
        Active.Reset();
        if (Meter.Borrowed.IsNull()) return true;
        const auto *Power = Meter.Borrowed.Get();
        if (!Power || !Eligible.Contains(Power)) return false;
        const auto Amount = [this](FGameplayTag Tag, float Default) { return Meter.Draw.Resolve(Tag, Default); };
        auto Next = MakeShared<FMythicTriggerState>();
        if (!Next->Bind(Power->Triggers, Power->GetPathName(), Amount, Item, Progress)) return false;
        Active = MoveTemp(Next);
        return true;
    }
};

bool FMythicTriggerState::Bind(const UTalentDefinition &Definition, FGuid Item, const FTalentSpec &Talent,
        TConstArrayView<FTalentSpec> Peers, const FGameplayTagContainer *ItemTags) {
    if (!Definition.HasSharedRules() || Talent.bSuppressed) return false;
    const auto Resolve = [&Talent](FGameplayTag Parameter, float Default) { return Talent.Resolve(Parameter, Default); };
    if (!Bind(Definition.Triggers, Definition.GetPathName(), Resolve, Item, Talent.Progress)) return false;
    if (Definition.Draw.KillsPerDraw || Definition.Reservoir.IsValid()) {
        PowerState = MakeShared<FMythicPowerState>();
        auto &State = *PowerState;
        State.Meter = Talent.Meter;
        State.Well = Talent.SourceSocketGuid;
        State.bDraws = Definition.Draw.KillsPerDraw > 0;
        if (State.Meter.Kills < 0 || !FMath::IsFinite(State.Meter.Stored) || State.Meter.Stored < 0.f) return false;
        if (Definition.Reservoir.IsValid()) {
            State.Fraction = Resolve(Definition.Reservoir.FractionParameter, Definition.Reservoir.Fraction);
            if (!(State.Fraction > 0.f && State.Fraction <= 1.f)) return false;
            State.Meter.Stored = FMath::Min(State.Meter.Stored, Definition.Reservoir.Capacity);
            return State.Meter.Borrowed.IsNull();
        }
        for (UTalentDefinition *Choice : Definition.Draw.Choices) {
            if (ItemTags && !UTalentFragment::IsTalentAllowedOnItem(Choice->AllowedItemTypes, *ItemTags)) continue;
            if (Peers.ContainsByPredicate([Choice](const auto &Copy) { return Copy.TalentDef.Get() == Choice; })) continue;
            State.Eligible.Add(Choice);
        }
        return State.Resume(Item, Talent.Progress);
    }
    return true;
}

const UTalentDefinition *FMythicTriggerState::Borrowed() const {
    return PowerState ? PowerState->Meter.Borrowed.Get() : nullptr;
}

bool FMythicTriggerState::ListensFor(FGameplayTag Tag) const {
    if (PowerState && PowerState->bDraws) {
        return Tag == GAS_EVENT_KILL || (PowerState->Active && PowerState->Active->ListensFor(Tag));
    }
    return Listeners.ContainsByPredicate([Tag](const auto &Listener) { return Listener.Event == Tag; });
}

bool FMythicTriggerState::IsDirty() const {
    return bDirty || (PowerState && PowerState->Active && PowerState->Active->IsDirty());
}

void FMythicTriggerState::Saved() {
    bDirty = false;
    if (PowerState && PowerState->Active) PowerState->Active->Saved();
}

bool FMythicTriggerState::CountKill(const UTalentDefinition &Power, TFunctionRef<bool(const UTalentDefinition *)> InUse) {
    if (!PowerState || !PowerState->bDraws || Power.Draw.KillsPerDraw <= 0) return false;
    auto &State = *PowerState;
    auto &Meter = State.Meter;
    bDirty = true;
    if (Meter.Kills == MAX_int64) Meter.Kills = 0;
    if (++Meter.Kills % Power.Draw.KillsPerDraw) return false;

    TArray<UTalentDefinition *, TInlineAllocator<8>> Options;
    for (const auto &Candidate : State.Eligible) {
        auto *Choice = Candidate.Get();
        if (Choice && Choice != Borrowed() && !InUse(Choice)) Options.Add(Choice);
    }
    const uint32 Seed = HashCombine(HashCombine(Branch, GetTypeHash(State.Well)), GetTypeHash(Meter.Kills));
    FRandomStream Random(Seed);
    Meter.Borrowed = nullptr;
    Meter.Draw = {};
    if (!Options.IsEmpty()) {
        auto *Next = Options[Random.RandRange(0, Options.Num() - 1)];
        Meter.Borrowed = Next;
        Meter.Draw = FAbilityRollSpec(Next->AbilityDef, Random);
    }
    // Even an exhausted pool retires its previous grant. No cooldown or counter transfers to the new power.
    if (!State.Resume(Grant.Source, {})) Meter.Borrowed.Reset();
    if (State.Active) State.Active->bDirty = true;
    return true;
}

bool FMythicTriggerState::Absorb(const UTalentDefinition &Power, float &Damage) {
    const auto &Rule = Power.Reservoir;
    if (!PowerState || !Rule.IsValid() || !FMath::IsFinite(Damage) || Damage <= 0.f) return false;
    auto &Stored = PowerState->Meter.Stored;
    const float Room = FMath::Max(0.f, Rule.Capacity - Stored);
    const float Taken = FMath::Min(Damage * PowerState->Fraction, Room);
    Damage -= Taken;
    bDirty = true;
    if (Taken < Room) {
        Stored += Taken;
        return false;
    }
    Stored = 0.f;
    return true;
}

bool FMythicTriggerState::Bind(TConstArrayView<FMythicTriggerSpec> Rules, const FString &Path,
        TFunctionRef<float(FGameplayTag, float)> Value, FGuid Item, TConstArrayView<FMythicTalentProgress> Progress) {
    Grant = {Item, FName(Path)};
    Branch = GetTypeHash(Path);
    if (Item.IsValid()) Branch = HashCombine(Branch, GetTypeHash(Item));
    Listeners.Reserve(Rules.Num());
    Grants.Reserve(Rules.Num());
    for (const auto &Rule : Rules) {
        const auto Index = Listeners.Num();
        const auto Event = Rule.TriggerEvent;
        if (!Event.IsValid() || Rule.MaxTargets < 0) return false;
        const auto Handle = Grants.Give(Event);
        if (!Handle.IsValid()) return false;
        const float Seconds = Value(Rule.DurationParameter, Rule.Duration);
        Listeners.Add({Event, Handle, {Value(Rule.ChanceParameter, Rule.Chance), Value(Rule.RadiusParameter, Rule.Radius),
            FMath::IsFinite(Seconds) && Seconds > 0.f ? Seconds : 0.f}});
        if (!Progress.IsValidIndex(Index)) continue;
        const auto &Prior = Progress[Index];
        if (Prior.Event == Event && !Grants.Restore(Handle, Event, {Prior.ReadyAt, Prior.Count})) return false;
    }
    return true;
}

bool FMythicTriggerState::Save(FTalentSpec &Talent) const {
    if (!IsDirty()) return true;
    if (Depth) return false;
    if (PowerState) {
        Talent.Meter = PowerState->Meter;
        if (PowerState->Active) return PowerState->Active->Save(Talent);
    }
    Talent.Progress.Reset(Listeners.Num());
    for (const auto &Listener : Listeners) {
        const auto *Current = Grants.Inspect(Listener.Grant, Listener.Event);
        if (!Current) return false;
        Talent.Progress.Add({Listener.Event, Current->Count, Current->ReadyAt});
    }
    return true;
}

void FMythicTriggerParty::ReadSource(UWorld &World, const FMythicEntityId &Id) {
    if (!Id.IsValid()) return;
    if (auto *Actor = MythicCombat::FIncidents::ResolveSource(World, Id)) {
        ReadActor(*Actor);
        return;
    }
    const auto Row = MythicCurrency::ResolveNpc(World, Id);
    if (!Row.IsSet()) return;
    auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    MythicMassCombat::FEventTarget Participant;
    if (Living && Mass && Living->MassCombat().Describe(Mass->GetMutableEntityManager(), {Row.GetEntity(), Id}, Participant)) {
        Participant.Describe(Id, *this);
    }
}

void FMythicTriggerParty::ReadOther(const FMythicEventData &Event) {
    const auto *Incoming = Event.ContextHandle.Get();
    if (auto *Target = const_cast<AActor *>(Event.Target.Get())) {
        // A status event names its recipient as Target. The other participant is the one who applied it.
        if (Incoming && Event.OptionalObject && Event.OptionalObject.Get() == Incoming->GetStatusDefinition()) {
            if (IsValid(Target) && Target->GetWorld()) ReadSource(*Target->GetWorld(), Incoming->StatusSource);
            return;
        }
        // A player's damage event can name the player state. Aim at the body that made this hit.
        if (Target == Event.ContextHandle.GetInstigator()) {
            const auto *Source = FMythicEffectContext::FindSource(Event.ContextHandle);
            if (Source && Source->GetOwner() == Target) Target = Source->GetAvatarActor();
        }
        if (IsValid(Target)) ReadActor(*Target);
    } else if (Incoming && Incoming->MassParticipant) {
        Incoming->MassParticipant->Describe(Incoming->MassTarget, *this);
    }
}

void FMythicTriggerState::Dispatch(const UTalentDefinition &Talent, UMythicCombatComponent &SourceASC,
        const FMythicEventData *Payload, FGameplayTag EventTag, TFunctionRef<bool()> IsBound,
        TFunctionRef<bool(const UTalentDefinition *)> InUse) {
    const auto *Incoming = Payload ? Payload->ContextHandle.Get() : nullptr;
    const FGuid Activation = Incoming ? Incoming->SourceActivationId : FGuid();
    const auto Reactions = Incoming ? Incoming->GetReactions() : FMythicReactionPath{};
    const bool bPeriodic = Incoming && Incoming->DamageOrigin == GAS_HIT_PERIODIC;
    auto EventKey = Incoming ? Incoming->EventRolls() : MythicCombat::FHitRollKey{};
    auto *Owner = SourceASC.GetAvatarActor();
    if (!IsValid(Owner) || !Owner->HasAuthority()) return;
    auto *World = Owner->GetWorld();
    if (!World) return;
    FMythicTriggerParty Wearer, Other;
    Wearer.ReadActor(*Owner);
    if (Payload) Other.ReadOther(*Payload);
    const auto &Empty = FGameplayTagContainer::EmptyContainer;
    const auto &Tags = Payload ? Payload->InstigatorTags : Empty;
    const auto Read = [&SourceASC](const FMythicStat &Attribute, const FGameplayTagContainer &) {
        return Attribute.IsValid() && SourceASC.HasStat(Attribute)
            ? SourceASC.GetStat(Attribute) : 0.f;
    };
    MythicMassCombat::FAttack Source{Wearer.Contact.EntityId, Wearer.Contact.ImpactPoint, Wearer.Tags, Empty, Empty, GAS_HIT_TALENT, Read};
    Source.Activation = Activation;
    const auto ParentBranch = Incoming ? Incoming->RollBranch : 0u;
    const auto Active = [&] { return IsBound() && SourceASC.GetAvatarActor() == Owner; };
    if (!EventKey.IsValid()) EventKey = MythicCombat::ReserveHit(nullptr, Owner);
    const FMythicTriggerEvent Event{*World, EventTag, Tags, Wearer, Other, EventKey, ParentBranch, bPeriodic, Reactions};
    if (React(Talent, Event, Source, Active, InUse) && Active()) {
        UMythicStatusRegistry::PlayStatusCue(&SourceASC, TAG_GameplayCue_Affix_Proc);
    }
}

bool FMythicTriggerState::React(const UTalentDefinition &Power, const FMythicTriggerEvent &Event,
        MythicMassCombat::FAttack &Source, TFunctionRef<bool()> IsBound, TFunctionRef<bool(const UTalentDefinition *)> InUse) {
    if (!IsBound() || !Event.Key.IsValid()) return false;
    if (PowerState && PowerState->bDraws) {
        // An incoming kill can retire an effect. Never deliver that same kill to the new draw.
        if (Event.Tag == GAS_EVENT_KILL && CountKill(Power, InUse)) return Borrowed() != nullptr;
        const auto Active = PowerState->Active;
        const auto *Selected = Borrowed();
        return Active && Selected && Active->React(*Selected, Event, Source,
            [&] { return IsBound() && PowerState->Active == Active; }, InUse);
    }
    bool bApplied = false;
    for (int32 Index = 0; Index < Power.Triggers.Num() && IsBound(); ++Index) {
        if (Power.Triggers[Index].TriggerEvent == Event.Tag) bApplied |= Trigger(Index, Power, Event, Source, IsBound);
    }
    return bApplied;
}

bool FMythicTriggerState::Trigger(int32 Index, const UTalentDefinition &Talent, const FMythicTriggerEvent &Event,
        MythicMassCombat::FAttack &Source, TFunctionRef<bool()> IsBound) {
    const auto &Rule = Talent.Triggers[Index];
    const auto Apply = [&](FMythicCombatQueryHit &Hit, float ResistRoll, uint32 ChildBranch, float Duration,
            const FMythicReactionPath &Path) {
        if (!IsBound()) return false;
        Source.Branch = ChildBranch;
        Source.Reactions = Path;
        if (Hit.Kind == EMythicCombatQueryHitKind::MassEntity) {
            auto *Living = Event.World.GetSubsystem<UMythicLivingWorldSubsystem>();
            auto *Mass = Event.World.GetSubsystem<UMassEntitySubsystem>();
            return Living && Mass && Living->MassCombat().ApplyStatus(Mass->GetMutableEntityManager(), Source,
                {Hit.MassEntity, Hit.EntityId}, Rule.StatusToApply, Duration, Event.Key, ResistRoll);
        }
        auto *Recipient = Hit.Actor.Get();
        if (!Recipient) return false;
        if (Event.Owner.Contact.Kind == EMythicCombatQueryHitKind::MassEntity) {
            return UMythicStatusRegistry::ApplyFromMass(*Recipient, Source, Rule.StatusToApply, Duration, Event.Key, ResistRoll);
        }
        auto *Owner = Event.Owner.Contact.Actor.Get();
        auto *ASC = Owner ? UMythicCombatComponent::Find(Owner) : nullptr;
        if (!ASC) return false;
        const auto Resistance = UMythicStatusRegistry::GetStatusResistance(Recipient, Rule.StatusToApply);
        if (!MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(Resistance), ResistRoll)) return false;
        // A talent inherits the cause of a hit, never the hit's direct damage.
        auto Context = ASC->MakeEffectContext();
        Context.AddInstigator(Owner, Owner);
        Context.AddSourceObject(&Talent);
        auto *Child = Context.Get();
        if (!Child) return false;
        Child->DamageOrigin = GAS_HIT_TALENT;
        Child->SetReactions(Path);
        Child->SourceActivationId = Source.Activation;
        Child->SourceRolls = Event.Key;
        Child->RollBranch = ChildBranch;
        return UMythicStatusRegistry::ApplyStatusToActorWithContext(Recipient, Rule.StatusToApply, Owner, Duration, Context);
    };
    return Fire(Index, Rule, Event, Apply);
}

bool FMythicTriggerState::Fire(int32 Index, const FMythicTriggerSpec &Rule,
        const FMythicTriggerEvent &Event, TFunctionRef<bool(FMythicCombatQueryHit &, float, uint32, float, const FMythicReactionPath &)> Apply) {
    using namespace UE::MassAbilities;
    if (Rule.TriggerEvent != Event.Tag || !Event.Key.IsValid() || !Listeners.IsValidIndex(Index)
        || !FMath::IsFinite(Rule.InternalCooldown) || Rule.InternalCooldown < 0.f) return false;
    const auto &Amounts = Listeners[Index].Amounts;
    const auto &Owner = Event.Owner;
    const auto &Other = Event.Other;
    const FMythicReactionStep Step{Owner.Contact.EntityId, Other.Contact.EntityId,
        {Grant.Source, Grant.Definition, Index}, Event.Tag.GetTagName()};
    if (Event.Reactions.Contains(Step)) return false;
    const auto *Origin = FMythicTriggerParty::ResolveTarget(Rule, Owner, Other);
    if (!Origin) return false;
    const auto &Gate = Rule.Condition;
    if (Gate.RequiredFacing != EMythicTriggerFacing::Any) {
        if (!Other.IsPresent()) return false;
        const auto Facing = FMythicTriggerCondition::ResolveFacing(Other.Forward,
            Owner.Contact.ImpactPoint - Other.Contact.ImpactPoint, Gate.FacingThreshold);
        if (!FMythicTriggerCondition::PassesFacing(Gate.RequiredFacing, Facing)) return false;
    }
    FGameplayTagContainer WorldTags;
    if (Gate.RequiredWorldTag.IsValid()) {
        if (const auto *Env = Event.World.GetSubsystem<UMythicEnvironmentSubsystem>()) Env->AppendWorldTags(WorldTags);
    }
    if (!Gate.Matches(WorldTags, Event.Facets, Owner.Tags, Origin->Tags, Owner.Health, Origin->Health)) return false;

    const auto Clause = [&](uint64 Count) {
        const uint32 Seed = HashCombine(HashCombine(Branch, Event.Branch), static_cast<uint32>(Index));
        return Event.bPeriodic ? HashCombine(Seed, GetTypeHash(Count)) : Seed;
    };
    const auto Roll = [&](uint64 Count) {
        return MythicCombat::FHitRolls(Event.Key).Branch(Clause(Count)).Roll(MythicCombat::ERollLane::Trigger);
    };
    const auto Deliver = [&](uint64 Count) {
        auto Child = Event.Reactions;
        if (!Child.TryAppend(Step)) return false;
        const auto Seed = Clause(Count);
        const auto Rolls = MythicCombat::FHitRolls(Event.Key).Branch(Seed);
        const auto Send = [&](FMythicCombatQueryHit &Hit, int32 Recipient) {
            const float Resist = Rolls.Branch(Recipient).Roll(MythicCombat::ERollLane::ResistTrigger);
            return Apply(Hit, Resist, HashCombine(Seed, static_cast<uint32>(Recipient)), Amounts.Duration, Child);
        };
        if (Amounts.Radius <= 0.f) {
            auto Hit = Origin->Contact;
            return Send(Hit, 0);
        }
        FMythicCombatQueryFilter Filter;
        Filter.SourceActor = Owner.Contact.Actor.Get();
        Filter.SourceEntityId = Owner.Contact.EntityId;
        Filter.bFilterByHarm = true;
        Filter.bSpareBystanders = true;
        Filter.AimedAt = Other.Contact.EntityId;
        Filter.bRequireAbilityTarget = true;
        Filter.MaxResults = Rule.MaxTargets;
        TArray<FMythicCombatQueryHit> Recipients;
        FMythicCombatQueryResolver::QuerySphere(Event.World, Origin->Contact.ImpactPoint, Amounts.Radius, Filter, Recipients);
        bool bApplied = false;
        for (int32 I = 0; I < Recipients.Num(); ++I) bApplied |= Send(Recipients[I], I);
        return bApplied;
    };
    if (!Depth) Deliveries.Reset();
    TGuardValue<int32> Executing(Depth, Depth + 1);
    const FTrigger Trigger{uint32(FMath::Max(0, Rule.EveryNthEvent)), FTimespan::FromSeconds(Rule.InternalCooldown),
        MythicCombat::ClampProbability(Amounts.Chance)};
    const auto Time = FTimespan::FromSeconds(UMythicClockSubsystem::Now(Event.World));
    const auto Result = Grants.Dispatch(Listeners[Index].Grant, Event.Tag, Deliveries, ++Sequence, Trigger, Time, true, Roll, Deliver);
    bDirty |= Result == EDelivery::Counting || Result == EDelivery::CoolingDown || Result == EDelivery::Missed
        || Result == EDelivery::Rejected || Result == EDelivery::Applied;
    return Result == EDelivery::Applied;
}
