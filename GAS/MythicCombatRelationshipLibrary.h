#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GAS/MythicCombatRelationship.h"
#include "MythicCombatRelationshipLibrary.generated.h"

class AActor;
struct FHitResult;

/** The one door every damage, status and targeting path asks before touching another player's side. */
UCLASS()
class MYTHIC_API UMythicCombatRelationshipLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /**
     * Canonical key of the player behind an actor: a PlayerState, a possessed pawn or controller, a ridden or
     * summoned mount, or a companion through its party leader. Empty when nobody owns it.
     */
    static FString ResolveOwnerKey(const AActor *Actor);

    /**
     * True for a PlayerState, a pawn a player stands in, or a pawn whose ability system a PlayerState owns; a mount is
     * never a player pawn.
     */
    static bool IsPlayerPawn(const AActor *Actor);

    static EMythicCombatRelation Resolve(const AActor *Source, const AActor *Target);

    /** Whether Source may hurt Target under the live FriendlyFire and PvP rules. Self and unowned pairs always may. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Relationship")
    static bool CanHarm(const AActor *Source, const AActor *Target);

    /** Whether Target is an enemy of Source under the live PvP rule; allies and unowned actors never are. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat|Relationship")
    static bool IsHostileTarget(const AActor *Source, const AActor *Target);

    /** True for Source itself, or when Source is a player and Target is in its party: a player or a companion NPC. */
    static bool IsAbilityPartyMember(const AActor *Source, const AActor *Target);

    /** IsHostileTarget, except a party member never counts and a pair with an unowned side asks the AI team attitude. */
    static bool IsHostileForAbilityEffects(const AActor *Source, const AActor *Target);

    /** Drops the targets Source may not harm, so targeting never names what application would refuse. */
    static void RemoveRefusedTargets(TArray<FHitResult> &Hits, const AActor *Source);
    static void RemoveRefusedTargets(TArray<AActor *> &Targets, const AActor *Source);
};
