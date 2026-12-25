#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"

#include "Itemization/Inventory/ItemDefinition.h"
#include "World/Farming/MythicCropDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SeedFragment)

const UMythicCropDefinition* USeedFragment::FindCrop(FName Seed) {
    return Seed.IsNone() ? nullptr : FindCrop(UItemDefinition::FindLoaded(Seed));
}

const UMythicCropDefinition* USeedFragment::FindCrop(UItemDefinition* Item) {
    const auto* Part = Item ? UItemDefinition::GetFragment<USeedFragment>(Item) : nullptr;
    return Part ? Part->Crop.Get() : nullptr;
}
