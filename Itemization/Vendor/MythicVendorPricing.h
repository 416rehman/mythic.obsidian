#pragma once

#include "Player/MythicFactionStandingComponent.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class FMythicParticipant;
class UItemDefinition;
class UMythicContextActionDefinition;
class UWorld;
struct FMythicOfferedGoods;
struct FMythicVendorTerms;
struct FMythicWorldActionOffer;

/** What a customer brings to the price. The default is a stranger who cannot haggle. */
struct FMythicPatron {
    EMythicStandingTier Tier = EMythicStandingTier::Neutral;
    int32 TradingLevel = 0;
};

/** What a vendor charges and pays, whether or not anybody is trading at the stall. The terms have to outlive it. */
class MYTHIC_API FMythicVendorPricing {
public:
    FMythicVendorPricing(const UWorld &InWorld, const FMythicVendorTerms &InTerms, FMythicFactionId InFaction)
        : World(InWorld), Terms(InTerms), Faction(InFaction) {}

    /** SERVER: how this vendor sees a player or an NPC. */
    FMythicPatron FindPatron(const FMythicParticipant &User) const;
    /** The coin this vendor takes and pays with. */
    UItemDefinition *FindCoin() const;
    static int32 CountCoins(const FMythicParticipant &User, const UItemDefinition &Coin);

    /** Multiples of an item's Value. A client sees no scarcity. */
    float FindBuyMultiplier(const FMythicPatron &Patron, const UItemDefinition *Goods) const;
    /** RecentlySold is how many units of this type the vendor still has to get rid of. */
    float FindSellRate(const FMythicPatron &Patron, const UItemDefinition *Goods, float RecentlySold) const;
    float FindScarcity(const UItemDefinition *Goods) const;
    bool IsContraband(const UItemDefinition &Goods) const;

    /** SERVER: adds everything that User could buy from the shelf, sell or have mended. */
    void Offer(const FMythicParticipant &User, UMythicContextActionDefinition &Action, TConstArrayView<FMythicOfferedGoods> Shelf,
        TArray<FMythicWorldActionOffer> &Offers) const;

private:
    const UWorld &World;
    const FMythicVendorTerms &Terms;
    FMythicFactionId Faction;
};
