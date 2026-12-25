#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"

#include "Itemization/Inventory/ItemDefinition.h"
#include "System/MythicAssetManager.h"
#include "World/Farming/MythicCropDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SeedFragment)

const UMythicCropDefinition* USeedFragment::FindCrop(FName Seed) {
    return Seed.IsNone() ? nullptr : FindCrop(UItemDefinition::FindLoaded(Seed));
}

TArray<const UItemDefinition*> USeedFragment::GetSeeds() {
    TArray<UObject*> Loaded;
    UMythicAssetManager::Get().GetPrimaryAssetObjectList(UMythicAssetManager::ItemDefinitionType, Loaded);
    TArray<const UItemDefinition*> Seeds;
    for (const auto* Object : Loaded) {
        const auto* Item = Cast<UItemDefinition>(Object);
        if (FindCrop(Item)) Seeds.Add(Item);
    }
    return Seeds;
}

const UMythicCropDefinition* USeedFragment::FindCrop(const UItemDefinition* Item) {
    const auto* Part = Item ? UItemDefinition::GetFragment<USeedFragment>(Item) : nullptr;
    return Part ? Part->Crop.Get() : nullptr;
}
