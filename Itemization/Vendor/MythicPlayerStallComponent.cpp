#include "Itemization/Vendor/MythicPlayerStallComponent.h"

#include "GameFramework/Actor.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPlayerStallComponent)

#define LOCTEXT_NAMESPACE "MythicPlayerStall"

bool UMythicPlayerStallComponent::IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const {
    return Living.GetPlacedProps()->Find(Id) != nullptr;
}

UMythicContainerInventory *UMythicPlayerStallComponent::MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living,
    const FMythicEntityId &Id) const {
    FMythicVendorTerms Terms;
    Terms.BuyPriceMultiplier = 1.f;
    Terms.SellRate = 0.f;
    Terms.EconomyParams = EconomyParams;
    Terms.ItemAxisMap = ItemAxisMap;
    auto *Goods = NewObject<UMythicPlayerStallInventory>(&Host);
    Goods->Staff(Terms, Living.GetPlacedProps()->Find(Id)->Owner,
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
