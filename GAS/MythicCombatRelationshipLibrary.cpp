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
#include "GAS/MythicGameplayEffectContext.h"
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
}

FString UMythicCombatRelationshipLibrary::ResolveOwnerKey(const AActor *Actor) {
    if (!Actor) {
        return FString();
    }
    if (const AMythicPlayerState *PS = Cast<AMythicPlayerState>(Actor)) {
        return PS->GetCanonicalPlayerKey();
    }

    APawn *Pawn = nullptr;
    AController *Controller = nullptr;
    APlayerState *PlayerState = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(const_cast<AActor *>(Actor), Pawn, Controller, PlayerState);
    if (const AMythicPlayerState *PS = Cast<AMythicPlayerState>(PlayerState)) {
        return PS->GetCanonicalPlayerKey();
    }
    if (const AMythicPlayerState *PS = ResolveAbilitySystemOwnerState(Actor)) {
        return PS->GetCanonicalPlayerKey();
    }

    if (const AMythicMount *Mount = Cast<AMythicMount>(Actor)) {
        return Mount->OwnerPlayerKey;
    }

    if (Cast<AMythicNPCCharacter>(Actor)) {
        const UWorld *World = Actor->GetWorld();
        const UMythicPartySubsystem *Parties = World ? World->GetSubsystem<UMythicPartySubsystem>() : nullptr;
        FString LeaderKey;
        if (Parties && Parties->TryResolveLeaderKey(Actor, LeaderKey)) {
            return LeaderKey;
        }
    }
    return FString();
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
    const FString SourceKey = ResolveOwnerKey(Source);
    if (SourceKey.IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }
    const FString TargetKey = ResolveOwnerKey(Target);
    if (TargetKey.IsEmpty()) {
        return EMythicCombatRelation::NPC;
    }

    bool bSameParty = false;
    if (SourceKey != TargetKey) {
        const UWorld *World = Source->GetWorld();
        const UMythicHarvestClaimMembershipSubsystem *Membership =
            World ? World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>() : nullptr;
        FGuid SourceParty, TargetParty;
        bSameParty = Membership && Membership->TryResolveParty(SourceKey, SourceParty)
            && Membership->TryResolveParty(TargetKey, TargetParty) && SourceParty == TargetParty;
    }
    return FMythicCombatRelationshipRules::RelationFromKeys(false, SourceKey, TargetKey, IsPlayerPawn(Source),
                                                            IsPlayerPawn(Target), bSameParty);
}

bool UMythicCombatRelationshipLibrary::CanHarm(const AActor *Source, const AActor *Target) {
    const EMythicCombatRelation Relation = Resolve(Source, Target);
    if (Relation == EMythicCombatRelation::Self || Relation == EMythicCombatRelation::NPC) {
        return true;
    }
    const UWorld *World = Source ? Source->GetWorld() : nullptr;
    return FMythicCombatRelationshipRules::IsHarmAllowed(
        Relation,
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_FRIENDLYFIRE),
        AMythicGameState::ResolveSessionRuleBool(World, SESSION_RULE_PVP));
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
    if (const AMythicPlayerState *Other = FindPlayer(Target)) {
        const auto *Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
        FGuid SourceParty, TargetParty;
        return Membership && Membership->TryResolveParty(Owner->GetCanonicalPlayerKey(), SourceParty)
            && Membership->TryResolveParty(Other->GetCanonicalPlayerKey(), TargetParty) && SourceParty == TargetParty;
    }
    if (const auto *Parties = World->GetSubsystem<UMythicPartySubsystem>()) {
        TArray<FMythicPartyMember> Members;
        Parties->GetPartyMembers(Owner->GetCanonicalPlayerKey(), Members);
        return Members.ContainsByPredicate([Target](const auto &Member) { return Member.NPCActor.Get() == Target; });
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
