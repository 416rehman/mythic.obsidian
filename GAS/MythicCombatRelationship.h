#pragma once

#include "CoreMinimal.h"
#include "MythicCombatRelationship.generated.h"

UENUM(BlueprintType)
enum class EMythicCombatRelation : uint8 {
    Self,
    SameParty,
    OwnedCompanion,
    OtherPlayer,
    NPC
};

/**
 * Who a hit is between, and what the two session rules say about it. Friendly fire is spill: harm may reach an
 * ally, but an ally is never a hostile target. PvP is enmity: another player is both harmable and targetable.
 */
struct MYTHIC_API FMythicCombatRelationshipRules {
    /**
     * For two sides that a player answers for. One owner is Self only between two player pawns: a companion or an unridden
     * mount hitting its own leader is spill, gated like the reverse direction.
     */
    static EMythicCombatRelation RelationBetween(bool bSameOwner, bool bBothPlayerPawns, bool bSameParty) {
        if (bSameOwner) {
            return bBothPlayerPawns ? EMythicCombatRelation::Self : EMythicCombatRelation::OwnedCompanion;
        }
        return bSameParty ? EMythicCombatRelation::SameParty : EMythicCombatRelation::OtherPlayer;
    }

    static bool IsHarmAllowed(EMythicCombatRelation Relation, bool bFriendlyFire, bool bPvP) {
        switch (Relation) {
            case EMythicCombatRelation::Self:
            case EMythicCombatRelation::NPC:
                return true;
            case EMythicCombatRelation::SameParty:
            case EMythicCombatRelation::OwnedCompanion:
                return bFriendlyFire;
            case EMythicCombatRelation::OtherPlayer:
                return bPvP;
        }
        return false;
    }

    /** NPC answers false here on purpose: AI attitude decides hostility for anything nobody owns. */
    static bool IsTargetHostile(EMythicCombatRelation Relation, bool bPvP) {
        return Relation == EMythicCombatRelation::OtherPlayer && bPvP;
    }
};
