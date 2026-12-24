#pragma once

#include "GameplayTagContainer.h"
#include "Itemization/Vendor/MythicEconomyPricing.h"
#include "MythicVendorTerms.generated.h"

class UItemDefinition;
class UProficiencyDefinition;

/** How a player's standing with the vendor's faction changes prices. One leaves the price alone. */
USTRUCT(BlueprintType)
struct FVendorReputationPricing {
    GENERATED_BODY()

    /** Multiplies what a player the faction hates pays, from zero. Raise it above one for a surcharge. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.0"))
    float HostileBuyMultiplier = 1.0f;

    /** Multiplies what a player the faction does not know pays, from zero. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.0"))
    float NeutralBuyMultiplier = 1.0f;

    /** Multiplies what a friend of the faction pays, from zero. Lower it below one for a discount. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.0"))
    float FriendlyBuyMultiplier = 1.0f;

    /** Multiplies what the vendor pays a player the faction hates, from zero. Lower it to pay them less. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.0"))
    float HostileSellMultiplier = 1.0f;

    /** Multiplies what the vendor pays a player the faction does not know, from zero. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.0"))
    float NeutralSellMultiplier = 1.0f;

    /** Multiplies what the vendor pays a friend of the faction, from zero. Raise it to pay them more, up to the item's full value. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Standing", meta = (ClampMin = "0.0"))
    float FriendlySellMultiplier = 1.0f;
};

/** What a vendor charges, pays and accepts. */
USTRUCT(BlueprintType)
struct FMythicVendorTerms {
    GENERATED_BODY()

    /** Multiplies an item's Value into the price players pay, from zero. Raise it for a dearer shop. It never falls below what the vendor pays for the same item. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.0"))
    float BuyPriceMultiplier = 1.25f;

    /** Share of an item's Value the vendor pays a player, from 0 to 1. Raise it to make selling here worth more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SellRate = 0.4f;

    /** The coin this vendor pays with. Leave it empty to use the coin in the project's loot settings. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices")
    TObjectPtr<UItemDefinition> CurrencyItemDefinition = nullptr;

    /** How standing with the keeper's faction moves both prices. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices")
    FVendorReputationPricing ReputationPricing;

    /** Share taken off the price for each Trading level, from zero. At 0.005, level 10 pays 5% less. The discount stops at half the price. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.0"))
    float HagglingBuyDiscountPerLevel = 0.0f;

    /** Share added to what the vendor pays for each Trading level, from zero. The bonus stops at half as much again, and never passes the item's full value. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.0"))
    float HagglingSellBonusPerLevel = 0.0f;

    /** How the reserves of the keeper's faction move prices. An Elasticity of zero turns this off. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
    FMythicEconomyPricingParams EconomyParams;

    /** Which faction reserve each item type follows. An item type that is missing keeps its price through famine and plenty. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, NotReplicated, Category = "Economy")
    TMap<FGameplayTag, EMythicResourceType> ItemAxisMap;

    /** How fast the vendor pays less for an item type as players sell more of it, per unit, from zero. At 0.02, selling 35 units roughly halves the price. Zero turns this off. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float SellPressurePerUnit = 0.0f;

    /** The lowest share of an item's Value that a flood of sales can push the price to, from 0 to 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SellPressureFloorMult = 0.1f;

    /** World seconds until half of that pressure is gone. Raise it to keep a flooded shop cheap for longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "1.0", Units = "s"))
    float SellPressureHalfLifeSeconds = 120.0f;

    /** Put what players sell on the shelf for others to buy. Clear it to make sold goods disappear. The player is paid either way. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Services")
    bool bAbsorbSoldItems = true;

    /** Lets this vendor mend worn gear for coin. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Services")
    bool bCanRepair = false;

    /** Share of an item's Value that mending it from broken to whole costs, from zero. A half-worn item costs half of that. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Services", meta = (ClampMin = "0.0", EditCondition = "bCanRepair"))
    float RepairCostFraction = 0.5f;

    /** Multiplies the price a player was paid into the price of buying the same item back, from one. Raise it to charge for changing their mind. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Services", meta = (ClampMin = "1.0"))
    float BuybackPriceMultiplier = 1.0f;

    /** How many sold items players can buy back, from one. The oldest goes first. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Services", meta = (ClampMin = "1"))
    int32 BuybackCapacity = 12;

    /** Lets players hand over goods for trade contracts here. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Services")
    bool bAcceptsDeliveries = false;

    /** The proficiency that trading here trains. Leave it empty to give no experience. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Experience")
    TObjectPtr<UProficiencyDefinition> TradingProficiency = nullptr;

    /** Experience for each coin that changes hands, from zero. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Experience", meta = (ClampMin = "0.0"))
    float TradingXpPerCoin = 0.0f;

    /** Trading level from which this vendor teaches nothing more. Zero never stops. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Experience", meta = (ClampMin = "0"))
    int32 TradingXpNoGainAtOrAboveLevel = 0;

    /** Item types an honest vendor refuses to buy, including every type below them. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Contraband")
    FGameplayTagContainer BannedItemTags;

    /** Makes this vendor a fence, who buys banned goods. The sale is a crime that witnesses can report. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Contraband")
    bool bBlackMarket = false;

    /** Multiplies what a fence pays for banned goods, from one. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Contraband", meta = (ClampMin = "1.0", EditCondition = "bBlackMarket"))
    float ContrabandPremium = 1.25f;
};
