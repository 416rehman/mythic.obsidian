
#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MythicAttributeSet_Proficiencies.generated.h"

UCLASS()
class MYTHIC_API UMythicAttributeSet_Proficiencies : public UMythicAttributeSet {
    GENERATED_BODY()

protected:
    /** Lifetime Combat XP earned from fighting and defeating enemies. */
    UPROPERTY(BlueprintReadOnly, Category = "Combat Proficiency")
    FGameplayAttributeData CombatProficiency;
    /** Maximum cumulative Combat XP, paired with CombatProficiency by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Combat Proficiency")
    FGameplayAttributeData CombatProficiencyMax;

    /** Lifetime Woodcutting XP earned from felling and processing trees. */
    UPROPERTY(BlueprintReadOnly, Category = "Woodcutting Proficiency")
    FGameplayAttributeData WoodcuttingProficiency;
    /** Maximum cumulative Woodcutting XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Woodcutting Proficiency")
    FGameplayAttributeData WoodcuttingProficiencyMax;

    /** Lifetime Mining XP earned from digging and extracting ore. */
    UPROPERTY(BlueprintReadOnly, Category = "Mining Proficiency")
    FGameplayAttributeData MiningProficiency;
    /** Maximum cumulative Mining XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Mining Proficiency")
    FGameplayAttributeData MiningProficiencyMax;

    /** Lifetime Construction XP earned from building and repairing structures. */
    UPROPERTY(BlueprintReadOnly, Category = "Construction Proficiency")
    FGameplayAttributeData ConstructionProficiency;
    /** Maximum cumulative Construction XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Construction Proficiency")
    FGameplayAttributeData ConstructionProficiencyMax;

    /** Lifetime Trading XP earned from commerce and market activity. */
    UPROPERTY(BlueprintReadOnly, Category = "Trading Proficiency")
    FGameplayAttributeData TradingProficiency;
    /** Maximum cumulative Trading XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Trading Proficiency")
    FGameplayAttributeData TradingProficiencyMax;

    /** Lifetime Hunting XP earned from tracking and defeating wildlife. */
    UPROPERTY(BlueprintReadOnly, Category = "Hunting Proficiency")
    FGameplayAttributeData HuntingProficiency;
    /** Maximum cumulative Hunting XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Hunting Proficiency")
    FGameplayAttributeData HuntingProficiencyMax;

    /** Lifetime Fishing XP earned from catching fish. */
    UPROPERTY(BlueprintReadOnly, Category = "Fishing Proficiency")
    FGameplayAttributeData FishingProficiency;
    /** Maximum cumulative Fishing XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Fishing Proficiency")
    FGameplayAttributeData FishingProficiencyMax;

    /** Lifetime Farming XP earned from planting and tending crops. */
    UPROPERTY(BlueprintReadOnly, Category = "Farming Proficiency")
    FGameplayAttributeData FarmingProficiency;
    /** Maximum cumulative Farming XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Farming Proficiency")
    FGameplayAttributeData FarmingProficiencyMax;

    /** Lifetime Harvesting XP earned from gathering crops and wild plants. */
    UPROPERTY(BlueprintReadOnly, Category = "Harvesting Proficiency")
    FGameplayAttributeData HarvestingProficiency;
    /** Maximum cumulative Harvesting XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Harvesting Proficiency")
    FGameplayAttributeData HarvestingProficiencyMax;

    /** Lifetime Crafting XP earned from creating items. */
    UPROPERTY(BlueprintReadOnly, Category = "Crafting Proficiency")
    FGameplayAttributeData CraftingProficiency;
    /** Maximum cumulative Crafting XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Crafting Proficiency")
    FGameplayAttributeData CraftingProficiencyMax;

    /** Lifetime Alchemy XP earned from creating potions, poisons, and reagents. */
    UPROPERTY(BlueprintReadOnly, Category = "Alchemy Proficiency")
    FGameplayAttributeData AlchemyProficiency;
    /** Maximum cumulative Alchemy XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Alchemy Proficiency")
    FGameplayAttributeData AlchemyProficiencyMax;

    /** Lifetime Cooking XP earned from preparing food. */
    UPROPERTY(BlueprintReadOnly, Category = "Cooking Proficiency")
    FGameplayAttributeData CookingProficiency;
    /** Maximum cumulative Cooking XP, paired by its Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Cooking Proficiency")
    FGameplayAttributeData CookingProficiencyMax;

    /** Weighted overall XP derived from every configured proficiency track. */
    UPROPERTY(BlueprintReadOnly, Category = "Overall Xp")
    FGameplayAttributeData OverallXp;
    /** Weighted account-wide XP capacity derived from every proficiency capacity Stat Definition. */
    UPROPERTY(BlueprintReadOnly, Category = "Overall Xp")
    FGameplayAttributeData OverallXpMax;

    virtual TConstArrayView<FMythicBoundedAttributePair> GetBoundedAttributePairs() const override;

    /** Each track's capacity is written by its proficiency definition, so it is state, not a stat. */
    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const override;

public:
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, CombatProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, CombatProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, WoodcuttingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, WoodcuttingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, MiningProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, MiningProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, ConstructionProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, ConstructionProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, TradingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, TradingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, HuntingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, HuntingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, FishingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, FishingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, FarmingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, FarmingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, HarvestingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, HarvestingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, CraftingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, CraftingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, AlchemyProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, AlchemyProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, CookingProficiency);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, CookingProficiencyMax);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, OverallXp);
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Proficiencies, OverallXpMax);
    const float COMBAT_WEIGHT = 2.2f;
    const float MINING_WEIGHT = 2.0f;
    const float WOODCUTTING_WEIGHT = 2.0f;
    const float HUNTING_WEIGHT = 2.0f;
    const float CRAFTING_WEIGHT = 1.8f;
    const float CONSTRUCTION_WEIGHT = 1.8f;
    const float FISHING_WEIGHT = 1.5f;
    const float HARVESTING_WEIGHT = 1.5f;
    const float FARMING_WEIGHT = 1.5f;
    const float TRADING_WEIGHT = 1.5f;
    const float ALCHEMY_WEIGHT = 1.3f;
    const float COOKING_WEIGHT = 1.0f;
    const float HIGH_SKILL_MULTIPLIER = 0.15f;
    const float MEDIUM_SKILL_MULTIPLIER = 0.10f;
    const float LOW_SKILL_MULTIPLIER = 0.05f;

public:

    virtual void PreAttributeBaseChange(const FGameplayAttribute &Attribute, float &NewValue) const override;

    /**
     * The multiplier a gain of XP is worth once everything that scales it is folded together. Rested multiplies
     * rather than adds, because it is a state the player earned away from the work rather than a stat they carry.
     */
    static float ComposeXpMultipliers(float ProficiencyXpBonus, float EnlightenBonus, float RestedMultiplier);

    float ScaleProficiencyXpGain(float BaseXp, const UAbilitySystemComponent *ASC) const;

    static float ApplyWorldTierXpMultiplier(float ScaledXp, float WorldTierMultiplier);

    virtual void PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) override;

    static int32 GetLevel(const UAbilitySystemComponent* ASC, bool& found);

    /** The one XP-to-level formula, shared by GetLevel and every magnitude calculation that captures XP. */
    static int32 LevelFromXp(float CurrentXp, float MaxXp);

    /**
     * The current level plus the XP window around it: how far into the level the character is and how
     * wide the level is, in the same units as CurrentXp. This is what a level readout shows - lifetime
     * totals mean nothing to a player mid-bar.
     */
    static void GetLevelXpWindow(float CurrentXp, float MaxXp, int32 &OutLevel, float &OutIntoLevel, float &OutLevelSpan);

private:
    float CalculateOverallXpMax();
    float CalculateOverallXp();
};
