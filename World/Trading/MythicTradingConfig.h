#pragma once

#include "CoreMinimal.h"
#include "Itemization/Vendor/MythicEconomyPricing.h"
#include "MythicTradingConfig.generated.h"

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTradingConfig {
    GENERATED_BODY()

    /** Pieces that make up one unit of a faction's reserve, above zero. Lower it so that a few sacks of food or a few swords matter to a
     * faction, or raise it so that only bulk trade does. Works for food, materials and arms, whether bought, brought, taken or gathered. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stores", meta = (ClampMin = "0.01"))
    float GoodsPerUnit = 2.0f;

    /** Coins that make up one unit of a faction's Wealth, above zero. Raise it to make factions richer in coins, so that vendors run out
     * of money later and prices move less with each sale. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stores", meta = (ClampMin = "0.01"))
    float CoinsPerUnit = 100.0f;

    /** How a faction's stores move prices at its shops and at every stall on its land. Goods Reserves says which goods follow which store. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stores")
    FMythicEconomyPricingParams ScarcityPrices;

    /** Most units of one kind that reach or leave a faction's stores per simulation step, above zero. Larger deliveries and purchases
     * are carried in or out over several steps, while shops count them at once. Raise it so that big trades arrive sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stores", meta = (ClampMin = "0.0"))
    float MaxReserveInjectionPerAxisPerTick = 2.0f;

    /** Minimum cross-settlement price DIFFERENTIAL (per axis, absolute sim-price units) before a trade-rumor
     *  chronicle beat is worth surfacing. Sim prices hover ~1.0 (Demand/Supply), so 0.4 = a real spread. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ledger", meta = (ClampMin = "0.0"))
    float RumorMinDifferential = 0.4f;

    /** Cooldown (seconds) between trade-rumor beats per axis (anti-spam on the chronicle). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ledger", meta = (ClampMin = "0.0"))
    float RumorCooldownSeconds = 600.0f;


    /** Units in store at or below which a faction counts as short of food, materials or arms, and asks for a delivery. A famine begins at Famine Food Threshold, so keep this above it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shortages")
    float DeficitReserveThreshold = 5.0f;

    /** Units in store above which a shortage or a famine is over, so that the next one is reported again. Keep it above Deficit Reserve Threshold, or a store that hovers there reports one shortage after another. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shortages")
    float DeficitRearmThreshold = 10.0f;

    /** World seconds between the times residents shop at players' stalls. Shorter gaps sell goods sooner. Works with Stall Base Sale Chance Per Drain. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stall", meta = (ClampMin = "5.0"))
    float StallDrainIntervalSeconds = 300.0f;

    /** Chance from 0 to 1 that residents buy one unit of a stack each time they shop, when the owner asks exactly what it is worth. A bargain raises the chance to at most double, and a higher price lowers it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stall", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StallBaseSaleChancePerDrain = 0.25f;

    /** The price at which residents stop buying, as a multiple of what goods are worth, above one. Raise it to let owners ask more and still sell. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stall", meta = (ClampMin = "1.01"))
    float StallPriceCeilingRatio = 2.0f;

    /** Most shopping rounds a stall catches up on at once, from zero, as after a long sleep. Raise it to sell more over long gaps, at the cost of a longer pause for the server. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stall", meta = (ClampMin = "0"))
    int32 StallMaxAccruedDrains = 48;


    /** Cargo value in coins that tempts raiders the most. Raise it to let players haul more before ambushes become likely. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Risk", meta = (ClampMin = "1.0"))
    float RaidTemptationValue = 2000.0f;

    /** Lowest danger tier, from 0 for safe to 4 for extreme, where raiders look at cargo at all. Raise it to keep more roads quiet. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Risk", meta = (ClampMin = "0", ClampMax = "4"))
    int32 RaidMinDangerTier = 2;

    /** Centimeters from a raid within which a player's cargo tempts it, from zero. Raise it to draw raiders to goods from farther away. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Risk", meta = (ClampMin = "0", Units = "cm"))
    float RaidReach = 30000.0f;

    /** Significance of the contraband-sale action submitted to the crime-witness pipeline (trespass is 0.3; kills
     *  are 1.0 — smuggling sits between: seen fencing stolen goods is worse than wandering in). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Risk", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ContrabandCrimeSignificance = 0.4f;
};
