#include "GAS/MythicCombatRelationshipLibrary.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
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

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Source) {
    Hits.RemoveAll([Source](const FHitResult &Hit) { return !CanHarm(Source, Hit.GetActor()); });
}

void UMythicCombatRelationshipLibrary::RemoveRefusedTargets(TArray<AActor *> &Targets, const AActor *Source) {
    Targets.RemoveAll([Source](const AActor *Target) { return !CanHarm(Source, Target); });
}
