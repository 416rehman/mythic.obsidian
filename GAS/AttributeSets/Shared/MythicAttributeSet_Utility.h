
#pragma once
#include "GAS/MythicCombatComponent.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MythicAttributeSet_Utility.generated.h"

UCLASS()
class MYTHIC_API UMythicAttributeSet_Utility : public UMythicAttributeSet {
    GENERATED_BODY()

protected:
    /** Resolve scales with player level and is the primary stat MaxStamina derives from. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData Resolve;

    /** Maximum stamina available to combat, traversal, and other stamina-consuming actions. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData MaxStamina;

    /** Stamina restored per second while regeneration is permitted. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData StaminaRegenRate;

    /** Fractional stamina-cost reduction where 0.25 means twenty-five percent. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData StaminaCostReduction;

    /** Fractional cooldown reduction applied to eligible abilities. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData CooldownReduction;

    /** Runtime cap for CooldownReduction; defaults to 0.60. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData MaxCooldownReduction;

    /** Fractional bonus applied to proficiency XP earned from eligible sources. */
    UPROPERTY(BlueprintReadOnly, Category="Utility")
    FGameplayAttributeData ProficiencyXPBonus;

    /** Canonical movement scalar: 1.0 is authored speed and 2.0 is double speed. */
    UPROPERTY(BlueprintReadOnly, Category = "Utility")
    FGameplayAttributeData MovementSpeedMultiplier;

    /** Multiplier used only for item-rarity reward selection; 1.0 is the authored baseline. */
    UPROPERTY(BlueprintReadOnly, Category = "Utility")
    FGameplayAttributeData ItemRarityFind;

    /** Multiplier used only for item-quantity reward selection; 1.0 is the authored baseline. */
    UPROPERTY(BlueprintReadOnly, Category = "Utility")
    FGameplayAttributeData ItemQuantityFind;

    /**
     * Multiplies authoritative harvesting work after exact-tool validation; 1.0 is baseline.
     * This is a normal data-driven Utility stat and never selects a tool, node, reward, or proficiency.
     */
    UPROPERTY(BlueprintReadOnly, Category = "Utility")
    FGameplayAttributeData HarvestWorkMultiplier;

    virtual TConstArrayView<FMythicBoundedAttributePair> GetBoundedAttributePairs() const override;

public:
    UMythicAttributeSet_Utility();

    virtual FMythicAttributeLimits GetFixedLimits(const FGameplayAttribute &Attribute) const override;

    static bool IsReductionFractionAttribute(const FGameplayAttribute &Attribute);

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, Resolve)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, MaxStamina)
    virtual void PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) override;
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, StaminaRegenRate)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, StaminaCostReduction)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, CooldownReduction)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, MaxCooldownReduction)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, ProficiencyXPBonus)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, MovementSpeedMultiplier)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, ItemRarityFind)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, ItemQuantityFind)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Utility, HarvestWorkMultiplier)
};
