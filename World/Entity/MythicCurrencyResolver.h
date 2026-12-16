#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class AActor;
class UMythicFactionDatabase;
class UWorld;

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
MYTHIC_API const AActor *ResolveActorForEntity(const UWorld *World, const FMythicEntityId &EntityId);

MYTHIC_API bool IsPursuing(const UWorld& World, const FMythicEntityId& Npc, const FMythicEntityId& Target);

/** Current allegiance by stable id, including NPCs without a visible body. */
MYTHIC_API FMythicFactionId ResolveNpcFaction(const UWorld &World, const FMythicEntityId &EntityId);

/** Derives a non-zero compact uint32 key from a typed FMythicEntityId for hashed relation/dossier/corpse fields. */
MYTHIC_API uint32 EntityKeyHash(const FMythicEntityId &EntityId);

/** Resolves Actor to its typed FMythicEntityId and returns its compact EntityKeyHash (0 when unidentifiable). */
MYTHIC_API uint32 ResolveEntityKeyHash(const AActor *Actor);

/** Resolves the single authoritative FMythicFactionId for Actor (unwraps controllers and checks Mass/Brain/NPC/Vendor/Settlement/Ownership). */
MYTHIC_API FMythicFactionId ResolveActorFaction(const AActor *Actor, const UMythicFactionDatabase *FactionDB = nullptr);

/** Resolves the faction GameplayTag for Actor, falling back to authored tags when FactionDB is absent. */
MYTHIC_API FGameplayTag ResolveActorFactionTag(const AActor *Actor, const UMythicFactionDatabase *FactionDB = nullptr);

/** Resolves the governing settlement or dominant territory faction at a world location. */
MYTHIC_API FMythicFactionId ResolveLocationFaction(const UWorld *World, const FVector &Location);
}
