#pragma once

#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"

class FMythicParticipant;
class UItemDefinition;
class UMythicContextActionDefinition;
class UWorld;
struct FMythicOfferedGoods;
struct FMythicVendorTerms;
struct FMythicTradePlan;
struct FMythicWorldActionOffer;

/** What a customer brings to the price. The default is a stranger who cannot haggle. */
struct FMythicPatron {
    /** From what the vendor's faction thinks of the customer. */
    float BuyMultiplier = 1.f;
    float SellMultiplier = 1.f;
    int32 TradingLevel = 0;

    static FMythicPatron Of(const FMythicStandingWord &Word, int32 TradingLevel) { return {Word.BuyMultiplier, Word.SellMultiplier, TradingLevel}; }
};

/** What a vendor charges and pays, whether or not anybody is trading at the stall. The terms have to outlive it. */
class MYTHIC_API FMythicVendorPricing {
public:
    FMythicVendorPricing(const UWorld &InWorld, const FMythicVendorTerms &InTerms, FMythicFactionId InFaction, const FMythicResourceStock &InScarcity)
        : World(InWorld), Terms(InTerms), Faction(InFaction), Scarcity(InScarcity) {}

    /** SERVER: how far empty or full stores of the supplier move the price of each kind of goods. One for all without a supplier. */
    static FMythicResourceStock FindScarcity(const UWorld &World, FMythicFactionId Supplier);

    /** SERVER: how this vendor sees a player or an NPC. */
    FMythicPatron FindPatron(const FMythicParticipant &User) const;
    /** The coin this vendor takes and pays with. */
    UItemDefinition *FindCoin() const;
    static int32 CountCoins(const FMythicParticipant &User, const UItemDefinition &Coin);

    /** Multiples of an item's Value. */
    float FindBuyMultiplier(const FMythicPatron &Patron, const UItemDefinition *Goods) const;
    /** RecentlySold is how many units of this type the vendor still has to get rid of. */
    float FindSellRate(const FMythicPatron &Patron, const UItemDefinition *Goods, float RecentlySold) const;
    bool IsContraband(const UItemDefinition &Goods) const;
    FMythicTradePlan PlanSale(const FMythicPatron &Patron, const UItemDefinition &Goods, int32 Quantity,
        int32 Available, int32 Purse, float RecentlySold) const;
    /** An honest vendor recognizes goods taken from their own side. */
    bool KnowsAsStolen(const FGameplayTag &StolenFrom) const;

    /** SERVER: adds everything that User could buy from the shelf, sell or have mended. */
    void Offer(const FMythicParticipant &User, UMythicContextActionDefinition &Action, TConstArrayView<FMythicOfferedGoods> Shelf,
        TArray<FMythicWorldActionOffer> &Offers) const;

private:
    float GetScarcity(const UItemDefinition *Goods) const;

    const UWorld &World;
    const FMythicVendorTerms &Terms;
    FMythicFactionId Faction;
    FMythicResourceStock Scarcity;
};
