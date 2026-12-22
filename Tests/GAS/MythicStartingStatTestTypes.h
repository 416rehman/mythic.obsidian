#pragma once

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Executions/MythicMMC_StatContribution.h"
#include "GameplayEffect.h"
#include "MythicStartingStatTestTypes.generated.h"

UCLASS(NotBlueprintable, Hidden)
class UMythicTestStrengthContribution : public UMythicMMC_StatContribution {
    GENERATED_BODY()

public:
    UMythicTestStrengthContribution() { TargetAttribute = UMythicAttributeSet_Defense::GetStrengthAttribute(); }
};

/** Strength that follows from Strength once Combat Settings has a row for it. */
UCLASS(NotBlueprintable, Hidden)
class UMythicTestStrengthLoop : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicTestStrengthLoop() {
        DurationPolicy = EGameplayEffectDurationType::Infinite;
        FCustomCalculationBasedFloat Calculation;
        Calculation.CalculationClassMagnitude = UMythicTestStrengthContribution::StaticClass();
        auto &Mod = Modifiers.AddDefaulted_GetRef();
        Mod.Attribute = UMythicAttributeSet_Defense::GetStrengthAttribute();
        Mod.ModifierOp = EGameplayModOp::MultiplyAdditive;
        Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(Calculation);
    }
};
