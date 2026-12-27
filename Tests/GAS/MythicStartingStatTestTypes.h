#pragma once

#include "GAS/MythicCombatComponent.h"
#include "GAS/Executions/MythicMMC_StatContribution.h"
#include "GAS/Effects/MythicEffect.h"
#include "Stats/MythicTags_Stats.h"
#include "MythicStartingStatTestTypes.generated.h"

UCLASS(NotBlueprintable, Hidden)
class UMythicTestStrengthContribution : public UMythicMMC_StatContribution {
    GENERATED_BODY()

public:
    UMythicTestStrengthContribution() { TargetAttribute = STAT_STRENGTH; }
};

/** Strength that follows from Strength once Combat Settings has a row for it. */
UCLASS(NotBlueprintable, Hidden)
class UMythicTestStrengthLoop : public UMythicEffect {
    GENERATED_BODY()

public:
    UMythicTestStrengthLoop() {
        Lifetime = EMassEffectLifetime::Infinite;
        Modifiers.Add({STAT_STRENGTH, EMassAbilityOperation::MultiplyAdditive,
            FMythicEffectAmount::CalculatedBy(UMythicTestStrengthContribution::StaticClass())});
    }
};
