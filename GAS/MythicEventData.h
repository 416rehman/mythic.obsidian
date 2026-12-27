#pragma once

#include "GAS/MythicEffectContext.h"
#include "MythicEventData.generated.h"

/** What happened to a character: who did it, how much, and everything the hit or effect behind it carries. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEventData {
    GENERATED_BODY()

    /** What happened. The event component sets it to the tag the event was sent under. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    FGameplayTag EventTag;

    /** Who caused it: a player state, a pawn, or the game state for the world itself. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    TObjectPtr<const AActor> Instigator = nullptr;

    /** The other side of the event, such as the character that was hit. It can be gone when an NPC left the world. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    TObjectPtr<const AActor> Target = nullptr;

    /** The asset or item the event is about, such as the item that was bought. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    TObjectPtr<const UObject> OptionalObject = nullptr;

    /** The hit or effect behind the event. Empty when there was none. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    FMythicEffectContextHandle ContextHandle;

    /** The states and action tags the instigator had when it happened. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    FGameplayTagContainer InstigatorTags;

    /** The states the target had when it happened. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    FGameplayTagContainer TargetTags;

    /** How much, in the event's own units: damage, healing, coins, experience or a count. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Event")
    float EventMagnitude = 0.f;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FMythicEventHeard, const FMythicEventData *);
