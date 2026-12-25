#include "Itemization/Conversion/MythicStationComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Conversion/MythicCraftingOrder.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicStationComponent)

bool UMythicStationComponent::IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &) const {
    const auto *Recipes = Living.GetWorld()->GetGameInstance()->GetSubsystem<UConversionSubsystem>();
    return Recipes && Recipes->AreRecipesReady();
}

void UMythicStationComponent::GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &, const FMythicParticipant &User,
    const FMythicShelf &, TArray<FMythicWorldActionOffer> &Offers) const {
    const auto &World = *Living.GetWorld();
    const auto Known = User.GetTraits();
    for (const UConversionRecipe *Recipe : World.GetGameInstance()->GetSubsystem<UConversionSubsystem>()->GetAllRecipes()) {
        FText Why;
        if (!Recipe || !Recipe->IsAvailableTo(Known, World, StationTags, Why)) continue;
        TArray<FMythicOfferedGoods> Goods;
        for (const auto &Product : Recipe->Products) {
            if (const auto *Definition = Product.GetDefinition()) Goods.Add({Definition, Product.Probability, Product.Quantity});
        }
        const auto &Process = Recipe->Process;
        auto &Offer = Offers.Emplace_GetRef(*OpenAction, FMythicActionEffect::Gives(Goods).Lasting(Process.Duration));
        Offer.Effect.bTakesPlace = true;
        Offer.Choice.Way = Recipe->RecipeId;
        for (const auto &Input : Recipe->Inputs) {
            Offer.Require(User, [&Input](const auto &Stack) { return !Stack.bWorn && Input.MatchesKind(*Stack.Definition, Stack.Types); },
                Input.RequiredAmount, CONTEXT_ACTION_REASON_NO_ITEM);
        }
        if (!Process.bRequiresFuel || Process.AcceptedFuels.IsEmpty()) continue;
        Offer.Require(User, [&Fuels = Process.AcceptedFuels](const auto &Stack) {
            return Fuels.ContainsByPredicate([&Stack](const auto &Fuel) { return Fuel.FuelMatch.MatchesKind(*Stack.Definition, Stack.Types); });
        }, static_cast<int32>(FMythicCraftingOrder::CountBurned(Process.Duration, Process.AcceptedFuels[0].BurnSecondsPerUnit)),
            CONTEXT_ACTION_REASON_NO_ITEM);
    }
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
