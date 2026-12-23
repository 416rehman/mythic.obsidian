
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "Progression/Skills/MythicSkillDefinition.h"
#include "MythicGA_Skill.generated.h"

UENUM(BlueprintType, meta = (ScriptName = "MythicSkillShapeType"))
enum class EMythicSkillShape : uint8 {
    // Everything within Radius of the query origin, whatever direction it lies in. Nova, Shockwave, Maelstrom.
    Sphere,

    // A horizontal slice AngleDegrees wide about the caster's facing. Height is ignored, so a swing reaches a
    // target up a slope exactly as it reaches one on level ground. Cleave, WideSwing.
    Arc,

    // A true cone about the caster's facing, bounded in every direction rather than only in yaw.
    Cone,

    // The nearest thing inside Radius and nothing else. SkillTargetCountBonus is what lets a thrust pierce.
    Single,
};

UENUM(BlueprintType)
enum class EMythicSkillMovement : uint8 {
    None,

    // Root-motion travel over MovementDuration. The movement component owns the move, so the capsule still
    // collides and the same move replays under client prediction rather than arriving by RPC.
    Dash,

    // Instant and server-authoritative. Swept, so it stops at a wall instead of going through one.
    Teleport,
};

/**
 * The volume a skill takes its targets from. The world query is always a sphere of Radius at the origin - the
 * angle narrows what that sphere found, so a wide arc and a full circle cost the same query.
 */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSkillShape {
    GENERATED_BODY()

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Shape")
    EMythicSkillShape Shape = EMythicSkillShape::Sphere;

    // Centimetres, before SkillRadiusBonus. 0 reaches nobody.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Shape", meta = (ClampMin = "0.0"))
    float Radius = 300.0f;

    // Full width of an Arc or Cone, ignored by the other two. 360 is a full turn; 0 is dead ahead only.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Shape", meta = (ClampMin = "0.0", ClampMax = "360.0"))
    float AngleDegrees = 90.0f;

    // Centimetres ahead of the caster the query sits. This is how a skill drops its sphere out in front.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Shape")
    float ForwardOffset = 0.0f;

    /**
     * Most targets the shape may take, before SkillTargetCountBonus, nearest first. 0 takes everyone it finds -
     * and a target-count bonus has nothing to add to everyone, so it is ignored on an uncapped skill.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Shape", meta = (ClampMin = "0"))
    int32 MaxTargets = 0;
};

/**
 * Which candidates a shape takes. Pure geometry over points, with no world and no actors in it, so every arc,
 * cone and cap case is unit-testable: the ability does the overlap, this decides what the overlap meant.
 */
struct MYTHIC_API FMythicSkillTargeting {
    // Cosine bounding an Arc or Cone. AngleDegrees is the full width, so 90 allows 45 either side of forward.
    static float CosineHalfAngle(float AngleDegrees);

    // Where the query sits: ForwardOffset centimetres ahead of the caster.
    static FVector ResolveOrigin(const FMythicSkillShape &Shape, const FVector &ActorLocation, const FVector &Forward);

    // Whether one point is inside the shape. A shape with no radius contains nothing.
    static bool IsInside(const FMythicSkillShape &Shape, const FVector &Origin, const FVector &Forward, const FVector &Point);

    /**
     * Indices of the points the shape takes, nearest to Origin first and trimmed to the shape's MaxTargets.
     * Nearest-first matters wherever the cap bites: a capped skill must keep the targets it is standing on.
     */
    static void SelectTargets(const FMythicSkillShape &Shape, const FVector &Origin, const FVector &Forward,
                              const TArray<FVector> &Points, TArray<int32> &OutSelected);
};

struct MYTHIC_API FMythicAreaAction {
    FMythicSkillShape Scaled;
    const FMythicDamageContainer *Damage;
    FGameplayTag Status;
    float Chance;
    float Duration = 0.f;
    bool bEnemiesOnly = false;

    int32 Apply(const FMythicDamageAction &Strike, FGameplayEffectContextHandle Source) const;
};

/**
 * What the modifiers a character has switched on add up to. A skill can carry several at once, so the ability folds
 * one set of numbers rather than walking the list at every resolve point.
 */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSkillModifierTotals {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Skill")
    float RadiusDelta = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Skill")
    int32 TargetCountDelta = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Skill")
    float DurationDelta = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Skill")
    float MovementDistanceDelta = 0.0f;

    // Two modifiers naming a status is a choice between them, not a sum, so the later one wins.
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Skill")
    FGameplayTag StatusOverride;

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|Skill")
    float StatusChanceDelta = 0.0f;

    /**
     * What the modifiers at ActiveIndices change, summed. An index the definition no longer has contributes nothing,
     * so content that dropped a modifier cannot make a saved character's build read past the end of the list.
     */
    static FMythicSkillModifierTotals Sum(const TArray<FMythicSkillModifier> &Modifiers, const TArray<int32> &ActiveIndices);
};

/**
 * A skill made of settings alone: the shape it queries, the damage and status it deals to what it finds, what it does
 * to the caster and how it moves them. A Blueprint child needs no graph.
 *
 * Gear moves the radius, the target count and how long the self effect lasts. The modifiers bought on the skill move
 * those three, the movement distance, the status chance and which status lands. Both add to the authored number.
 */
UCLASS()
class MYTHIC_API UMythicGA_Skill : public UMythicGA_AbilityWindow {
    GENERATED_BODY()

public:
    UMythicGA_Skill() { bRequiresCameraAim = false; }

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(class FDataValidationContext &Context) const override;
#endif

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill")
    FMythicSkillShape Shape;

    /** Damage dealt to every target. Leave both effects unset for a skill that deals none, such as a stance or a blink. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill")
    FMythicDamageContainer Damage;

    /** The status each target can receive. Leave empty for none. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill", meta = (Categories = "Status.Type"))
    FGameplayTag StatusToApply;

    /** Chance from zero to one that the status lands on each target. Their resistance is rolled after it. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StatusChance = 1.0f;

    /** Healing, food or a timed buff the caster receives. Validate Assets explains an effect the caster cannot take. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill")
    TSubclassOf<UGameplayEffect> SelfEffect;

    /** Seconds a buff in Self Effect lasts, before gear and modifiers. Zero uses the effect's own duration. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill", meta = (ClampMin = "0.0", Units = "s"))
    float SelfEffectDuration = 0.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill|Movement")
    EMythicSkillMovement Movement = EMythicSkillMovement::None;

    /** Distance travelled forward, in centimetres. Zero keeps the caster in place whatever Movement says. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill|Movement", meta = (ClampMin = "0.0", Units = "cm"))
    float MovementDistance = 0.0f;

    /** Seconds a Dash takes to cover its distance. A Teleport is instant. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic|Skill|Movement", meta = (ClampMin = "0.01", Units = "s"))
    float MovementDuration = 0.2f;

    // What the caster's active modifiers on this skill add up to.
    UFUNCTION(BlueprintPure, Category = "Mythic|Skill")
    FMythicSkillModifierTotals GetModifierTotals() const;

    // The authored shape with the active modifiers and the caster's gear folded in. What the query uses.
    UFUNCTION(BlueprintPure, Category = "Mythic|Skill")
    FMythicSkillShape ResolveShape() const;

    // MovementDistance with the active modifiers folded in. No attribute moves it yet.
    UFUNCTION(BlueprintPure, Category = "Mythic|Skill")
    float ResolveMovementDistance() const;

    // The Status.Type.* this skill inflicts once an active modifier has had its say.
    UFUNCTION(BlueprintPure, Category = "Mythic|Skill")
    FGameplayTag ResolveStatusToApply() const;

    // StatusChance with the active modifiers folded in. No attribute moves it yet.
    UFUNCTION(BlueprintPure, Category = "Mythic|Skill")
    float ResolveStatusChance() const;

    /** Seconds a self effect authored to last this long stays on the caster, after gear and modifiers. */
    float ResolveSelfEffectDuration(float Authored) const;

    // Never negative: a cursed radius shrinks a skill, it does not turn it inside out.
    static float ScaleRadius(float Authored, float Bonus, float ModifierDelta = 0.0f);

    /**
     * An uncapped skill (0) stays uncapped: only the authored number says whether the skill has a cap at all, so a
     * modifier that takes targets away caps a skill harder rather than uncapping it. A capped one never falls below
     * a single target.
     */
    static int32 ScaleTargetCount(int32 Authored, float Bonus, int32 ModifierDelta = 0);

    static float ScaleDuration(float Authored, float Bonus, float ModifierDelta = 0.0f);

    // An authored 0 means the skill does not move you, so no modifier can make it dash.
    static float ScaleMovementDistance(float Authored, float ModifierDelta);

    // Stays a probability: stacked chance modifiers can reach certainty, never pass it.
    static float ScaleStatusChance(float Authored, float ModifierDelta);

    /** Shortest a scaled duration may become. Zero would mean the effect has no duration. */
    static constexpr float MinScaledDuration = 0.1f;

    // Where a Dash or a Teleport aims. They differ in how they travel, not in where they land.
    static FVector ComputeMovementDestination(const FVector &Start, const FVector &Forward, float Distance);

    bool HasDamage() const { return Damage.DamageCalculationEffect != nullptr || Damage.DamageApplicationEffect != nullptr; }

protected:
    virtual void OnWindowStarted_Implementation() override;
    virtual void OnPredictedWindowStarted_Implementation() override;
    virtual void OnWindowSignal_Implementation(FName Name, const FMythicAbilitySignal &Signal) override;

private:
    /** True while a Dash carries the caster. */
    bool StartMovement();
    bool StartDash();
    void Teleport();
    void ApplySelfEffect();
    void HitTargets();
};
