#pragma once

#include "CoreMinimal.h"

class UItemDefinition;
struct FMythicConsumableRoll;

/** What using up one unit of an item does for a body, read from the item's own effects. */
struct MYTHIC_API FMythicItemBenefit {
    /** Points of health it heals in all. */
    float Health = 0.f;
    /** Points of nourishment it gives in all. */
    float Nourishment = 0.f;

    static FMythicItemBenefit Read(const UItemDefinition *Definition, TConstArrayView<FMythicConsumableRoll> Rolls = {});
};
