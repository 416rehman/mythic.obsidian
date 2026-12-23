
#pragma once

#include "CoreMinimal.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MythicAttributeSet_Offense.generated.h"

UCLASS()
class MYTHIC_API UMythicAttributeSet_Offense : public UMythicAttributeSet {
    GENERATED_BODY()

protected:
    /**
     * The main damage stat, in whole points. The stat contributions in the combat settings set how much each point
     * adds to hits and to damage over time.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData Power;

    /**
     * Damage each hit starts from, in points, before skill, weapon and critical bonuses. Raise it to strengthen attacks
     * and every skill that uses weapon damage.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData DamagePerHit;

    /**
     * Speed added to the normal attack rate, as a fraction: 0 is normal, 0.2 swings 20% faster. The whole swing speeds
     * up, so hits land sooner. The combat settings hold the slowest and fastest rate.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData AttackSpeed;

    /**
     * Chance that a hit is critical, from 0 (never) to 1 (always). Raise it for more critical hits. Skills, weapons
     * and critical hit talents all read it.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData CriticalHitChance;

    /**
     * Extra damage a critical hit deals, as a fraction: 0.5 adds 50%, 0 adds nothing. It only matters when Critical
     * Hit Chance succeeds.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData CriticalHitDamage;

    /**
     * Chance that a hit adds burn buildup, from 0 (never) to 1 (every hit). Raise it so burn lands after fewer hits.
     * The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyBurnOnHitChance;

    /**
     * Chance that a hit adds bleed buildup, from 0 (never) to 1 (every hit). Raise it so bleed lands after fewer hits.
     * The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyBleedOnHitChance;

    /**
     * Chance that a hit adds poison buildup, from 0 (never) to 1 (every hit). Raise it so poison lands after fewer
     * hits. The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyPoisonOnHitChance;

    /**
     * Chance that a hit adds slow buildup, from 0 (never) to 1 (every hit). Raise it so slow lands after fewer hits.
     * The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplySlowOnHitChance;

    /**
     * Chance that a hit adds freeze buildup, from 0 (never) to 1 (every hit). Raise it so freeze lands after fewer
     * hits. The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyFreezeOnHitChance;

    /**
     * Chance that a hit adds stun buildup, from 0 (never) to 1 (every hit). Raise it so stun lands after fewer hits.
     * The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyStunOnHitChance;

    /**
     * Chance that a hit adds weaken buildup, from 0 (never) to 1 (every hit). Raise it so weaken lands after fewer
     * hits. The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyWeakenOnHitChance;

    /**
     * Chance that a hit adds terrify buildup, from 0 (never) to 1 (every hit). Raise it so terrify lands after fewer
     * hits. The target's resistance still applies.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ApplyTerrifyOnHitChance;

    /**
     * Strengthens the slow, weaken and terrify this character applies, as a fraction: 0.2 makes them 20% stronger, 0
     * leaves them as the status asset sets them.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData ControlPotency;

    /**
     * Extra damage from skills, as a fraction: 0.25 adds 25%. Basic attacks ignore it. High totals give less and less,
     * as set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusSkillDamage;

    /**
     * Fraction of a target's buildup threshold this attacker removes, so statuses land sooner. The matching axis
     * to a defender's resistance, which had no attacking counterpart.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData StatusThresholdReduction;

    /**
     * Extra damage when the hit comes from a sword, as a fraction: 0.25 adds 25%. High totals give less and less, as
     * set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusSwordDamage;

    /**
     * Extra damage when the hit comes from an axe, as a fraction: 0.25 adds 25%. High totals give less and less, as
     * set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusAxeDamage;

    /**
     * Extra damage when the hit comes from a dagger, as a fraction: 0.25 adds 25%. High totals give less and less, as
     * set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusDaggerDamage;

    /**
     * Extra damage when the hit comes from a sickle, as a fraction: 0.25 adds 25%. High totals give less and less, as
     * set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusSickleDamage;

    /**
     * Extra damage when the hit comes from a spear, as a fraction: 0.25 adds 25%. High totals give less and less, as
     * set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusSpearDamage;

    /**
     * Extra damage when the hit comes from a hammer, as a fraction: 0.25 adds 25%. High totals give less and less, as
     * set in the combat settings.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusHammerDamage;

    /**
     * Extra damage to a target that has a status effect, as a fraction: 0.25 adds 25%. Raise it to reward applying a
     * status before the big hit.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData IncreasedDamageToEnemiesUnderStatusEffects;

    /** Extra damage to elites, champions and bosses, as a fraction: 0.25 adds 25%. Common enemies ignore it. */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BonusDamageToSuperiorEnemies;

    /** Multiplies all damage this character deals: 1 is normal, 0.8 is 20% less. Hunger and similar penalties lower it. */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData OutgoingDamageMultiplier;

    /**
     * Multiplies the buildup each hit adds toward a status: 1 is normal, 2 reaches the status in half the hits. This
     * is what a status build stacks.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData StatusBuildupMultiplier;

    // One stat per status, so a poison build and a fire build differ. Only burn, bleed and poison deal damage.

    /** Extra damage from the burn this character applies, as a fraction: 0.35 adds 35%, 0 leaves the status asset's damage alone. */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BurnBonusDamage;

    /**
     * Extra damage from the bleed this character applies, as a fraction: 0.35 adds 35%, 0 leaves the status asset's
     * damage alone.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BleedBonusDamage;

    /**
     * Extra damage from the poison this character applies, as a fraction: 0.35 adds 35%, 0 leaves the status asset's
     * damage alone.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData PoisonBonusDamage;

    /**
     * Multiplies how long the burn this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BurnDurationMultiplier;

    /**
     * Multiplies how long the bleed this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData BleedDurationMultiplier;

    /**
     * Multiplies how long the poison this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData PoisonDurationMultiplier;

    /**
     * Multiplies how long the slow this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData SlowDurationMultiplier;

    /**
     * Multiplies how long the freeze this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData FreezeDurationMultiplier;

    /**
     * Multiplies how long the stun this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData StunDurationMultiplier;

    /**
     * Multiplies how long the weaken this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData WeakenDurationMultiplier;

    /**
     * Multiplies how long the terrify this character applies lasts: 1 is the time set in the status asset, 1.5 is 50%
     * longer. High totals give less and less.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData TerrifyDurationMultiplier;

    /**
     * What a skill does, moved by gear instead of by re-authoring the skill. Each adds to the number the skill
     * authored: radius 400 with SkillRadiusBonus 50 queries 450.
     *
     * Generic rather than per-skill on purpose. Per-skill quantifiers are the eventual design, but sixteen
     * skills times four quantifiers is sixty-four attributes for a set with no content in it yet. A skill that
     * earns its own stat gets one added beside these.
     *
     * There is deliberately no skill damage stat here. BonusSkillDamage above already scales every hit tagged
     * GAS.Ability.Type.Skill inside the damage execution, so a second one would double-dip.
     */

    /**
     * Centimetres added to the radius of this character's skills: 50 turns a 400 cm skill into 450 cm. It also widens
     * rune effects that have a radius.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData SkillRadiusBonus;

    /**
     * Extra targets each skill can hit on top of the number set in the skill. It changes nothing on a skill with no
     * target limit.
     */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData SkillTargetCountBonus;

    /** Seconds added to how long this character's skills last. */
    UPROPERTY(Category = "Offense", EditAnywhere, BlueprintReadWrite)
    FGameplayAttributeData SkillDurationBonus;

public:
    UMythicAttributeSet_Offense();

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, Power);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, DamagePerHit);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, AttackSpeed);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, CriticalHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, CriticalHitDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyBurnOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyBleedOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyPoisonOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplySlowOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyFreezeOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyStunOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyWeakenOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ApplyTerrifyOnHitChance);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, ControlPotency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusSkillDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, StatusThresholdReduction);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusSwordDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusAxeDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusDaggerDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusSickleDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusSpearDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusHammerDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, IncreasedDamageToEnemiesUnderStatusEffects);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BonusDamageToSuperiorEnemies);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, OutgoingDamageMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, StatusBuildupMultiplier);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BurnBonusDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BleedBonusDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, PoisonBonusDamage);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BurnDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, BleedDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, PoisonDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, SlowDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, FreezeDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, StunDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, WeakenDurationMultiplier);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, TerrifyDurationMultiplier);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, SkillRadiusBonus);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, SkillTargetCountBonus);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Offense, SkillDurationBonus);

    virtual FMythicAttributeLimits GetFixedLimits(const FGameplayAttribute &Attribute) const override;

    static bool IsProbabilityAttribute(const FGameplayAttribute &Attribute);

    // True for the per-status scaling stats, which share one clamp: never negative, or gear would cure on hit.
    static bool IsStatusScalingAttribute(const FGameplayAttribute &Attribute);
};
