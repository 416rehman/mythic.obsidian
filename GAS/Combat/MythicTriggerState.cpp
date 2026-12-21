#include "GAS/Combat/MythicTriggerState.h"

#include "Engine/World.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"

bool FMythicTriggerSpec::CanApplyToMass() const {
    return TriggerEvent.IsValid() && StatusToApply.IsValid() && !EffectToApply;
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
    Health = UMythicGA_Triggered::GetHealthFraction(&Actor);
    if (auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Actor)) ASC->GetOwnedGameplayTags(Tags);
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
        if (!Event.IsValid() || Rule.MaxTargets < 0 || !UMythicGA_Triggered::HasPayload(Rule)) return false;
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
        const auto Facing = UMythicGA_Triggered::ResolveFacing(Other.Forward,
            Owner.Contact.ImpactPoint - Other.Contact.ImpactPoint, Gate.FacingThreshold);
        if (!UMythicGA_Triggered::PassesFacing(Gate.RequiredFacing, Facing)) return false;
    }
    FGameplayTagContainer WorldTags;
    if (Gate.RequiredWorldTag.IsValid()) {
        if (const auto *Env = Event.World.GetSubsystem<UMythicEnvironmentSubsystem>()) Env->AppendWorldTags(WorldTags);
    }
    if (!UMythicGA_Triggered::PassesCondition(Gate, WorldTags, Event.Facets, Owner.Tags, Origin->Tags, Owner.Health, Origin->Health)) return false;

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
        Filter.HarmScopeAbility = Event.Ability;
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
