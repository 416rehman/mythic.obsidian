#pragma once

#include "CoreMinimal.h"
#include "ActiveGameplayEffectHandle.h"
#include "AttributeSet.h"
#include "GameplayEffectTypes.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MythicAttributeProvenance.generated.h"

class UGameplayEffect;
struct FActiveGameplayEffect;

/** Where an attribute's base value comes from. */
UENUM(BlueprintType)
enum class EMythicAttributeBaseOrigin : uint8 {
    /** The base still equals the attribute set's authored default. */
    SetDefault,

    /** The base is runtime state the game writes, such as a gauge, a buildup or progress. */
    State,

    /** The base differs from the set default and nothing on record explains it. */
    Unexplained,

    /** The server holds the base with the character: a starting value, then rewards, then worn gear. */
    Character
};

/** One modifier of one active effect on one attribute. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAttributeTerm {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    TEnumAsByte<EGameplayModOp::Type> Op = EGameplayModOp::AddBase;

    /** Channels evaluate in ascending order; each takes the previous channel's result as its base. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    uint8 Channel = 0;

    /** What the character's stat rule applies, stacks included. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Magnitude = 0.0f;

    /** One stack's magnitude, read from the active effect. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float PerStackMagnitude = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    int32 StackCount = 0;

    /** False when the effect is inhibited, the modifier's tag requirements fail, or an Override wins its channel. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bCounts = false;

    /** The modifier's tag requirements pass. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bQualified = false;

    /** Applied by local prediction and not yet confirmed by the server. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bPredicted = false;

    /** The effect is active but switched off by its ongoing tag requirements. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bInhibited = false;

    /** The Override that sets its channel's result. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    bool bOverrideWinner = false;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FActiveGameplayEffectHandle Handle;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    TObjectPtr<const UGameplayEffect> Definition;

    /** Index into Definition->Modifiers, or INDEX_NONE when no active effect owns the modifier. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    int32 ModifierIndex = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Level = 0.0f;

    /** Seconds left, 0 once expired but not yet removed, or -1 for an infinite effect. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float TimeRemaining = -1.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FGameplayEffectContextHandle Context;
};

/** How one attribute reaches its live value: base, every active modifier, then the attribute set's clamp. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicAttributeBreakdown {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FGameplayAttribute Attribute;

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

    /** Base with every counting term applied, by the same aggregator evaluation GAS runs. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Evaluated = 0.0f;

    /** Evaluated after the attribute set's clamp. A client shows the number the server sent. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    float Stored = 0.0f;

    /** The clamp rule that changed Evaluated, or None. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    FName ClampReason;

    /** Derived stats and effects held on Mass, then engine effects by channel, operation and order, then the modifiers of inhibited effects. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Stats")
    TArray<FMythicAttributeTerm> Terms;
};

UCLASS()
class MYTHIC_API UMythicAttributeReadLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    /** Reads one attribute of an actor. False when the actor has no Mythic ability system or no set for it. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Stats")
    static bool ReadAttribute(AActor *Actor, FGameplayAttribute Attribute, FMythicAttributeBreakdown &OutBreakdown);
};

namespace MythicAttributeProvenance {
    /**
     * Seconds an active effect has left, or -1 when it is infinite. A finite effect stays listed past its duration
     * until its removal runs or replicates, and reads 0 for that window rather than a negative that means infinite.
     */
    MYTHIC_API float ReadTimeRemaining(const FActiveGameplayEffect &Effect, float WorldTime);
}
