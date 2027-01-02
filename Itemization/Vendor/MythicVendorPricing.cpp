#include "Itemization/Vendor/MythicVendorPricing.h"

#include "Engine/World.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicCurrency.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Trading/MythicTags_Trading.h"

FMythicPatron FMythicVendorPricing::FindPatron(const FMythicParticipant &User) const {
    return FMythicPatron::Of(User.GetWord(Faction), User.GetLevel(Terms.TradingProficiency));
}

UItemDefinition *FMythicVendorPricing::FindCoin() const {
    return Terms.CurrencyItemDefinition ? Terms.CurrencyItemDefinition.Get() : GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
}

int32 FMythicVendorPricing::CountCoins(const FMythicParticipant &User, const UItemDefinition &Coin) {
    int32 Coins = 0;
    User.VisitCarried([&](const FMythicCarriedStack &Stack) {
        if (Stack.Definition == &Coin) Coins += Stack.Quantity;
        return true;
    });
    return Coins;
}

FMythicResourceStock FMythicVendorPricing::FindScarcity(const UWorld &World, FMythicFactionId Supplier) {
    FMythicResourceStock Scarcity{1.f, 1.f, 1.f, 1.f};
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Factions = Living ? Living->GetFactionDatabase() : nullptr;
    if (!Factions || !Factions->HasEconomy(Supplier)) return Scarcity;
    const auto Stores = Living->GetStores(Supplier);
    for (const auto Resource : MythicResources::All) {
        // Whole percents, so that a crumb eaten does not send new prices to everybody at the stall.
        Scarcity.GetResourceMutable(Resource) = FMath::GridSnap(FMythicEconomyPricing::ComputeScarcityMultiplier(
            Stores.GetResource(Resource), UMythicWorldSimulationSettings::Get().Trading.ScarcityPrices), .01f);
    }
    return Scarcity;
}

float FMythicVendorPricing::GetScarcity(const UItemDefinition *Goods) const {
    const auto Resource = Goods ? UMythicWorldSimulationSettings::Get().FindReserve(*Goods) : TOptional<EMythicResourceType>();
    return Resource ? Scarcity.GetResource(*Resource) : 1.f;
}

float FMythicVendorPricing::FindBuyMultiplier(const FMythicPatron &Patron, const UItemDefinition *Goods) const {
    const float Multiplier = Terms.BuyPriceMultiplier * Patron.BuyMultiplier * GetScarcity(Goods)
        * UMythicVendorInventory::ComputeHagglingBuyMultiplier(Patron.TradingLevel, Terms.HagglingBuyDiscountPerLevel);
    return UMythicVendorInventory::EnforceBuyAboveSellRate(Multiplier, FindSellRate(Patron, Goods, 0.f));
}

float FMythicVendorPricing::FindSellRate(const FMythicPatron &Patron, const UItemDefinition *Goods, float RecentlySold) const {
    const float Rate = Terms.SellRate * Patron.SellMultiplier * GetScarcity(Goods)
        * UMythicVendorInventory::ComputeHagglingSellMultiplier(Patron.TradingLevel, Terms.HagglingSellBonusPerLevel);
    return FMythicEconomyPricing::ApplyLocalSellPressure(Rate, RecentlySold, Terms.SellPressurePerUnit, Terms.SellPressureFloorMult);
}

bool FMythicVendorPricing::IsContraband(const UItemDefinition &Goods) const {
    return !Terms.BannedItemTags.IsEmpty() && Goods.ItemType.MatchesAny(Terms.BannedItemTags);
}

FMythicTradePlan FMythicVendorPricing::PlanSale(const FMythicPatron &Patron, const UItemDefinition &Goods, int32 Quantity,
    int32 Available, int32 Purse, float RecentlySold) const {
    const bool bBanned = IsContraband(Goods);
    return MythicTrade::PlanSell(Quantity, Available, Goods.Value, FindSellRate(Patron, &Goods, RecentlySold), FindCoin() != nullptr,
        !bBanned || Terms.bBlackMarket, Goods.ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY), Purse,
        bBanned ? Terms.ContrabandPremium : 1.f);
}

bool FMythicVendorPricing::KnowsAsStolen(const FGameplayTag &StolenFrom) const {
    if (!Faction.IsValid() || !StolenFrom.IsValid() || Terms.bBlackMarket) return false;
    if (World.GetNetMode() == NM_Client) {
        const auto *View = AMythicLivingWorldReplicator::ForWorld(&World);
        const auto *Side = View ? View->GetFactionProxy(Faction) : nullptr;
        return Side && Side->FactionTag == StolenFrom;
    }
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Factions = Living ? Living->GetFactionDatabase() : nullptr;
    return Factions && Factions->FindTag(Faction) == StolenFrom;
}

void FMythicVendorPricing::Offer(const FMythicParticipant &User, UMythicContextActionDefinition &Action,
    TConstArrayView<FMythicOfferedGoods> Shelf, TArray<FMythicWorldActionOffer> &Offers) const {
    const auto *Coin = FindCoin();
    if (!Coin) return;
    const auto Patron = FindPatron(User);
    const auto Charge = [&](FMythicWorldActionOffer &Offer, int32 Price) {
        Offer.Effect.For(Price);
        Offer.Require(User, [Coin](const FMythicCarriedStack &Stack) { return Stack.Definition == Coin; }, Price, CONTEXT_ACTION_REASON_NO_ITEM);
    };
    const auto IsCoins = [](const UItemDefinition &Goods) { return Goods.ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY); };
    for (const auto &Goods : Shelf) {
        const int32 Price = IsCoins(*Goods.Definition) ? 0
            : MythicCurrency::ComputeBuyPrice(Goods.Definition->Value, 1, FindBuyMultiplier(Patron, Goods.Definition));
        if (Price <= 0) continue;
        auto &Buy = Offers.Emplace_GetRef(Action, FMythicActionEffect::Gives(MakeConstArrayView(&Goods, 1)));
        Buy.Effect.bStored = true;
        Buy.Choice = {TAG_TRADING_CHOICE_BUY, Goods.Definition->GetFName()};
        Charge(Buy, Price);
    }

    TMap<const UItemDefinition *, int32> Spare;
    User.VisitCarried([&](const FMythicCarriedStack &Stack) {
        const auto &Goods = *Stack.Definition;
        const bool bRefused = (!Terms.bBlackMarket && IsContraband(Goods)) || KnowsAsStolen(Stack.StolenFrom);
        if (!Stack.bWorn && !IsCoins(Goods) && !bRefused) Spare.FindOrAdd(&Goods) += Stack.Quantity;
        const int32 Worn = Stack.MaxCondition - Stack.Condition;
        if (!Terms.bCanRepair || Worn <= 0) return true;
        const int32 Cost = MythicCurrency::ComputeRepairCost(Stack.Condition, Stack.MaxCondition, Goods.Value, Terms.RepairCostFraction);
        auto &Repair = Offers.Emplace_GetRef(Action, FMythicActionEffect::MendsGear(FMath::DivideAndRoundUp(Goods.Value * Worn, Stack.MaxCondition)));
        Repair.Effect.Goods.Add({&Goods});
        Repair.Choice = {TAG_TRADING_CHOICE_REPAIR, Goods.GetFName()};
        Charge(Repair, Cost);
        return true;
    });
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const int32 Purse = Living ? MythicStores::FindPurse(*Living, Faction, User.GetId()) : MAX_int32;
    for (const auto &[Goods, Count] : Spare) {
        const auto Sale = PlanSale(Patron, *Goods, Count, Count, Purse, 0.f);
        if (Sale.Quantity <= 0) continue;
        auto &Sell = Offers.Emplace_GetRef(Action, FMythicActionEffect::Gives(Coin, Sale.TotalPrice));
        Sell.Effect.bStored = true;
        Sell.Choice = {TAG_TRADING_CHOICE_SELL, Goods->GetFName()};
        Sell.Require(User, [Goods, Pricing = *this](const FMythicCarriedStack &Stack) {
            return Stack.Definition == Goods && !Stack.bWorn && !Pricing.KnowsAsStolen(Stack.StolenFrom);
        }, Sale.Quantity,
            CONTEXT_ACTION_REASON_NO_ITEM);
    }
}
