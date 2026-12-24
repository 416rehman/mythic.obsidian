#pragma once

#include "Containers/Array.h"

class AMythicPlayerController;
class UConversionRecipe;
class UMythicItemInstance;
struct FConversionIngredient;

/** What some pieces of a recipe need, and which stacks in a pack cover it. The server and the window both plan with it. */
struct MYTHIC_API FMythicCraftingOrder {
    /** Stands for the fuel where an index names an ingredient. */
    static constexpr int32 Fuel = INDEX_NONE;

    struct FNeed {
        const FConversionIngredient *What = nullptr;
        int64 Need = 0;
        /** What the pack holds for it, beyond what the other ingredients take. */
        int64 Have = 0;
    };

    struct FTake {
        UMythicItemInstance *Item = nullptr;
        int32 Count = 0;
        int32 Ingredient = Fuel;
    };

    FMythicCraftingOrder(const UConversionRecipe &Recipe, TConstArrayView<UMythicItemInstance *> Pack, int32 Pieces);

    bool IsCovered() const;

    /** One row for each ingredient, then one for the fuel if the recipe burns any. */
    TArray<FNeed, TInlineAllocator<8>> Needs;
    TArray<FTake, TInlineAllocator<8>> Takes;
    /** Seconds of work one unit of the chosen fuel lasts, or zero without fuel. */
    float BurnSeconds = 0.f;

    /** The stacks a player can spend. */
    static TArray<UMythicItemInstance *> FindStacks(const AMythicPlayerController &Player);
    /** The most pieces the pack covers. */
    static int32 CountAffordable(const UConversionRecipe &Recipe, TConstArrayView<UMythicItemInstance *> Pack);
    /** Units of fuel burned after some seconds of work. */
    static int64 CountBurned(double Seconds, float BurnSeconds);
};
