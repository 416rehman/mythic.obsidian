#pragma once

#include "AttributeSet.h"
#include "MassAbilities/ModifierPlan.h"
#include "Templates/SubclassOf.h"

class UGameplayEffect;

/** One modifier that keeps a stat in step with others, such as Max Health with Strength. */
struct FMythicDerivedStat {
    const UGameplayEffect *Effect;
    int32 Modifier;
    /** Index of the stat it changes. The calculation reads the same list. */
    int32 Slot;
    UE::MassAbilities::EModifierOp Op;
    UE::MassAbilities::FModifierCalculation Calculation;
};

/** What a list of default effects gives a player or an NPC kind. */
struct MYTHIC_API FMythicStartingStats {
    TMap<FGameplayAttribute, float> Bases;
    TArray<FMythicDerivedStat> Derived;

    /** Read the effects in order and add the stats they use to Keys. Each error names the effect and modifier to fix. */
    void Read(TConstArrayView<TSubclassOf<UGameplayEffect>> Effects, TArray<FGameplayAttribute> &Keys, TArray<FText> &Errors);
};
