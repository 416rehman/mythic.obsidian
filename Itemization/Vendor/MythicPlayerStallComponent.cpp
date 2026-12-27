#include "Itemization/Vendor/MythicPlayerStallComponent.h"

#include "GameFramework/Actor.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Vendor/MythicVendorPricing.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPlayerStallComponent)

#define LOCTEXT_NAMESPACE "MythicPlayerStall"

bool UMythicPlayerStallComponent::IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const {
    return Living.GetPlacedProps()->Find(Id) != nullptr;
}

FMythicVendorTerms UMythicPlayerStallComponent::MakeTerms(float AskingPrice) const {
    FMythicVendorTerms Terms;
    Terms.BuyPriceMultiplier = AskingPrice;
    Terms.SellRate = 0.f;
    return Terms;
}

void UMythicPlayerStallComponent::GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id,
    const FMythicParticipant &User, const FMythicShelf &Shelf, TArray<FMythicWorldActionOffer> &Offers) const {
    if (Living.GetPlacedProps()->Find(Id)->Owner == User.GetId()) return;
    const auto Terms = MakeTerms(Shelf.AskingPrice);
    const auto &World = *Living.GetWorld();
    // The keeper sets the price, whatever the town is short of.
    FMythicVendorPricing(World, Terms, MythicCurrency::ResolveLocationFaction(&World, Living.GetSites()->Find(Id)->Anchor),
        FMythicVendorPricing::FindScarcity(World, {})).Offer(User, *OpenAction, Shelf.Goods, Offers);
}

UMythicContainerInventory *UMythicPlayerStallComponent::MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living,
    const FMythicEntityId &Id) const {
    auto *Goods = NewObject<UMythicPlayerStallInventory>(&Host);
    Goods->Staff(MakeTerms(FMythicShelf().AskingPrice), Living.GetPlacedProps()->Find(Id)->Owner,
        MythicCurrency::ResolveLocationFaction(Living.GetWorld(), Living.GetSites()->Find(Id)->Anchor));
    Goods->SetPriceRange(Prices);
    return Goods;
}

#if WITH_EDITOR
void UMythicPlayerStallComponent::FindProblems(TArray<FText> &Problems) const {
    Super::FindProblems(Problems);
    if (Prices.Lowest <= 0.f || Prices.Highest < Prices.Lowest || Prices.Step <= 0.f) {
        Problems.Add(LOCTEXT("Prices", "Set Prices so that Lowest and Step are above zero and Highest is at least Lowest. Otherwise the owner cannot set a price."));
    }
    if (Slots) {
        for (const auto &[Tag, Group] : Slots->SlotGroups) {
            if (Group.bCanPlayerTake && Group.bCanPlayerPut) continue;
            Problems.Add(FText::Format(LOCTEXT("Slots", "Tick Can Player Take and Can Player Put for every group in {0}, or choose other Slots. Otherwise the owner cannot stock the stall."),
                FText::FromString(Slots->GetName())));
            break;
        }
    }
    if (GetOwner() && !GetOwner()->IsTemplate()) {
        Problems.Add(LOCTEXT("InLevel", "Remove this stall from the level. It has no owner here, so it never opens. Use a prop with Mythic Vendor instead."));
    }
}
#endif

#undef LOCTEXT_NAMESPACE
