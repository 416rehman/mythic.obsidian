#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class AActor;
class UMythicFactionDatabase;
class UWorld;
struct FMassEntityView;

/**
 * Single authoritative resolver for actor entity identity and actor/location faction.
 *
 * All systems route identity hash derivation, NPC acquaintance/dossier keys, death identity, and faction lookups
 * through these helpers so FName hashes and per-caller faction answers cannot diverge.
 */
namespace MythicCurrency {
/** Resolves an actor's typed FMythicEntityId; never hashes actor FNames or path names. */
MYTHIC_API FMythicEntityId ResolveEntityId(const AActor *Actor);

/** The active body, if any. NPCs retain their identity between bodies. */
MYTHIC_API AActor *ResolveActorForEntity(const UWorld *World, const FMythicEntityId &EntityId);

/** Returns the current Mass row only while its identity matches. Use it before the next composition change. */
MYTHIC_API FMassEntityView ResolveNpc(const UWorld& World, const FMythicEntityId& Id);

/** Current allegiance by stable id, including NPCs without a visible body. */
MYTHIC_API FMythicFactionId ResolveNpcFaction(const UWorld &World, const FMythicEntityId &EntityId);

/** The kind of a live NPC or a player, such as a wolf or a human. Empty for anything else. */
MYTHIC_API FGameplayTag ResolveKind(const UWorld &World, const FMythicEntityId &EntityId);

/** Derives a non-zero compact uint32 key from a typed FMythicEntityId for hashed relation/dossier/corpse fields. */
MYTHIC_API uint32 EntityKeyHash(const FMythicEntityId &EntityId);

/** Resolves Actor to its typed FMythicEntityId and returns its compact EntityKeyHash (0 when unidentifiable). */
MYTHIC_API uint32 ResolveEntityKeyHash(const AActor *Actor);

/** Faction for a player, NPC, settlement or owned object. */
MYTHIC_API FMythicFactionId ResolveActorFaction(const AActor *Actor, const UMythicFactionDatabase *FactionDB = nullptr);

/** Resolves the faction GameplayTag for Actor, falling back to authored tags when FactionDB is absent. */
MYTHIC_API FGameplayTag ResolveActorFactionTag(const AActor *Actor, const UMythicFactionDatabase *FactionDB = nullptr);

/** Resolves the governing settlement or dominant territory faction at a world location. */
MYTHIC_API FMythicFactionId ResolveLocationFaction(const UWorld *World, const FVector &Location);
}
