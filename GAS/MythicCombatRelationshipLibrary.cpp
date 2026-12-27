#include "GAS/MythicCombatRelationshipLibrary.h"

#include "GAS/MythicCombatComponent.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "AI/Party/PartySubsystem.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "Abilities/GameplayAbility.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GameplayEffect.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntityView.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Relations/MythicRegard.h"

namespace {
// Only the number travels with a hit. The stack pointer never leaves this thread.
thread_local FMythicHarmScope *CurrentHarm = nullptr;
thread_local uint64 NextHarmSequence = 0;

/**
 * The PlayerState whose ability system an actor carries. APawn::UnPossessed clears the pawn's PlayerState (mounting
 * unpossesses the rider's character while it stays the ASC avatar), so this is the owner the instigator walk misses.
 */
const AMythicPlayerState *ResolveAbilitySystemOwnerState(const AActor *Actor) {
    const UMythicCombatComponent *ASC = UMythicCombatComponent::Find(Actor);
    return ASC ? Cast<AMythicPlayerState>(ASC->GetOwner()) : nullptr;
}

const AMythicPlayerState *ResolvePlayer(const AActor *Actor) {
    if (const auto *Player = Cast<AMythicPlayerState>(Actor)) {
        return Player;
    }
    APawn *Pawn = nullptr;
    AController *Controller = nullptr;
    APlayerState *PlayerState = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(const_cast<AActor *>(Actor), Pawn, Controller, PlayerState);
    const auto *Player = Cast<AMythicPlayerState>(PlayerState);
    return Player ? Player : ResolveAbilitySystemOwnerState(Actor);
}

const AMythicPlayerState *ResolvePlayerForEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return nullptr;
    }
    const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    return Players ? Players->GetPlayerStateForEntity(EntityId) : nullptr;
}

bool IsPracticeTarget(const UWorld &World, const FMythicEntityId &Npc) {
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    const auto *Record = Registry ? Registry->FindIdentityRecord(Npc) : nullptr;
    const auto *Job = Record ? Living->GetRoleCatalog().FindAssignment(Record->Origin.Assignment) : nullptr;
    return Job && Job->bPracticeTarget;
}

/** The player who answers for one side of a hit. A client knows the player but not their identity. */
struct FOwner {
    const AMythicPlayerState *Player = nullptr;
    FMythicEntityId Id;

    FOwner(const AActor *Actor, const AMythicPlayerState *InPlayer) : Player(InPlayer) {
        if (Player) Id = Player->GetPersistentEntityId();
        else if (Actor && Actor->GetWorld()) Id = MythicRegard::FindOwner(*Actor->GetWorld(), MythicCurrency::ResolveEntityId(Actor));
    }
    FOwner(const UWorld &World, const FMythicEntityId &Entity) : Id(MythicRegard::FindOwner(World, Entity)) {}

    bool IsSet() const { return Player || Id.IsValid(); }
    bool operator==(const FOwner &Other) const { return Player && Other.Player ? Player == Other.Player : Id == Other.Id; }
};

EMythicCombatRelation RelateOwners(const UWorld *World, const FOwner &Source, const FOwner &Target, bool bBothPlayerPawns) {
    const auto *Parties = World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr;
    return FMythicCombatRelationshipRules::RelationBetween(Source == Target, bBothPlayerPawns,
        Parties && Parties->AreTogether(Source.Id, Target.Id));
}

template <typename TargetOwner>
EMythicCombatRelation ResolveOwners(const AActor *Source, const AActor *Target,
                                    const AMythicPlayerState *SourcePlayer, TargetOwner &&GetTargetPlayer) {
    const FOwner Mine(Source, SourcePlayer);
    if (!Mine.IsSet()) return EMythicCombatRelation::NPC;
    const FOwner Theirs(Target, GetTargetPlayer());
    if (!Theirs.IsSet()) return EMythicCombatRelation::NPC;
    return RelateOwners(Source ? Source->GetWorld() : nullptr, Mine, Theirs,
        UMythicCombatRelationshipLibrary::IsPlayerPawn(Source) && UMythicCombatRelationshipLibrary::IsPlayerPawn(Target));
}

bool AllowsLiveHarm(const UWorld *World, EMythicCombatRelation Relation) {
    if (Relation == EMythicCombatRelation::Self || Relation == EMythicCombatRelation::NPC) {
        return true;
    }
    return FMythicCombatRelationshipRules::IsHarmAllowed(
        Relation,
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_FRIENDLYFIRE),
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}

bool AllowsLiveHarm(const AActor *Source, EMythicCombatRelation Relation) {
    return AllowsLiveHarm(Source ? Source->GetWorld() : nullptr, Relation);
}

bool SpillsOnto(const UWorld *World, EMythicCombatRelation Relation) {
    return Relation != EMythicCombatRelation::Self && Relation != EMythicCombatRelation::NPC && AllowsLiveHarm(World, Relation);
}
}

FMythicEntityId UMythicCombatRelationshipLibrary::ResolveEntityId(const AActor *Actor) {
    return MythicCurrency::ResolveEntityId(Actor);
}

bool UMythicCombatRelationshipLibrary::IsPlayerPawn(const AActor *Actor) {
    if (!Actor) {
        return false;
    }
    if (Actor->IsA<APlayerState>()) {
        return true;
    }
    const APawn *Pawn = Cast<APawn>(Actor);
    if (!Pawn || Pawn->IsA<AMythicRiddenPawn>()) {
        return false;
    }
    return Pawn->GetPlayerState() != nullptr || ResolveAbilitySystemOwnerState(Pawn) != nullptr;
}

bool UMythicCombatRelationshipLibrary::IsPlayerEntity(const UWorld *World, const FMythicEntityId &EntityId) {
    if (!World || !EntityId.IsValid()) {
        return false;
    }
    if (EntityId.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        return true;
    }
    const auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    return Players && Players->GetPlayerStateForEntity(EntityId) != nullptr;
}

EMythicCombatRelation UMythicCombatRelationshipLibrary::Resolve(const AActor *Source, const AActor *Target) {
    if (!Source || !Target) {
        return EMythicCombatRelation::NPC;
    }
    if (Source == Target) {
        return EMythicCombatRelation::Self;
    }
    return ResolveOwners(Source, Target, ResolvePlayer(Source), [Target] { return ResolvePlayer(Target); });
}

EMythicCombatRelation UMythicCombatRelationshipLibrary::Resolve(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                                const FMythicEntityId &TargetEntityId) {
    if (!World || !SourceEntityId.IsValid() || !TargetEntityId.IsValid()) {
        return EMythicCombatRelation::NPC;
    }
    if (SourceEntityId == TargetEntityId) {
        return EMythicCombatRelation::Self;
    }
    const FOwner Mine(*World, SourceEntityId);
    const FOwner Theirs(*World, TargetEntityId);
    if (!Mine.IsSet() || !Theirs.IsSet()) return EMythicCombatRelation::NPC;
    return RelateOwners(World, Mine, Theirs, IsPlayerEntity(World, SourceEntityId) && IsPlayerEntity(World, TargetEntityId));
}

bool UMythicCombatRelationshipLibrary::CanHarm(const AActor *Source, const AActor *Target) {
    return AllowsLiveHarm(Source, Resolve(Source, Target));
}

bool UMythicCombatRelationshipLibrary::CanHarm(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                               const FMythicEntityId &TargetEntityId) {
    return AllowsLiveHarm(World, Resolve(World, SourceEntityId, TargetEntityId));
}

FMythicHarmScope::FMythicHarmScope(const UObject &InAction, const AActor *Source)
    : Action(InAction), Attacker(Source), World(IsValid(Source) && Source->GetNetMode() != NM_Client ? Source->GetWorld() : nullptr),
      Companions(World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr),
      Sequence(++NextHarmSequence), Binding(CurrentHarm, this) {
    check(IsInGameThread());
}

FMythicHarmScope *FMythicHarmScope::Find(const UObject &Action) {
    for (auto *Scope = CurrentHarm; Scope; Scope = Scope->Binding.GetOriginalValue()) {
        if (&Scope->Action == &Action) return Scope;
    }
    return nullptr;
}

FMythicHarmScope *FMythicHarmScope::Pending(const UObject &Action) {
    auto *Scope = Find(Action);
    return Scope && !Scope->bApplying ? Scope : nullptr;
}

void FMythicHarmScope::Bind(const UObject &Action, const FGameplayEffectContextHandle &Handle) {
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle)) {
        const auto *Scope = Find(Action);
        Context->HarmSequence = Scope ? Scope->Sequence : 0;
    }
}

bool FMythicHarmScope::Admit(const UObject &Action, const AActor *Source, const AActor *Target) {
    auto *Scope = Find(Action);
    return Scope ? Scope->Check(Source, Target) : UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
}

bool FMythicHarmScope::Admit(const UObject &Action, const UWorld *World,
                             const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    auto *Scope = Find(Action);
    return Scope ? Scope->Check(World, SourceEntityId, TargetEntityId)
        : UMythicCombatRelationshipLibrary::CanHarm(World, SourceEntityId, TargetEntityId);
}

bool FMythicHarmScope::Allows(const FGameplayEffectSpec &Spec, const AActor *Source, const AActor *Target) {
    // A disconnected player cannot turn a PvP effect into world damage against health or a shield.
    if (!Source) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        if (Context && Context->StatusSource.GetDomain() == EMythicEntityDomain::PlayerCharacter
            && UMythicCombatRelationshipLibrary::IsPlayerPawn(Target)) return false;
        if (Context && Context->StatusSource.IsValid() && Target) {
            const auto TargetId = UMythicCombatRelationshipLibrary::ResolveEntityId(Target);
            if (TargetId.IsValid()) return Allows(Spec, Target->GetWorld(), Context->StatusSource, TargetId);
        }
    }
    if (!Spec.Def || Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant || Spec.GetPeriod() > 0.f) {
        return UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
    }
    return Allows(Spec.GetContext(), Source, Target);
}

bool FMythicHarmScope::Allows(const FGameplayEffectSpec &Spec, const UWorld *World,
                              const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    if (!SourceEntityId.IsValid()) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        if (Context && Context->StatusSource.GetDomain() == EMythicEntityDomain::PlayerCharacter
            && UMythicCombatRelationshipLibrary::IsPlayerEntity(World, TargetEntityId)) return false;
    }
    if (!Spec.Def || Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant || Spec.GetPeriod() > 0.f) {
        return UMythicCombatRelationshipLibrary::CanHarm(World, SourceEntityId, TargetEntityId);
    }
    return Allows(Spec.GetContext(), World, SourceEntityId, TargetEntityId);
}

FMythicHarmScope *FMythicHarmScope::Find(const FGameplayEffectContextHandle &Handle) {
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context || !Context->HarmSequence) return nullptr;
    for (auto *Scope = CurrentHarm; Scope; Scope = Scope->Binding.GetOriginalValue()) {
        if (Scope->Sequence == Context->HarmSequence) return Scope;
    }
    return nullptr;
}

bool FMythicHarmScope::Allows(const FGameplayEffectContextHandle &Handle, const AActor *Source, const AActor *Target) {
    auto *Scope = Find(Handle);
    return Scope ? Scope->Check(Source, Target) : UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
}

bool FMythicHarmScope::Allows(const FGameplayEffectContextHandle &Handle, const UWorld *World,
                              const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    auto *Scope = Find(Handle);
    return Scope ? Scope->Check(World, SourceEntityId, TargetEntityId)
        : UMythicCombatRelationshipLibrary::CanHarm(World, SourceEntityId, TargetEntityId);
}

MythicCombat::FHitRollKey FMythicHarmScope::ClaimHit(const FGameplayEffectContextHandle &Handle, AActor *Source, AActor *Target) {
    auto *Scope = Find(Handle);
    if (!Scope) {
        return MythicCombat::ReserveHit(Source, Target);
    }
    // A swing can list one actor twice. Only the first contact owns its reservation.
    MythicCombat::FHitRollKey Key;
    if (Target && Scope->PendingTarget == Target) {
        Scope->PendingTarget.Reset();
        Key = FMythicGameplayEffectContext::ExtractEffectContext(Handle)->SourceRolls;
    }
    if (!Key.IsValid()) {
        Key = MythicCombat::ReserveHit(Source, Target);
    }
    if (auto *Verdict = Scope->Verdicts.Find(Target)) {
        Verdict->LastHit = Key;
    }
    return Key;
}

MythicCombat::FHitRollKey FMythicHarmScope::StatusHit(const UObject &Action, AActor *Source, AActor *Target) {
    if (const auto *Scope = Find(Action)) {
        if (const auto *Verdict = Scope->Verdicts.Find(Target); Verdict && Verdict->LastHit.IsValid()) {
            return Verdict->LastHit;
        }
    }
    return MythicCombat::ReserveHit(Source, Target);
}

MythicCombat::FHitRollKey FMythicHarmScope::StatusHit(const FMythicEntityId &Target) const {
    const auto *Verdict = EntityVerdicts.Find(Target);
    return Verdict ? Verdict->LastHit : MythicCombat::FHitRollKey{};
}

bool FMythicHarmScope::FParticipant::Read(const AActor *Actor) {
    if (!IsValid(Actor) || !Actor->HasAuthority()) return false;
    if (!Actor->IsA<APawn>() || Actor->IsA<AMythicRiddenPawn>()) return false;
    Player = ResolvePlayer(Actor);
    if (Player) {
        Identity = Player->GetPersistentEntityId();
        bPlayerPawn = UMythicCombatRelationshipLibrary::IsPlayerPawn(Actor);
        return true;
    }
    Identity = MythicCurrency::ResolveEntityId(Actor);
    return Identity.IsValid();
}

bool FMythicHarmScope::FParticipant::Read(const UWorld *QueryWorld, const FMythicEntityId &InIdentity) {
    if (!QueryWorld || !InIdentity.IsValid()) {
        return false;
    }
    Player = ResolvePlayerForEntity(QueryWorld, InIdentity);
    if (Player) {
        Identity = Player->GetPersistentEntityId();
        const auto *Players = QueryWorld->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        bPlayerPawn = Players && Players->GetPawnForEntity(InIdentity) != nullptr;
        return true;
    }
    Identity = InIdentity;
    return true;
}

bool FMythicHarmScope::FParticipant::operator==(const FParticipant &Other) const {
    return Player == Other.Player && Identity == Other.Identity && bPlayerPawn == Other.bPlayerPawn;
}

void FMythicHarmScope::RefreshFor(const FParticipant &CurrentSource) {
    const uint64 CurrentBindings = Companions ? Companions->GetBindingRevision() : 0;
    if (!(CurrentSource == Instigator) || BindingRevision != CurrentBindings) {
        Instigator = CurrentSource;
        BindingRevision = CurrentBindings;
        Verdicts.Reset();
        EntityVerdicts.Reset();
        PendingTarget.Reset();
    }
}

bool FMythicHarmScope::Check(const AActor *Source, const AActor *Target) {
    // A pre-hit ability can change either participant or their allegiance.
    FParticipant CurrentSource, CurrentTarget;
    if (!World || !CurrentSource.Read(Attacker) || !CurrentTarget.Read(Target)
        || (Source != Attacker && (!CurrentSource.bPlayerPawn || Source != CurrentSource.Player))
        || Attacker == Target || Attacker->GetWorld() != World || Target->GetWorld() != World) {
        return UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
    }
    RefreshFor(CurrentSource);
    if (const auto *Existing = Verdicts.Find(Target); Existing && Existing->Target == CurrentTarget) {
#if WITH_DEV_AUTOMATION_TESTS
        ++ReuseCount;
#endif
        return AllowsLiveHarm(Source, Existing->Relation);
    }
    const auto Relation = ResolveOwners(Attacker, Target, Instigator.Player, [&] { return CurrentTarget.Player; });
    if (PendingTarget == Target) {
        PendingTarget.Reset();
    }
    Verdicts.Add(Target, FVerdict{CurrentTarget, Relation, {}});
#if WITH_DEV_AUTOMATION_TESTS
    ++ResolutionCount;
#endif
    return AllowsLiveHarm(Source, Relation);
}

bool FMythicHarmScope::Check(const UWorld *QueryWorld, const FMythicEntityId &SourceEntityId, const FMythicEntityId &TargetEntityId) {
    FParticipant CurrentSource, CurrentTarget;
    const FMythicEntityId AttackerId = MythicCurrency::ResolveEntityId(Attacker);
    if (!World || !QueryWorld || QueryWorld != World || !CurrentSource.Read(World, AttackerId) || !CurrentTarget.Read(World, TargetEntityId)
        || (SourceEntityId.IsValid() && SourceEntityId != AttackerId && SourceEntityId != CurrentSource.Identity)
        || AttackerId == TargetEntityId) {
        return UMythicCombatRelationshipLibrary::CanHarm(QueryWorld, SourceEntityId, TargetEntityId);
    }
    RefreshFor(CurrentSource);
    if (const auto *Existing = EntityVerdicts.Find(TargetEntityId); Existing && Existing->Target == CurrentTarget) {
#if WITH_DEV_AUTOMATION_TESTS
        ++ReuseCount;
#endif
        return AllowsLiveHarm(World, Existing->Relation);
    }
    const auto Relation = UMythicCombatRelationshipLibrary::Resolve(World, CurrentSource.Identity, CurrentTarget.Identity);
    EntityVerdicts.Add(TargetEntityId, FVerdict{CurrentTarget, Relation, {}});
#if WITH_DEV_AUTOMATION_TESTS
    ++ResolutionCount;
#endif
    return AllowsLiveHarm(World, Relation);
}

bool UMythicCombatRelationshipLibrary::IsHostileTarget(const AActor *Source, const AActor *Target) {
    const EMythicCombatRelation Relation = Resolve(Source, Target);
    if (Relation != EMythicCombatRelation::OtherPlayer) {
        return false;
    }
    const UWorld *World = Source ? Source->GetWorld() : nullptr;
    return FMythicCombatRelationshipRules::IsTargetHostile(
        Relation, AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}

bool UMythicCombatRelationshipLibrary::IsHostileTarget(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                       const FMythicEntityId &TargetEntityId) {
    const EMythicCombatRelation Relation = Resolve(World, SourceEntityId, TargetEntityId);
    if (Relation != EMythicCombatRelation::OtherPlayer) {
        return false;
    }
    return FMythicCombatRelationshipRules::IsTargetHostile(
        Relation, AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}

bool UMythicCombatRelationshipLibrary::IsAbilityPartyMember(const AActor *Source, const AActor *Target) {
    if (Source == Target) {
        return true;
    }
    const auto FindPlayer = [](const AActor *Actor) -> const AMythicPlayerState * {
        if (const auto *Player = Cast<AMythicPlayerState>(Actor)) {
            return Player;
        }
        const APawn *Pawn = Cast<APawn>(Actor);
        return Pawn ? Pawn->GetPlayerState<AMythicPlayerState>() : nullptr;
    };
    const auto *Owner = FindPlayer(Source);
    const auto *World = Source ? Source->GetWorld() : nullptr;
    const auto *Parties = Owner && World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr;
    const auto *Other = FindPlayer(Target);
    return Parties && Parties->AreTogether(Owner->GetPersistentEntityId(),
        Other ? Other->GetPersistentEntityId() : MythicCurrency::ResolveEntityId(Target));
}

bool UMythicCombatRelationshipLibrary::IsAbilityPartyMember(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                            const FMythicEntityId &TargetEntityId) {
    if (!World || !SourceEntityId.IsValid() || !TargetEntityId.IsValid()) {
        return false;
    }
    if (SourceEntityId == TargetEntityId) {
        return true;
    }
    const auto *Parties = IsPlayerEntity(World, SourceEntityId) ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr;
    return Parties && Parties->AreTogether(SourceEntityId, TargetEntityId);
}

bool UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(const AActor *Source, const AActor *Target) {
    const auto *World = Source && Target && Source != Target ? Source->GetWorld() : nullptr;
    if (!World) return false;
    const auto *Player = ResolvePlayer(Source);
    const auto *Other = Player ? ResolvePlayer(Target) : nullptr;
    // Between players only the session rules count, and a client can answer that without knowing who they are.
    if (Other) return Player != Other && !IsAbilityPartyMember(Source, Target) && IsHostileTarget(Source, Target);
    return IsHostileForAbilityEffects(World, ResolveEntityId(Source), ResolveEntityId(Target));
}

bool UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                                  const FMythicEntityId &TargetEntityId) {
    return World && MythicRegard::Between(*World, SourceEntityId, TargetEntityId).Stance == EMythicStance::Hostile;
}

bool UMythicCombatRelationshipLibrary::AreaReaches(const AActor *Source, const AActor *Target) {
    return IsHostileForAbilityEffects(Source, Target)
        || (Source && Target && SpillsOnto(Source->GetWorld(), Resolve(Source, Target)));
}

bool UMythicCombatRelationshipLibrary::AreaReaches(const UWorld *World, const FMythicEntityId &SourceEntityId,
                                                   const FMythicEntityId &TargetEntityId) {
    return IsHostileForAbilityEffects(World, SourceEntityId, TargetEntityId)
        || SpillsOnto(World, Resolve(World, SourceEntityId, TargetEntityId))
        || (World && IsPracticeTarget(*World, TargetEntityId));
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Source) {
    Hits.RemoveAll([Source](const FHitResult &Hit) { return !CanHarm(Source, Hit.GetActor()); });
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<AActor *> &Targets, const AActor *Source) {
    Targets.RemoveAll([Source](const AActor *Target) { return !CanHarm(Source, Target); });
}
