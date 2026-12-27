#pragma once

#include "CoreMinimal.h"
#include "Stats/MythicStat.h"
#include "GAS/MythicEffectContext.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MassAbilityProfile.h"
#include "MythicAttributeProvenance.generated.h"

class UMythicEffect;

/** Where an attribute's base value comes from. */
UENUM(BlueprintType)
enum class EMythicAttributeBaseOrigin : uint8 {
    /** The base still equals the default in the stat definition. */
    SetDefault,

    /** The base is runtime state the game writes, such as a gauge, a buildup or progress. */
    State,

    /** The base differs from the default and nothing on record explains it. */
    Unexplained,

    /** The server holds the base with the character: a starting value, then rewards, then worn gear. */
    Character
};

/** One modifier of one active effect on one attribute. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAttributeTerm {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    EMassAbilityOperation Op = EMassAbilityOperation::AddBase;

    /** What the character's stat rule applies, stacks included. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Magnitude = 0.0f;

    /** One stack's magnitude, read from the active effect. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PerStackMagnitude = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    int32 StackCount = 0;

    /** False when an Override replaces it. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bCounts = false;

    /** The Override that sets the result. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bOverrideWinner = false;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    TObjectPtr<const UMythicEffect> Definition;

    /** Index into Definition->Modifiers, or INDEX_NONE when no active effect owns the modifier. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    int32 ModifierIndex = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Level = 0.0f;

    /** Seconds left, 0 once expired but not yet removed, or -1 for an infinite effect. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float TimeRemaining = -1.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicEffectContextHandle Context;
};

/** How one attribute reaches its live value: base, every active modifier, then the stat's limits. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAttributeBreakdown {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FMythicStat Attribute;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Base = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    EMythicAttributeBaseOrigin BaseOrigin = EMythicAttributeBaseOrigin::Unexplained;

    /** What the character began with. Read it when the base belongs to the character. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Start = 0.0f;

    /** Start with rewards added, before worn gear. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float BeforeGear = 0.0f;

    /** Base with every counting term applied, by the rule combat reads. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Evaluated = 0.0f;

    /** Evaluated inside the stat's limits. A client shows the number the server sent. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Stored = 0.0f;

    /** The limit that changed Evaluated, or None. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FName ClampReason;

    /** Derived stats, then held effects in the order they were applied. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    TArray<FMythicAttributeTerm> Terms;
};

UCLASS()
class MYTHIC_API UMythicAttributeReadLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /** Reads one attribute of an actor. False when the actor has no combat component or the stat has no definition. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Stats")
    static bool ReadAttribute(AActor *Actor, FMythicStat Attribute, FMythicAttributeBreakdown &OutBreakdown);
};
