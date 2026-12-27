#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "World/Camping/MythicCampsiteCore.h"
#include "MythicValuesSettings.generated.h"

class UMythicEffect;
class UMythicAchievementSet;
class UMythicSkillDefinition;
class UMythicUnlockRuleSet;

/** Extra overall XP for a character who is good at many kinds of work. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicBreadthBonus {
    GENERATED_BODY()

    /** How far a proficiency has to be, as a fraction of its maximum XP from 0 to 1. Raise it so that only near masters count. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0", ClampMax = "1"))
    float Progress = 0.f;

    /** How many proficiencies have to reach Progress before the bonus is given. Raise it to ask for a broader character. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "1"))
    int32 Tracks = 1;

    /** Added to the overall XP multiplier, so 0.15 gives 15% more. Bonuses of several rows add up and raise the overall level. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0"))
    float Bonus = 0.f;
};

/** How the XP of every proficiency becomes one overall level. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicOverallXpRules {
    GENERATED_BODY()

    /** Bonuses for broad characters, highest Progress first. A proficiency counts only for the highest row it reaches. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (TitleProperty = "{Tracks} at {Progress}: +{Bonus}"))
    TArray<FMythicBreadthBonus> Breadth;

    /** A character with one proficiency in the first row and at most this many in the second is one-sided. Raise it to call more characters one-sided. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0"))
    int32 OneSidedTracks = 0;

    /** Taken off the overall XP multiplier of a one-sided character, so 0.2 costs 20%. Raise it to push players towards a second kind of work. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0", ClampMax = "1"))
    float OneSidedPenalty = 0.f;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Values"))
class MYTHIC_API UMythicValuesSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicValuesSettings &Get() { return *GetDefault<UMythicValuesSettings>(); }

    /** Enable stamina drain while sprinting in motion. Disable to allow free sprinting and prevent exhaustion from sprinting. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Sprint")
    bool bStaminaGatedSprint;

    /** Stamina points lost per world second of active sprinting, zero or higher. Raise for shorter bursts or lower for longer runs. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Sprint", meta = (ClampMin = "0"))
    float SprintStaminaDrainPerSecond;

    /** Stamina fraction required to resume sprinting, greater than zero and at most one. Raise for longer rests or lower to recover sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Sprint", meta = (ClampMin = "0.05", ClampMax = "1"))
    float SprintRecoverStaminaFraction;

    /** Enable metabolism and need effects on the authority. Disable to keep food and water at their last values and suppress survival states. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Survival")
    bool bSurvivalNeedsEnabled;

    /** World seconds between changes in wet chill while snow soaks a player, greater than zero. Raise for coarser cooling or lower for smoother cooling. Heat and shelter react immediately. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Survival", meta = (ClampMin = "0.05"))
    float SurvivalTickInterval;

    /** Nourishment points lost per world second, zero or higher. Raise to require more frequent food or lower to extend time between meals. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Survival", meta = (ClampMin = "0"))
    float NourishmentDecayPerSecond;

    /** Hydration points lost per world second, zero or higher. Raise to bring thirst sooner or lower to extend the time between drinks. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Survival", meta = (ClampMin = "0"))
    float HydrationDecayPerSecond;

    /** Warmth points gained per world second beside heat, zero or higher. Raise to recover from cold sooner or lower for longer rests. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0"))
    float WarmSourceWarmthPerSecond;

    /** Warmth points lost per world second in exposed cold weather, zero or higher. Raise to make shelter more valuable or lower to slow chilling. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0"))
    float ColdWeatherWarmthPerSecond;

    /** Extra warmth points lost per world second in cold at full wetness, zero or higher. Raise for harsher wet cold or lower to reduce that penalty. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0"))
    float WetChillWarmthPerSecond;

    /** Warmth points moved toward neutral per world second in mild conditions, zero or higher. Raise to recover sooner or lower to retain the previous temperature. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0"))
    float PassiveWarmthRegenPerSecond;

    /** Neutral fraction of maximum warmth, from zero to one. Raise for a warmer starting point and resting target or lower for a cooler one. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0", ClampMax = "1"))
    float NeutralWarmthFraction;

    /** Wetness points gained per world second in exposed rain or snow, zero or higher. Raise to soak faster or lower to give more time to find shelter. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0"))
    float WettingPerSecond;

    /** Wetness points lost per world second out of precipitation, zero or higher. Raise to dry sooner or lower to make wet cold persist. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Exposure", meta = (ClampMin = "0"))
    float DryingPerSecond;

    /** Nourishment fraction that triggers Starving, from zero to one. Raise to trigger sooner or lower to let characters travel longer between meals. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "1"))
    float StarvingThreshold;

    /** Nourishment fraction that triggers Well Fed, from zero to one. Raise to require larger meals or lower to grant the benefit sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "1"))
    float WellFedThreshold;

    /** Hydration fraction that triggers Dehydrated, from zero to one. Raise to require earlier drinks or lower to delay thirst. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "1"))
    float DehydratedThreshold;

    /** Warmth fraction that triggers Cold when dry, from zero to one. Raise for earlier cold exposure or lower for greater tolerance. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "1"))
    float ColdThreshold;

    /** Warmth fraction above which a character is overheated, from zero to one. Raise to tolerate more heat or lower for earlier heat stress. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "1"))
    float OverheatedThreshold;

    /** Fraction between entering and clearing need states, from zero to one half. Raise to prevent flicker or lower for quicker state changes. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "0.5"))
    float SurvivalHysteresisBand;

    /** Extra fraction added to the cold threshold at full wetness, from zero to one. Raise to chill wet characters sooner or lower for a smaller penalty. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States", meta = (ClampMin = "0", ClampMax = "1"))
    float WetColdAggravation;

    /** Stat changes while Starving, on players and NPCs. Use fixed Add (Base) modifiers on an infinite effect: a larger penalty makes hunger more urgent. Clear for the notice alone. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftClassPtr<UMythicEffect> SurvivalStarvingEffect;

    /** Stat changes while Well Fed, on players and NPCs. Use fixed Add (Base) modifiers on an infinite effect: a larger bonus rewards keeping food up. Clear for the notice alone. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftClassPtr<UMythicEffect> SurvivalWellFedEffect;

    /** Stat changes while Dehydrated, on players and NPCs. Use fixed Add (Base) modifiers on an infinite effect: a larger penalty makes water more urgent. Clear for the notice alone. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftClassPtr<UMythicEffect> SurvivalDehydratedEffect;

    /** Stat changes while Cold, on players and NPCs. Use fixed Add (Base) modifiers on an infinite effect: a larger penalty makes warmth more urgent. Clear for the notice alone. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftClassPtr<UMythicEffect> SurvivalColdEffect;

    /** Baseline nourishment capacity in points, greater than zero. Raise to hold more food or lower to reach starvation sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Capacity", meta = (ClampMin = "0"))
    float NourishmentCapacity;

    /** Baseline hydration capacity in points, greater than zero. Raise for longer journeys between drinks or lower for earlier thirst. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Capacity", meta = (ClampMin = "0"))
    float HydrationCapacity;

    /** Baseline warmth capacity in points, greater than zero. Raise to slow relative weather changes or lower to react sooner to heat and cold. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Capacity", meta = (ClampMin = "0"))
    float WarmthCapacity;

    /** Baseline wetness capacity in points, greater than zero. Raise to take longer to soak or lower to soak and dry sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Capacity", meta = (ClampMin = "0"))
    float WetnessCapacity;

    /** Lowest hunger fraction for a newly created hunter, from zero to one. Raise to encourage earlier hunts or lower for more well-fed hunters. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting", meta = (ClampMin = "0", ClampMax = "1"))
    float InitialHunterHungerMin;

    /** Highest hunger fraction for a newly created hunter, from the minimum to one. Raise to include hungrier hunters or lower for a narrower starting range. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting", meta = (ClampMin = "0", ClampMax = "1"))
    float InitialHunterHungerMax;

    /** Distinct starting hunger levels across the authored range, at least two. Raise to vary new hunters more finely or lower to group similar appetites. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting", meta = (ClampMin = "2"))
    int32 HunterAppetiteSteps;

    /** Fraction of nourishment capacity lost by a hunter per world second, zero or higher. Raise to hunt sooner or lower to increase the time between hunts. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting", meta = (ClampMin = "0"))
    float HunterHungerPerSecond;

    /** Fraction of nourishment capacity restored by a successful hunt, from zero to one. Raise to rest longer after a kill or lower to keep hunting. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting", meta = (ClampMin = "0", ClampMax = "1"))
    float PredationMealFraction;

    /** Give players the Camaraderie Effect while allies are near. Turn off to stop the distance checks for everyone. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camaraderie")
    bool bCamaraderieEnabled = true;

    /** How close an ally must be to count, in centimetres. Raise to let a party spread out, lower to make it stand together. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camaraderie", meta = (ClampMin = "0.0", Units = "cm"))
    float CamaraderieRadius = 1500.0f;

    /** The most allies that count at once. Raise to reward larger groups. Zero means no ally ever counts. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camaraderie", meta = (ClampMin = "0"))
    int32 MaxAllyStacks = 3;

    /** Amount per nearby ally sent to modifiers Set By Caller with SetByCaller.Generic, in the stat's own units. Leave at zero when the effect only grants tags or fixed amounts. Raising it makes a full party stronger than a solo player. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camaraderie", meta = (ClampMin = "0.0"))
    float PerAllyBonus = 0.0f;

    /** Effect a player keeps while at least one ally is near. Its duration is ignored. It ends when the last ally leaves. Leave empty for no ally effect. Validate Assets names any setting a player cannot hold. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camaraderie")
    TSoftClassPtr<UMythicEffect> CamaraderieEffect;

    /** Campfire comfort radius, maximum camp pieces per player, and Rested XP multiplier scaling shared across the camping subsystem and proficiency awards. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camping")
    FMythicCampingConfig Camping;

    /** Maximum overall character level derived from summed proficiency ranks in ProficiencyComponent, recipes, and scaling bands. Raise carefully with curve tables. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "1"))
    int32 MaxLevel = 60;

    /** How overall XP rewards broad characters and holds back one-sided ones. Each proficiency's own weight is on its asset. The result sets the overall level. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression")
    FMythicOverallXpRules OverallXp;

    /** Fraction of within-level proficiency XP lost on full player death, from zero to one. Zero disables XP loss; higher values impose steeper setbacks without de-leveling. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DeathProficiencyPenaltyFraction = 0.0f;

    /** Default achievement set resolved by UMythicAchievementComponent when a player has no component-level override. Preloaded at startup by UMythicAssetManager. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression")
    TSoftObjectPtr<UMythicAchievementSet> DefaultAchievementSet;

    /** Default permanent tag unlock rule set resolved by UMythicUnlockComponent when a player has no component override. Preloaded at startup by UMythicAssetManager. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression")
    TSoftObjectPtr<UMythicUnlockRuleSet> DefaultUnlockRuleSet;

    /** Approved equippable skill definitions indexed by UMythicAbilityCatalog at startup and shown in player ability pickers. Remove or add assets to control selectable skills. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression|Skills")
    TArray<TSoftObjectPtr<UMythicSkillDefinition>> AbilityCatalog;

    /** Running total of skill uses required to unlock each consecutive rank on skills using the shared ladder, strictly increasing per step. Empty prevents rank-ups from usage. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression|Skills")
    TArray<int32> SkillLevelUseThresholds;

    /** Per-level multiplier applied to cumulative use totals past the last entry in SkillLevelUseThresholds, at least 1.0. Raise for steeper endgame skill rank progression. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Progression|Skills", meta = (ClampMin = "1.0"))
    float SkillLevelUseTailGrowth = 1.5f;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
