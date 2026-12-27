
#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"
#include "MythicContainerStock.generated.h"

class UMythicInventoryComponent;
class UMythicLootTable;

/** What a container starts with and when more arrives. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicStockRules {
    GENERATED_BODY()

    /** Tables drawn each time goods arrive. Rows with a 100% override fill the table's limit first, in order. Leave empty for a container only players fill. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock")
    TArray<TObjectPtr<UMythicLootTable>> Tables;

    /** Level the items roll at, from one. Raise it for richer places. Whoever opens the container makes no difference. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock", meta = (ClampMin = "1"))
    int32 ItemLevel = 1;

    /** Chance from 0 to 1 for a table row that sets no chance of its own. Raise it to fill the container more often. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DefaultRowChance = 0.5f;

    /** World seconds before more goods arrive. Raise it to make robbing a town slower to repeat. Zero stocks the container once and never again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock", meta = (ClampMin = "0.0", Units = "s"))
    float RestockSeconds = 0.f;

    /** Wait until somebody has emptied the container. Clear it to top up each selected item to its rolled quantity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock")
    bool bOnlyWhenEmpty = true;

    /** World time when goods arrive after a visit that ends now, or zero for never. Due is the time already set. */
    double GetNextDelivery(double Now, double Due, bool bEmpty) const;
};

namespace MythicContainerStock {
    struct FStockEntry {
        float OverrideDropChance = 0.0f;

        int32 StackMin = 1;
        int32 StackMax = 1;

        bool bStackable = false;
    };

    struct FStockRoll {
        int32 EntryIndex = INDEX_NONE;
        int32 Quantity = 1;
    };

    MYTHIC_API void RollStock(TConstArrayView<FStockEntry> Entries, float TableDropChance, int32 MaxItems,
                              float DefaultChance, FRandomStream &Stream, TArray<FStockRoll> &OutRolls);

    /** The same for the rows of a loot table. */
    MYTHIC_API void RollTable(const UMythicLootTable &Table, float DefaultChance, FRandomStream &Stream, TArray<FStockRoll> &OutRolls);

    /** SERVER: rolls the tables into the container and returns the stacks added. One place and moment always rolls the same goods.
     * CountLeft says how many more pieces of an item its owner can put out. */
    MYTHIC_API int32 Fill(UMythicInventoryComponent &Container, const FMythicStockRules &Rules, uint32 Place, double WorldTime,
        TFunctionRef<int32(const UItemDefinition &)> CountLeft);
}
