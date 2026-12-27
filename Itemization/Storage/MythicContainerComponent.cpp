#include "Itemization/Storage/MythicContainerComponent.h"

#include "GameFramework/Actor.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicContainerComponent)

#define LOCTEXT_NAMESPACE "MythicStorage"

UObject *UMythicContainerComponent::FindProvider(const UMythicLivingWorldSubsystem &Living) const {
    return Living.GetStorage();
}

FText UMythicContainerComponent::GetPlaceName(const UMythicLivingWorldSubsystem &, const FMythicEntityId &) const {
    const auto *Cover = Identity.LoadSynchronous();
    return Cover ? Cover->PublicDisplayName : FText::GetEmpty();
}

FMythicStockRules UMythicContainerComponent::GetStock(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const {
    auto Rules = Stock;
    if (auto *Extra = FindExtraStock(Living, Id)) Rules.Tables.Insert(Extra, 0);
    return Rules;
}

UMythicContainerInventory *UMythicContainerComponent::MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &,
    const FMythicEntityId &) const {
    return NewObject<UMythicContainerInventory>(&Host);
}

#if WITH_EDITOR
void UMythicContainerComponent::FindProblems(TArray<FText> &Problems) const {
    Super::FindProblems(Problems);
    if (!OpenAction) {
        Problems.Add(LOCTEXT("OpenAction", "Choose an Open Action. Without one, players get no prompt."));
    } else if (Reach < OpenAction->MaximumRangeCentimeters) {
        Problems.Add(FText::Format(LOCTEXT("Reach", "Raise Reach to at least {0}, the range of its Open Action. Otherwise the window closes as it opens."),
            OpenAction->MaximumRangeCentimeters));
    }
    if (!Slots) Problems.Add(LOCTEXT("Slots", "Choose Slots. Without them, the container holds nothing."));
    if (Stock.Tables.Contains(nullptr)) {
        Problems.Add(LOCTEXT("Table", "Choose a loot table for every row of Stock > Tables, or remove the empty row."));
    }
}
#endif

#undef LOCTEXT_NAMESPACE
