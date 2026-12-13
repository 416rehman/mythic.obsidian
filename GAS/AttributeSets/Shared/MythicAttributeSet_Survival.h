
#pragma once

#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "MythicAttributeSet_Survival.generated.h"

UCLASS()
class MYTHIC_API UMythicAttributeSet_Survival : public UMythicAttributeSet {
    GENERATED_BODY()

protected:
    /** Food: zero is starving and MaxNourishment is fully fed. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_Nourishment)
    FGameplayAttributeData Nourishment;
    /** Maximum nourishment capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_MaxNourishment)
    FGameplayAttributeData MaxNourishment;

    /** Hydration: zero is dehydrated and MaxHydration is fully hydrated. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_Hydration)
    FGameplayAttributeData Hydration;
    /** Maximum hydration capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_MaxHydration)
    FGameplayAttributeData MaxHydration;

    /** Body warmth; zero is freezing, roughly 50 is neutral, and MaxWarmth is overheated. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_Warmth)
    FGameplayAttributeData Warmth;
    /** Maximum warmth gauge capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_MaxWarmth)
    FGameplayAttributeData MaxWarmth;

    /** Wetness: zero is dry and MaxWetness is fully soaked. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_Wetness)
    FGameplayAttributeData Wetness;
    /** Maximum wetness gauge capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival", ReplicatedUsing = OnRep_MaxWetness)
    FGameplayAttributeData MaxWetness;

    /** Food points lost per world second, including modifiers from active effects. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData NourishmentDecayRate;

    /** Water points lost per world second, including modifiers from active effects. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData HydrationDecayRate;

    /** Signed warmth change in points per world second on the authority. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData WarmthPerSecond;

    /** Signed moisture change in points per world second on the authority. */
    UPROPERTY(BlueprintReadOnly, Category = "Survival")
    FGameplayAttributeData WetnessPerSecond;

    /** The owning client stops its display at the same warmth as the authority. */
    UPROPERTY(ReplicatedUsing = OnRep_WarmthGoal)
    FGameplayAttributeData WarmthGoal;

    UFUNCTION()
    void OnRep_WarmthGoal(const FGameplayAttributeData &OldValue);

    UPROPERTY(Replicated)
    FMythicVitalRate HeatRate;

    UPROPERTY(Replicated)
    FMythicVitalRate MoistureRate;

    friend class UMythicAbilitySystemComponent;
    UPROPERTY(Replicated)
    FMythicVitalRate FoodRate;

    UPROPERTY(Replicated)
    FMythicVitalRate WaterRate;

    virtual void PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) override;
    virtual bool PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) override;

    virtual TConstArrayView<FMythicBoundedAttributePair> GetBoundedAttributePairs() const override;

public:
    UMythicAttributeSet_Survival();
    virtual TConstArrayView<FGameplayAttribute> GetStateAttributes() const override;

    MYTHIC_ATTRIBUTE_MUTATORS(UMythicAttributeSet_Survival, Nourishment)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, NourishmentDecayRate)
    float GetNourishment() const { return FoodRate.Read(*this, Nourishment.GetCurrentValue(), GetMaxNourishment()); }
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxNourishment)
    MYTHIC_ATTRIBUTE_MUTATORS(UMythicAttributeSet_Survival, Hydration)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, HydrationDecayRate)
    float GetHydration() const { return WaterRate.Read(*this, Hydration.GetCurrentValue(), GetMaxHydration()); }
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxHydration)
    float GetHunger() const { return GetMaxNourishment() > 0.f ? 1.f - GetNourishment() / GetMaxNourishment() : 0.f; }
    float GetThirst() const { return GetMaxHydration() > 0.f ? 1.f - GetHydration() / GetMaxHydration() : 0.f; }
    MYTHIC_ATTRIBUTE_MUTATORS(UMythicAttributeSet_Survival, Warmth)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, WarmthPerSecond)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, WetnessPerSecond)
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, WarmthGoal)
    float GetWarmth() const {
        const float Value = HeatRate.Read(*this, Warmth.GetCurrentValue(), GetMaxWarmth());
        if (HeatRate.PerSecond == 0.f) return Value;
        return HeatRate.PerSecond > 0.f ? FMath::Min(Value, GetWarmthGoal()) : FMath::Max(Value, GetWarmthGoal());
    }
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxWarmth)
    MYTHIC_ATTRIBUTE_MUTATORS(UMythicAttributeSet_Survival, Wetness)
    float GetWetness() const { return MoistureRate.Read(*this, Wetness.GetCurrentValue(), GetMaxWetness()); }
    ATTRIBUTE_ACCESSORS(UMythicAttributeSet_Survival, MaxWetness)

    UFUNCTION()
    virtual void OnRep_Nourishment(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_MaxNourishment(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_Hydration(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_MaxHydration(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_Warmth(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_MaxWarmth(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_Wetness(const FGameplayAttributeData &OldValue);
    UFUNCTION()
    virtual void OnRep_MaxWetness(const FGameplayAttributeData &OldValue);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
};
