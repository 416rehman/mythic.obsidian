#pragma once

#include "CoreMinimal.h"
#include "MythicTradingConfig.generated.h"

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTradingConfig {
    GENERATED_BODY()


    /** Max ABSOLUTE Reserve delta applied per (faction, axis) per SIM TICK from the player queue (deliveries, stall
     *  sales). The over-clamp remainder carries to later ticks — a burst of deliveries trickles in at this ceiling.
     *  Sized against the sim's MaxReserve=100 band: 5.0 ⇒ a famine (Food < −50) needs sustained deliveries over many
     *  ticks to clear, never one truck. Non-positive ⇒ nothing injects (deltas pool until raised). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "P9 Injection", meta = (ClampMin = "0.0"))
    float MaxReserveInjectionPerAxisPerTick = 5.0f;

    /** Reserve units injected per delivered GOODS unit (vendor deliveries). 1 unit of grain = 1.0 Reserves.Food
     *  before the per-tick clamp meters it in. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "P9 Injection", meta = (ClampMin = "0.0"))
    float DeliveryUnitsToReservePerUnit = 1.0f;

    /** How much the reserve of the faction that holds the land grows for each unit residents buy at a player's stall, from zero. Raise it to let one stall feed a town, or set zero to keep sales out of the economy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "P9 Injection", meta = (ClampMin = "0.0"))
    float StallUnitsToReservePerUnit = 1.0f;


    /** Half-life (seconds) of a stale (fog-of-war) ledger entry's confidence: staleness = 1 − 0.5^(age/halflife).
     *  Stale prices are additionally quantized into coarser bands as they age (rumors get vague, never wrong-signed). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ledger", meta = (ClampMin = "1.0"))
    float LedgerStalenessHalfLifeSeconds = 600.0f;

    /** How often (seconds) the world-shared RUMOR snapshot of each settlement's prices refreshes. Fog-of-war readers
     *  see this lagged snapshot; live readers (POI-unlocked or non-hostile standing) see the current commit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ledger", meta = (ClampMin = "1.0"))
    float RumorSnapshotRefreshSeconds = 300.0f;

    /** Minimum cross-settlement price DIFFERENTIAL (per axis, absolute sim-price units) before a trade-rumor
     *  chronicle beat is worth surfacing. Sim prices hover ~1.0 (Demand/Supply), so 0.4 = a real spread. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ledger", meta = (ClampMin = "0.0"))
    float RumorMinDifferential = 0.4f;

    /** Cooldown (seconds) between trade-rumor beats per axis (anti-spam on the chronicle). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ledger", meta = (ClampMin = "0.0"))
    float RumorCooldownSeconds = 600.0f;


    /** A faction axis Reserve at/below this emits an edge-triggered Trade.Deficit.<Axis> world event (the delivery
     *  contract trigger for Materials/Arms; Food keeps the sim's own famine beat at −50). Latched per (faction, axis). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Contracts")
    float DeficitReserveThreshold = -25.0f;

    /** The deficit latch re-arms once the axis Reserve recovers ABOVE this (hysteresis so a reserve oscillating at
     *  the threshold doesn't strobe beats). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Contracts")
    float DeficitRearmThreshold = 0.0f;

    /** How long (seconds) a posted delivery-contract offer stays open on the board before it is retired. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Contracts", meta = (ClampMin = "1.0"))
    float ContractOfferLifetimeSeconds = 900.0f;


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
