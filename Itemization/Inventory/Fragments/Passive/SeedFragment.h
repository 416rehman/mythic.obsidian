#pragma once

#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "SeedFragment.generated.h"

class UMythicCropDefinition;

/** Makes an item a seed that players can plant on a farm plot. */
UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API USeedFragment final : public UItemFragment {
    GENERATED_BODY()

public:
    virtual bool NeedsInstance() const override { return false; }

    /** The crop of a seed item, or null when there is no such seed. Joined players read the same definition as the server. */
    static const UMythicCropDefinition* FindCrop(FName Seed);
    static const UMythicCropDefinition* FindCrop(const UItemDefinition* Item);
    /** Every loaded item that grows into something. */
    static TArray<const UItemDefinition*> GetSeeds();

    /** What grows when a player plants this item. Planting uses up one item. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Seed")
    TObjectPtr<UMythicCropDefinition> Crop;
};
