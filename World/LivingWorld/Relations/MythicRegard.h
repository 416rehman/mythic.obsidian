#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"

/** Why somebody thinks well or badly of somebody else. */
enum class EMythicRegardReason : uint8 {
    Self,
    /** They travel together, or one of them leads or keeps the other. */
    Party,
    /** Players who may attack each other. */
    Rival,
    /** They fight each other, or one still remembers a wound from the other. */
    Fight,
    /** One is on a hunt, and its kind preys on the other. */
    Hunt,
    /** How their factions get along. */
    Faction,
    /** What one has earned with the faction of the other. */
    Standing,
    /** What they went through together. */
    Memory,
    /** A tie such as family. */
    Bond,
    /** The law of their faction is after them. */
    Wanted
};

struct FMythicRegardReason {
    EMythicRegardReason Why;
    float Weight;
};

struct MYTHIC_API FMythicOpinion {
    EMythicStance Stance = EMythicStance::Neutral;
    /** From -1 for an enemy to 1 for a friend. */
    float Score = 0.f;
    TArray<FMythicRegardReason, TInlineAllocator<4>> Reasons;

    /** The stance and every reason behind it on one line, for a debugging view. */
    FString Describe() const;
};

/** The one answer to what two people make of each other. Combat, prompts, talk and trade all ask here, and nothing is stored. */
namespace MythicRegard {
/**
 * What Observer thinks of Other. A game cannot know the feelings of a player, so between a player and an NPC the view of the
 * NPC counts for both.
 */
MYTHIC_API FMythicOpinion Between(const UWorld& World, const FMythicEntityId& Observer, const FMythicEntityId& Other);

/** The same for what Observer keeps to themself. Somebody who serves another side in secret judges as one of that side. */
MYTHIC_API FMythicOpinion InTruth(const UWorld& World, const FMythicEntityId& Observer, const FMythicEntityId& Other);

/** The side that somebody really serves, whatever they pretend. */
MYTHIC_API FMythicFactionId FindAllegiance(const UWorld& World, const FMythicEntityId& Id);

/** The player who answers for somebody: themself, the leader of a companion, or the keeper of a tamed NPC. Invalid for anybody else. */
MYTHIC_API FMythicEntityId FindOwner(const UWorld& World, const FMythicEntityId& Id);

/** What a player and an NPC went through together, from -1 to 1. */
MYTHIC_API float FindMemory(const UWorld& World, const FMythicEntityId& Npc, const FMythicEntityId& Player);

/**
 * What a personal feeling counts for when somebody decides whom to fight. An officer leaves a grudge to the law, unless the other
 * is an open enemy of their side. BySide is what their faction makes of the other, from -1 to 1.
 */
inline float Feeling(float Value, float BySide, bool bOfficer) {
    return bOfficer && BySide > -1.f ? FMath::Max(0.f, Value) : Value;
}
}
