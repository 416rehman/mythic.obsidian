#include "GAS/MythicCombatRelationshipLibrary.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "AIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/Party/PartySubsystem.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GameplayEffect.h"
#include "GAS/Mounts/MythicMount.h"
#include "Player/MythicPlayerState.h"
#include "World/Harvesting/MythicHarvestClaimMembershipSubsystem.h"

namespace {
/**
 * The PlayerState whose ability system an actor carries. APawn::UnPossessed clears the pawn's PlayerState (mounting
 * unpossesses the rider's character while it stays the ASC avatar), so this is the owner the instigator walk misses.
 */
const AMythicPlayerState *ResolveAbilitySystemOwnerState(const AActor *Actor) {
    const UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor);
    return ASC ? Cast<AMythicPlayerState>(ASC->GetOwnerActor()) : nullptr;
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

const FString *BorrowOwnerKey(const AActor *Actor, const AMythicPlayerState *Player, FString &Session) {
    if (Player) {
        const auto &Id = Player->GetPersistentCharacterId();
        if (!Id.IsEmpty()) {
            return &Id;
        }
        Session = Player->GetCanonicalPlayerKey();
        return &Session;
    }
    if (const auto *Mount = Cast<AMythicMount>(Actor)) {
        return &Mount->OwnerPlayerKey;
    }
    if (const auto *NPC = Cast<AMythicNPCCharacter>(Actor)) {
        const auto *World = NPC->GetWorld();
        const auto *Parties = World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr;
        return Parties ? Parties->FindLeaderKey(NPC) : nullptr;
    }
    return nullptr;
}

template <typename TargetOwner>
EMythicCombatRelation ResolveOwners(const AActor *Source, const AActor *Target,
                                    const AMythicPlayerState *SourcePlayer, TargetOwner &&GetTargetPlayer) {
    FString SourceSession, TargetSession;
    const auto *SourceKey = BorrowOwnerKey(Source, SourcePlayer, SourceSession);
    if (!SourceKey || SourceKey->IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }
    const auto *TargetKey = BorrowOwnerKey(Target, GetTargetPlayer(), TargetSession);
    if (!TargetKey || TargetKey->IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }
    bool bSameParty = false;
    if (*SourceKey != *TargetKey) {
        const auto *World = Source->GetWorld();
        const auto *Membership = World ? World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>() : nullptr;
        FGuid SourceParty, TargetParty;
        bSameParty = Membership && Membership->TryResolveParty(*SourceKey, SourceParty)
            && Membership->TryResolveParty(*TargetKey, TargetParty) && SourceParty == TargetParty;
    }
    return FMythicCombatRelationshipRules::RelationFromKeys(false, *SourceKey, *TargetKey,
        UMythicCombatRelationshipLibrary::IsPlayerPawn(Source), UMythicCombatRelationshipLibrary::IsPlayerPawn(Target), bSameParty);
}

bool AllowsLiveHarm(const AActor *Source, EMythicCombatRelation Relation) {
    if (Relation == EMythicCombatRelation::Self || Relation == EMythicCombatRelation::NPC) {
        return true;
    }
    const UWorld *World = Source->GetWorld();
    return FMythicCombatRelationshipRules::IsHarmAllowed(
        Relation,
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_FRIENDLYFIRE),
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
}
}

FString UMythicCombatRelationshipLibrary::ResolveOwnerKey(const AActor *Actor) {
    FString Session;
    const FString *Key = Actor ? BorrowOwnerKey(Actor, ResolvePlayer(Actor), Session) : nullptr;
    return Key ? *Key : FString();
}

bool UMythicCombatRelationshipLibrary::IsPlayerPawn(const AActor *Actor) {
    if (!Actor) {
        return false;
    }
    if (Actor->IsA<APlayerState>()) {
        return true;
    }
    const APawn *Pawn = Cast<APawn>(Actor);
    if (!Pawn || Pawn->IsA<AMythicMount>()) {
        return false;
    }
    return Pawn->GetPlayerState() != nullptr || ResolveAbilitySystemOwnerState(Pawn) != nullptr;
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

bool UMythicCombatRelationshipLibrary::CanHarm(const AActor *Source, const AActor *Target) {
    return AllowsLiveHarm(Source, Resolve(Source, Target));
}

FMythicHarmScope::FMythicHarmScope(const UMythicGameplayAbility &Ability, const AActor *Source)
    : Attacker(Source), World(IsValid(Source) && Source->GetNetMode() != NM_Client ? Source->GetWorld() : nullptr),
      Roster(World ? World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>() : nullptr),
      Companions(World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr),
      Sequence(++Ability.HarmSequence), Binding(Ability.ActiveHarmScope, this) {
    check(IsInGameThread());
}

FMythicHarmScope *FMythicHarmScope::Find(const UMythicGameplayAbility &Ability) {
    return Ability.ActiveHarmScope;
}

void FMythicHarmScope::Bind(const UMythicGameplayAbility &Ability, const FGameplayEffectContextHandle &Handle) {
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle)) {
        const auto *Scope = Find(Ability);
        Context->HarmSequence = Scope && Handle.GetAbilityInstance_NotReplicated() == &Ability ? Scope->Sequence : 0;
    }
}

bool FMythicHarmScope::Admit(const UMythicGameplayAbility &Ability, const AActor *Source, const AActor *Target) {
    auto *Scope = Find(Ability);
    return Scope ? Scope->Check(Source, Target) : UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
}

bool FMythicHarmScope::Allows(const FGameplayEffectSpec &Spec, const AActor *Source, const AActor *Target) {
    // A disconnected player cannot turn a PvP effect into world damage against health or a shield.
    if (!Source) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
        if (Context && Context->StatusSource.GetDomain() == EMythicEntityDomain::PlayerCharacter
            && UMythicCombatRelationshipLibrary::IsPlayerPawn(Target)) return false;
    }
    if (!Spec.Def || Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant || Spec.GetPeriod() > 0.f) {
        return UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
    }
    return Allows(Spec.GetContext(), Source, Target);
}

FMythicHarmScope *FMythicHarmScope::Find(const FGameplayEffectContextHandle &Handle) {
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (Context && Context->HarmSequence) {
        const auto *Ability = Cast<UMythicGameplayAbility>(Handle.GetAbilityInstance_NotReplicated());
        auto *Scope = Ability ? Find(*Ability) : nullptr;
        if (Scope && Scope->Sequence == Context->HarmSequence) {
            return Scope;
        }
    }
    return nullptr;
}

bool FMythicHarmScope::Allows(const FGameplayEffectContextHandle &Handle, const AActor *Source, const AActor *Target) {
    auto *Scope = Find(Handle);
    return Scope ? Scope->Check(Source, Target) : UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
}

MythicCombat::FHitRollKey FMythicHarmScope::ClaimHit(const FGameplayEffectContextHandle &Handle, AActor *Source, AActor *Target) {
    auto *Scope = Find(Handle);
    if (!Scope) {
        return MythicCombat::ReserveHit(Source, Target);
    }
    // GAS expands actor arrays inside one target-data entry. Only the first occurrence owns the swing's reservation.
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

MythicCombat::FHitRollKey FMythicHarmScope::StatusHit(const UMythicGameplayAbility &Ability, AActor *Source, AActor *Target) {
    if (const auto *Scope = Find(Ability)) {
        if (const auto *Verdict = Scope->Verdicts.Find(Target); Verdict && Verdict->LastHit.IsValid()) {
            return Verdict->LastHit;
        }
    }
    return MythicCombat::ReserveHit(Source, Target);
}

bool FMythicHarmScope::FParticipant::Read(const AActor *Actor) {
    if (!IsValid(Actor) || !Actor->HasAuthority() || !Actor->IsA<APawn>() || Actor->IsA<AMythicMount>()) {
        return false;
    }
    Player = ResolvePlayer(Actor);
    if (Player) {
        Identity = Player->GetPersistentEntityId();
        KeyRevision = Player->GetCharacterKeyRevision();
        SessionId = Player->GetPlayerId();
        bPlayerPawn = UMythicCombatRelationshipLibrary::IsPlayerPawn(Actor);
        return true;
    }
    if (const auto *NPC = Cast<AMythicNPCCharacter>(Actor)) {
        Identity = NPC->GetNPCDataRef().EntityId;
        return Identity.IsValid();
    }
    return false;
}

bool FMythicHarmScope::FParticipant::operator==(const FParticipant &Other) const {
    return Player == Other.Player && Identity == Other.Identity && KeyRevision == Other.KeyRevision
        && SessionId == Other.SessionId && bPlayerPawn == Other.bPlayerPawn;
}

bool FMythicHarmScope::Check(const AActor *Source, const AActor *Target) {
    // Pre-hit abilities can change possession, party or the person represented by a pooled body.
    FParticipant CurrentSource, CurrentTarget;
    if (!World || !CurrentSource.Read(Attacker) || !CurrentTarget.Read(Target)
        || (Source != Attacker && (!CurrentSource.bPlayerPawn || Source != CurrentSource.Player))
        || Attacker == Target || Attacker->GetWorld() != World || Target->GetWorld() != World) {
        return UMythicCombatRelationshipLibrary::CanHarm(Source, Target);
    }
    const uint64 CurrentRoster = Roster ? Roster->GetLatestRosterRevision() : 0;
    const uint64 CurrentBindings = Companions ? Companions->GetBindingRevision() : 0;
    if (!(CurrentSource == Instigator) || RosterRevision != CurrentRoster || BindingRevision != CurrentBindings) {
        Instigator = CurrentSource;
        RosterRevision = CurrentRoster;
        BindingRevision = CurrentBindings;
        Verdicts.Reset();
        PendingTarget.Reset();
    }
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

bool UMythicCombatRelationshipLibrary::IsHostileTarget(const AActor *Source, const AActor *Target) {
    const EMythicCombatRelation Relation = Resolve(Source, Target);
    if (Relation != EMythicCombatRelation::OtherPlayer) {
        return false;
    }
    const UWorld *World = Source ? Source->GetWorld() : nullptr;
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
    const AMythicPlayerState *Owner = FindPlayer(Source);
    const UWorld *World = Source ? Source->GetWorld() : nullptr;
    if (!Owner || !World) {
        return false;
    }
    FString SourceSession;
    const FString &Key = *BorrowOwnerKey(Source, Owner, SourceSession);
    if (const AMythicPlayerState *Other = FindPlayer(Target)) {
        const auto *Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
        FGuid SourceParty, TargetParty;
        FString TargetSession;
        return Membership && Membership->TryResolveParty(Key, SourceParty)
            && Membership->TryResolveParty(*BorrowOwnerKey(Target, Other, TargetSession), TargetParty) && SourceParty == TargetParty;
    }
    if (const auto *Parties = World->GetSubsystem<UMythicPartySubsystem>()) {
        const auto *Leader = Parties->FindLeaderKey(Cast<AMythicNPCCharacter>(Target));
        return Leader && *Leader == Key;
    }
    return false;
}

bool UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(const AActor *Source, const AActor *Target) {
    if (!Source || !Target || IsAbilityPartyMember(Source, Target)) {
        return false;
    }
    const EMythicCombatRelation Relation = Resolve(Source, Target);
    if (Relation != EMythicCombatRelation::NPC) {
        return FMythicCombatRelationshipRules::IsTargetHostile(Relation,
            AMythicGameState::ResolveSessionRuleBool(Source->GetWorld(), SESSION_RULE_PVP));
    }
    const auto *TargetPawn = Cast<APawn>(Target);
    if (const auto *AI = TargetPawn ? Cast<AAIController>(TargetPawn->GetController()) : nullptr) {
        return AI->GetTeamAttitudeTowards(*Source) == ETeamAttitude::Hostile;
    }
    const auto *SourcePawn = Cast<APawn>(Source);
    const auto *AI = SourcePawn ? Cast<AAIController>(SourcePawn->GetController()) : nullptr;
    return AI && AI->GetTeamAttitudeTowards(*Target) == ETeamAttitude::Hostile;
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Source) {
    Hits.RemoveAll([Source](const FHitResult &Hit) { return !CanHarm(Source, Hit.GetActor()); });
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<AActor *> &Targets, const AActor *Source) {
    Targets.RemoveAll([Source](const AActor *Target) { return !CanHarm(Source, Target); });
}
