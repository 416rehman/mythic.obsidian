
#pragma once

#include "GAS/MythicCombatComponent.h"
#include "World/Survival/MythicSurvivalValues.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MythicAttributeSet_Survival.generated.h"

UCLASS()
class MYTHIC_API UMythicAttributeSet_Survival : public UMythicAttributeSet {
    GENERATED_BODY()

protected:
    /** The name an effect uses to feed, in nourishment points. It holds no value. */
    UPROPERTY(Transient)
    FGameplayAttributeData NourishmentChange;

    /** Maximum nourishment capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData MaxNourishment;

    /** Maximum hydration capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData MaxHydration;

    /** Maximum warmth gauge capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData MaxWarmth;

    /** Maximum wetness gauge capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData MaxWetness;

    /** Food points lost per world second, including modifiers from active effects. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData NourishmentDecayRate;

    /** Water points lost per world second, including modifiers from active effects. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData HydrationDecayRate;

    friend class UMythicCombatComponent;
    friend class UMythicLifeComponent;
    TWeakObjectPtr<class UMythicLifeComponent> Body;
    TOptional<FMythicNeedLevels> PausedLevels;

    virtual void PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) override;

public:
    UMythicAttributeSet_Survival();
    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const override;
    virtual FMythicAttributeLimits GetFixedLimits(const FGameplayAttribute &Attribute) const override;
    using FLevel = float FMythicNeedLevels::*;
    static FLevel FindBalance(const FGameplayAttribute &Capacity);
    FMythicNeedLevels GetLevels() const;

    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, NourishmentChange)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, NourishmentDecayRate)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxNourishment)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, HydrationDecayRate)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxHydration)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxWarmth)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxWetness)

    float GetNourishment() const { return GetLevels().Nourishment; }
    float GetHydration() const { return GetLevels().Hydration; }
    float GetWarmth() const { return GetLevels().Warmth; }
    float GetWetness() const { return GetLevels().Wetness; }
    float GetHunger() const { return GetMaxNourishment() > 0.f ? 1.f - GetNourishment() / GetMaxNourishment() : 0.f; }
    float GetThirst() const { return GetMaxHydration() > 0.f ? 1.f - GetHydration() / GetMaxHydration() : 0.f; }
};
