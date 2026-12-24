#include "Itemization/Conversion/MythicStationComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicStationComponent)

bool UMythicStationComponent::IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &) const {
    const auto *Recipes = Living.GetWorld()->GetGameInstance()->GetSubsystem<UConversionSubsystem>();
    return Recipes && Recipes->AreRecipesReady();
}

UMythicContainerInventory *UMythicStationComponent::MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &,
    const FMythicEntityId &) const {
    auto *Station = NewObject<UMythicStationInventory>(&Host);
    Station->Equip(StationTags, StationLevel, MaxOrders);
    return Station;
}

#if WITH_EDITOR
void UMythicStationComponent::FindProblems(TArray<FText> &Problems) const {
    Super::FindProblems(Problems);
    if (StationTags.IsEmpty()) {
        Problems.Add(NSLOCTEXT("MythicStation", "Tags", "Add at least one Station Tag. Without one, the station offers only the recipes that need no station."));
    }
}
#endif
