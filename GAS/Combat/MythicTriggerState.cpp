#include "GAS/Combat/MythicTriggerState.h"

#include "Engine/World.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/Combat/MythicImpactGeometry.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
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

void FMythicTriggerParty::ReadActor(AActor &Actor) {
    Contact.Actor = &Actor;
    Contact.EntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(&Actor);
    Contact.ImpactPoint = Actor.GetActorLocation();
    Forward = Actor.GetActorForwardVector();
    const auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Actor);
    if (!ASC) return;
    Tags = UMythicTagComponent::Read(ASC);
    if (const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>()) {
        Health = FMythicHealthBandRules::FractionOf(Life->GetHealth(), Life->GetMaxHealth());
    }
}

bool FMythicTriggerState::Bind(const UTalentDefinition &Definition, FGuid Item, const FTalentSpec &Talent) {
    if (!Definition.HasSharedRules()) return false;
    const auto Resolve = [&Talent](FGameplayTag Parameter, float Default) { return Talent.Resolve(Parameter, Default); };
    return Bind(Definition.Triggers, Definition.GetPathName(), Resolve, Item, Talent.Progress);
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
    if (!bDirty) return true;
    if (Depth) return false;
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

void FMythicTriggerParty::ReadOther(const FGameplayEventData &Event) {
    const auto *Incoming = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle);
    if (auto *Target = const_cast<AActor *>(Event.Target.Get())) {
        // A status event names its recipient as Target. The other participant is the one who applied it.
        if (Incoming && Event.OptionalObject && Event.OptionalObject.Get() == Incoming->GetStatusDefinition()) {
            if (IsValid(Target) && Target->GetWorld()) ReadSource(*Target->GetWorld(), Incoming->StatusSource);
            return;
        }
        // A player's damage event can name the player state. Aim at the body that made this hit.
        if (Target == Event.ContextHandle.GetOriginalInstigator()) {
            const auto *Source = Event.ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
            if (Source && Source->GetOwnerActor() == Target) Target = Source->GetAvatarActor();
        }
        if (IsValid(Target)) ReadActor(*Target);
    } else if (Incoming && Incoming->MassParticipant) {
        Incoming->MassParticipant->Describe(Incoming->MassTarget, *this);
    }
}

void FMythicTriggerState::Dispatch(const UTalentDefinition &Talent, UAbilitySystemComponent &SourceASC,
        const FGameplayEventData *Payload, FGameplayTag EventTag, TFunctionRef<bool()> IsBound) {
    const auto *Incoming = Payload ? FMythicGameplayEffectContext::ExtractEffectContext(Payload->ContextHandle) : nullptr;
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
    const auto Read = [&SourceASC](const FGameplayAttribute &Attribute, const FGameplayTagContainer &) {
        return Attribute.IsValid() && SourceASC.HasAttributeSetForAttribute(Attribute)
            ? SourceASC.GetNumericAttribute(Attribute) : 0.f;
    };
    MythicMassCombat::FAttack Source{Wearer.Contact.EntityId, Wearer.Contact.ImpactPoint, Wearer.Tags, Empty, Empty, GAS_HIT_TALENT, Read};
    Source.Activation = Activation;
    const auto ParentBranch = Incoming ? Incoming->RollBranch : 0u;
    const auto Active = [&] { return IsBound() && SourceASC.GetAvatarActor() == Owner; };
    for (int32 Index = 0; Index < Talent.Triggers.Num() && Active(); ++Index) {
        if (Talent.Triggers[Index].TriggerEvent != EventTag) continue;
        if (!EventKey.IsValid()) EventKey = MythicCombat::ReserveHit(nullptr, Owner);
        const FMythicTriggerEvent Event{*World, EventTag, Tags, Wearer, Other, EventKey, ParentBranch, bPeriodic, Reactions};
        if (Trigger(Index, Talent, Event, Source, Active) && Active()) {
            UMythicStatusRegistry::PlayStatusCue(&SourceASC, TAG_GameplayCue_Affix_Proc);
        }
    }
}

bool FMythicTriggerState::Trigger(int32 Index, const UTalentDefinition &Talent, const FMythicTriggerEvent &Event,
        MythicMassCombat::FAttack &Source, TFunctionRef<bool()> IsBound) {
    const auto &Rule = Talent.Triggers[Index];
    const auto Apply = [&](FMythicCombatQueryHit &Hit, float ResistRoll, uint32 ChildBranch, float Duration,
            const FMythicReactionPath &Path) {
        if (!IsBound()) return false;
        Source.Branch = ChildBranch;
        Source.Reactions = Path;
        auto *Recipient = Hit.Actor.Get();
        if (Hit.Kind == EMythicCombatQueryHitKind::MassEntity) {
            auto *Living = Event.World.GetSubsystem<UMythicLivingWorldSubsystem>();
            if (!Living) return false;
            Recipient = Living->FindHusk(Hit.MassEntity);
            if (!Recipient) {
                auto *Mass = Event.World.GetSubsystem<UMassEntitySubsystem>();
                return Mass && Living->MassCombat().ApplyStatus(Mass->GetMutableEntityManager(), Source,
                    {Hit.MassEntity, Hit.EntityId}, Rule.StatusToApply, Duration, Event.Key, ResistRoll);
            }
            if (MythicCombat::FIncidents::Identify(*Recipient) != Hit.EntityId) return false;
        }
        if (!Recipient) return false;
        if (Event.Owner.Contact.Kind == EMythicCombatQueryHitKind::MassEntity) {
            return UMythicStatusRegistry::ApplyFromMass(*Recipient, Source, Rule.StatusToApply, Duration, Event.Key, ResistRoll);
        }
        auto *Owner = Event.Owner.Contact.Actor.Get();
        auto *ASC = Owner ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Owner) : nullptr;
        if (!ASC) return false;
        const auto Resistance = UMythicStatusRegistry::GetStatusResistance(Recipient, Rule.StatusToApply);
        if (!MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(Resistance), ResistRoll)) return false;
        // A talent inherits the cause of a hit, never the hit's direct damage.
        auto Context = ASC->MakeEffectContext();
        Context.AddInstigator(Owner, Owner);
        Context.AddSourceObject(&Talent);
        auto *Child = FMythicGameplayEffectContext::ExtractEffectContext(Context);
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
