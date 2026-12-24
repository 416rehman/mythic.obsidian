#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicTriggerSpec.generated.h"

UENUM(BlueprintType)
enum class EMythicTriggerFacing : uint8 {
    /** No facing requirement. */
    Any,
    /** The wearer stands in front of the other participant. */
    Front,
    /** The wearer stands behind the other participant. */
    Behind,
    /** The wearer stands to either side. */
    Flank,
};

UENUM(BlueprintType)
enum class EMythicTriggerTarget : uint8 {
    /** The other participant in the event, such as the attacker on a received hit. */
    Other,
    /** The wearer. */
    Self,
};

/** All selected conditions must hold before this rule can count the event. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTriggerCondition {
    GENERATED_BODY()

    /** Required weather, time or season. A parent tag accepts any of its children. Leave empty for all conditions. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition", meta = (Categories = "Environment"))
    FGameplayTag RequiredWorldTag;

    /** Requires this event tag or a child tag. A proficiency event can identify a particular track. Leave empty for all tracks. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition")
    FGameplayTag RequiredEventTag;

    /** Tags the wearer must have. An empty query accepts any wearer. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition")
    FGameplayTagQuery SourceQuery;

    /** Tags required on the selected target before a search for nearby recipients. An empty query accepts any target. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition")
    FGameplayTagQuery TargetQuery;

    /** Minimum share of the wearer's health, from 0 to 1. Raise it to exclude wounded wearers. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SourceHealthMin = 0.0f;

    /** Maximum share of the wearer's health, from 0 to 1. Lower it to require more damage. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SourceHealthMax = 1.0f;

    /** Where the wearer stands relative to the other participant, even when the effect applies to the wearer. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition")
    EMythicTriggerFacing RequiredFacing = EMythicTriggerFacing::Any;

    /** Cosine from 0 to 1. Larger values narrow the front and back arcs and widen the flanks. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float FacingThreshold = 0.707f;

    /** Minimum share of the selected target's health, from 0 to 1. Raise it to exclude wounded targets. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float TargetHealthMin = 0.0f;

    /** Maximum share of the selected target's health, from 0 to 1. Lower it to require more damage. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Condition", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float TargetHealthMax = 1.0f;

    bool Matches(const FGameplayTagContainer &WorldTags, const FGameplayTagContainer &EventTags,
        const FGameplayTagContainer &SourceTags, const FGameplayTagContainer &TargetTags,
        float SourceHealth, float TargetHealth) const;

    static EMythicTriggerFacing ResolveFacing(const FVector &OtherForward, const FVector &OtherToOwner, float Threshold);
    static bool PassesFacing(EMythicTriggerFacing Required, EMythicTriggerFacing Actual) {
        return Required == EMythicTriggerFacing::Any || Required == Actual;
    }
};

/** A reaction to one event. Each item copy tracks its own count and cooldown. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTriggerSpec {
    GENERATED_BODY()

    /** The combat or gameplay event that can trigger this response. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    FGameplayTag TriggerEvent;

    /** Use the item's roll for this tag as the chance. Leave empty to use Chance. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    FGameplayTag ChanceParameter;

    /** Chance from 0 to 1. Raising this makes more qualifying events trigger the status. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float Chance = 1.0f;

    /** The status to apply to each qualifying recipient. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (Categories = "Status.Type"))
    FGameplayTag StatusToApply;

    /** Use the item's roll for this tag as the duration in seconds. Leave empty to use Duration. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    FGameplayTag DurationParameter;

    /** Seconds the status lasts. A higher value extends the effect. Zero uses the status definition. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (ClampMin = "0.0"))
    float Duration = 0.0f;

    /** Choose the wearer or the other participant. For an area effect this sets the centre of the search. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    EMythicTriggerTarget Target = EMythicTriggerTarget::Other;

    /** Seconds before this rule can trigger again on the same item. Zero allows consecutive events. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (ClampMin = "0.0"))
    float InternalCooldown = 0.0f;

    /** Requirements for this event to count toward a reaction. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    FMythicTriggerCondition Condition;

    /**
     * Radius in centimetres around the selected target. Zero affects just that target. Increase it to reach more nearby
     * enemies. Neutral characters are spared unless this hit struck them. Allies are spared unless friendly fire is on.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (ClampMin = "0.0"))
    float Radius = 0.0f;

    /** Use the item's roll for this tag as the search radius in centimetres. Leave empty to use Radius. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger")
    FGameplayTag RadiusParameter;

    /** Number of nearest eligible characters in the search. Raise it to include more. Zero includes everyone in range. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (ClampMin = "0"))
    int32 MaxTargets = 0;

    /** Count qualifying events on this item and trigger on each Nth one. Zero and one try every event. Higher values trigger less often. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Trigger", meta = (ClampMin = "0"))
    int32 EveryNthEvent = 0;

    bool CanApplyToMass() const { return TriggerEvent.IsValid() && StatusToApply.IsValid(); }
};
