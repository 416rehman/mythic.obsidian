#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "GameplayTagContainer.h"
#include "World/Death/MythicDeathStakeTypes.h"
#include "World/Fishing/MythicFishingMinigameRules.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "World/Hunting/MythicSkinningRules.h"
#include "MythicLootSettings.generated.h"

class AMythicPlayerGravestone;
class AMythicWorldItem;
class UInventoryProfile;
class UItemDefinition;
class UMaterialInterface;
class UMythicContextActionDefinition;
class UMythicDigSiteRegistry;
class UMythicGameplayAbility;
class UMythicHarvestPromptWidget;
class UMythicItemizationRuleset;
class UMythicLootTable;

USTRUCT()
struct FMythicLoadoutStack {
    GENERATED_BODY()

    /** The item received on first login. Use a common template with no unlock requirement. */
    UPROPERTY(EditAnywhere)
    TSoftObjectPtr<UItemDefinition> Definition;

    /** Units in this stack, from one to the template's limit. A larger purse buys more supplies on arrival. */
    UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
    int32 Quantity = 1;

    /** Leave empty to carry the item. A gear group equips it in its first compatible slot before possession. */
    UPROPERTY(EditAnywhere, meta = (Categories = "Inventory.Group.Equipment"))
    FGameplayTag Equipment;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Items"))
class MYTHIC_API UMythicLootSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicLootSettings &Get() { return *GetDefault<UMythicLootSettings>(); }

    /** One stack per entry, granted together when a new character first arrives. Adding entries needs more free slots. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (TitleProperty = "Definition"))
    TArray<FMythicLoadoutStack> StartingLoadout;

    /** NPC equipment applies effects and carried slots hold loot. More slots cost memory per active fighter. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory")
    TSoftObjectPtr<UInventoryProfile> NpcInventory;

    /** Default ability class activated by actionable items that declare an input tag without a specific Gameplay Ability, commonly consumables. Leave unset if every item authors its own ability. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Items")
    TSoftClassPtr<UMythicGameplayAbility> DefaultItemInputAbility;

    /** Active season or release affix ruleset owning the concrete profile closure used for item affix generation. Preloaded at startup; leaving unset disables affix generation cleanly. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Itemization", meta = (AssetBundles = "Runtime"))
    TSoftObjectPtr<UMythicItemizationRuleset> ActiveItemizationRuleset;

    /** Item type tags classified as gathered rather than looted in player stat ledgers and achievements, matched hierarchically against item types. Clear or add tags to tune acquisition categorization. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Itemization", meta = (Categories = "Itemization.Type"))
    FGameplayTagContainer GatheredItemTypes;

    /** Whether items can be corrupted to permanently seal them against further crafting operations. Disable to keep every craft verb permanently available on all items in Itemization. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Itemization|Corruption")
    bool bItemCorruptionEnabled = true;

    /** Base currency cost to reroll an item's affixes, zero or higher, scaled further by item level and rarity fractions. Set zero to make rerolls free; raise to tighten the gold sink. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Itemization|Reroll", meta = (ClampMin = "0"))
    int32 RerollBaseCost = 50;

    /** Additional fraction of base reroll cost added per item level when RerollBaseCost is positive, zero or higher. Raise to make high-level gear rerolls cost steeper coin. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Itemization|Reroll", meta = (ClampMin = "0.0"))
    float RerollCostPerLevelFraction = 0.10f;

    /** Additional fraction of base reroll cost added per rarity tier above Common when RerollBaseCost is positive, zero or higher. Raise to price rare and mythic gear optimizations higher. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Itemization|Reroll", meta = (ClampMin = "0.0"))
    float RerollCostPerRarityFraction = 0.75f;

    /** Shared yield-quality rules governing potency and price multipliers, fine/pristine upgrade chances, and mastery floors across cooking, farming, pelts, and harvest rewards. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Yield Quality")
    FMythicYieldQualityRules YieldQuality;

    /** Fallback loot table consulted by kill and world reward requests when the source has no more specific loot table authored. Clear to suppress global fallback drops. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    TSoftObjectPtr<UMythicLootTable> GlobalLootTable;

    /** Authoritative world-item actor subclass spawned for every dropped or overflowing item by UMythicLootManagerSubsystem. Leaving this unset blocks world drop spawning safely on the server. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    TSoftClassPtr<AMythicWorldItem> DefaultWorldItemClass;

    /** Global multiplier applied to enemy loot drop rates, zero or higher. Raise above one for more generous drops or lower toward zero to tighten world item acquisition. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops", meta = (ClampMin = "0.0"))
    float DropRateMultiplier = 1.0f;

    /** Maximum replicated world-item actors tracked by UMythicLootManagerSubsystem; the oldest surviving drop evicts at cap. Placed containers and stalls are excluded; zero disables spawning world drops. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops|Budget", meta = (ClampMin = "0"))
    int32 MaxLiveWorldItems = 400;

    /** World seconds a dropped item survives before despawning automatically, zero or higher. Zero disables timed expiry so only the MaxLiveWorldItems cap evicts older drops. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops|Budget", meta = (ClampMin = "0.0", Units = "s"))
    float WorldItemLifetimeSeconds = 0.0f;

    /** Distance in centimetres within which a world item's ground glow FX stays active on local views, zero or higher. Zero disables culling and keeps all dropped item effects active. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops|Budget", meta = (ClampMin = "0.0", Units = "cm"))
    float WorldItemFXDistance = 4000.0f;

    /** Seconds between client visibility significance passes for dropped world-item FX, at least 0.05s. Raise to reduce timer frequency or lower for snappier glow activation near drops. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops|Budget", meta = (ClampMin = "0.05", Units = "s"))
    float WorldItemFXInterval = 0.33f;

    /** Maximum distance in centimetres between giver and recipient for a co-op item gift offer or acceptance, validated server-side. Raise for more forgiving co-op handoffs or lower to require adjacency. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Trading|Gifting", meta = (ClampMin = "1.0", Units = "cm"))
    float GiftRange = 350.0f;

    /** Seconds a pending co-op gift offer remains active before expiring back to the giver, zero or higher. Zero keeps offers open until accepted, declined, or replaced. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Trading|Gifting", meta = (ClampMin = "0.0", Units = "s"))
    float GiftOfferTimeoutSeconds = 20.0f;

    /** Enable interactive fishing bite and fight surge phases instead of an immediate quiet catch channel. Disable to resolve casts passively without minigame input prompts. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Fishing")
    bool bFishingMinigameEnabled = false;

    /** Fishing minigame timings, bite windows, fight surge intervals, pulls to land, and mastery trash auto-resolve threshold read when bFishingMinigameEnabled is enabled. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Fishing")
    FMythicFishingMinigameConfig FishingMinigame;

    /** How the server grades a hide before skill and decay. More damaging causes or lower thresholds reduce the yield tier. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting")
    FMythicPeltQualityConfig PeltQuality;

    /** Yield rows per carcass, 1 to 255. Raise to allow more materials or lower to bound item creation per skinning. */
    UPROPERTY(Config, EditAnywhere, Category = "Hunting", meta = (ClampMin = "1"))
    uint8 MaxSkinningRows = 0;

    /** Units per row including hunting and tier bonuses, 1 to 255. Raise for larger hauls or lower to fit fewer inventory slots. */
    UPROPERTY(Config, EditAnywhere, Category = "Hunting", meta = (ClampMin = "1"))
    uint8 MaxSkinningQuantity = 0;

    /** Gold used by player wallets, stakes and vendors without an override. Select a stackable currency item.
     * A missing definition prevents the server from issuing or collecting stakes. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Economy")
    TSoftObjectPtr<UItemDefinition> CurrencyItemDefinition;

    /** Whole world seconds, at least one, that a personal drop stays exclusive to its character. Raise for a longer recovery
     * window after disconnect or lower to make unclaimed goods available to everyone sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Drops", meta = (ClampMin = "1"))
    int32 PrivateDropSeconds;

    /** Default pickup context action offered for live world drops without a per-actor override, preloaded at startup so interaction never stalls. Select another action definition to alter world-drop pickup behavior across all drops. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    TSoftObjectPtr<UMythicContextActionDefinition> WorldItemPickupAction;

    /** Default dismantle context action offered for live world drops without a per-actor override, preloaded at startup so interaction never stalls. Select another action definition to alter world-drop dismantling across all drops. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    TSoftObjectPtr<UMythicContextActionDefinition> WorldItemDismantleAction;

    /** Default highlight overlay material applied when a player focuses a world drop without a per-actor override, preloaded on clients at startup. Assign a lightweight overlay material to change drop focus outlines globally. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    TSoftObjectPtr<UMaterialInterface> WorldItemFocusOverlayMaterial;

    /** Translucent material shown on a local kit preview where the full footprint cannot fit. Leave empty to hide blocked previews. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement")
    TSoftObjectPtr<UMaterialInterface> BlockedPlacementMaterial;

    /** Linear volume multiplier range played on item dismantle feedback sounds, ordered positive interval. Raise both bounds for louder dismantle feedback or narrow them for consistent audio output. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    FFloatInterval DismantleSoundVolume = FFloatInterval(0.66f, 0.73f);

    /** Pitch multiplier range played on item dismantle feedback sounds, ordered positive interval. Widen the band for more variation between dismantles or set both bounds equal for uniform pitch. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Drops")
    FFloatInterval DismantleSoundPitch = FFloatInterval(0.85f, 0.95f);

    /** Sets how much carried gold a player risks by region danger and how long the party can recover it.
     * Raise the stake for more risk or lengthen the window to make recovery easier. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Death Stake")
    FMythicDeathStakeConfig DeathStake;

    /** Concrete gravestone class spawned at the death site. The server charges no gold if this class cannot spawn. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Death Stake")
    TSubclassOf<AMythicPlayerGravestone> GravestoneClass;

    /**
     * Number of TALENTS rolled on an item, indexed by EItemRarity (Common=0, Rare=1, Epic=2, Legendary=3, Mythic=4).
     * Owner-corrected model: Talents are passive abilities innate to HIGH-RARITY weapons, so any Rare-or-better item
     * rolls at least one (Common=0; Rare/Epic/Legendary=1; Mythic=2). An out-of-range index falls back to the prior
     * (Legendary=1, Mythic=2, else 0) mapping at the call site, so adding rarities or shortening the array can never
     * crash or mis-roll.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Talents")
    TArray<int32> TalentCountByRarity = {0, 1, 1, 1, 2};

    /** Authored cache locations for treasure maps. Select a dig-site registry to allow server lookups.
     * Clearing the reference disables authored caches without changing existing consumption records. */
    UPROPERTY(Config, EditAnywhere, Category = "Digging")
    TSoftObjectPtr<UMythicDigSiteRegistry> DigSiteRegistry;

#if WITH_EDITORONLY_DATA
    /** One or more partitioned PCG graphs with unique names. Adding a graph includes its saved harvest nodes in
     * identity, collision and navigation checks. Removing one excludes it from the rebuild and rejects leftover nodes. */
    UPROPERTY(Config, EditAnywhere, Category = "Harvest|World Partition", meta = (AllowedClasses = "/Script/PCG.PCGGraph"))
    TArray<FSoftObjectPath> PersistedHarvestGraphs;
#endif

    /** One collision profile for harvest providers. Choose a query-enabled Destructible profile that blocks the harvest
     * trace. Changing it affects focus and navigation. Rebuild the PCG cells after changing the profile. */
    UPROPERTY(Config, EditAnywhere, Category = "Harvest|World Partition")
    FName HarvestCollisionProfile;

    /** Widget shown above a focused resource. Choose a harvest prompt class. Clearing it hides the prompt without
     * disabling interaction. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Presentation")
    TSoftClassPtr<UMythicHarvestPromptWidget> PromptWidgetClass;

    /** Maximum reach from the avatar to the hit, in cm, at least 1. Raising it permits more distant harvests. The
     * focus range cannot exceed it. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Authority", meta = (ClampMin = "1.0", Units = "cm"))
    float AuthoritativeRangeCentimeters;

    /** Collision channel for the server's visibility check. Choose a trace channel blocked by cover. Changing it also
     * changes which nodes the player can focus through cover. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Authority")
    TEnumAsByte<ECollisionChannel> LineOfSightTraceChannel;

    /** Enable triangle traces for precise gaps in cover. Disable for cheaper simple collision. The server and the
     * local focus check use the same setting. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Authority")
    bool bTraceComplexLineOfSight;

    /** Seconds of leeway on the server between tool strikes, at least 0. Raising it admits earlier hits under jitter.
     * Lowering it enforces the authored cadence more strictly. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Authority", meta = (ClampMin = "0.0", Units = "s"))
    float CadenceToleranceSeconds;

    /** Seconds a party keeps its claim after work, at least 0.001. Raise to allow longer breaks between strikes or
     * lower to let others join sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Claims", meta = (ClampMin = "0.001", Units = "s"))
    float SoftClaimDurationSeconds;

    /** Share of total work needed for credit, from 0 to 1. Raise to exclude small contributions or lower to reward
     * more helpers. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Claims", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinimumContributionFraction;

    /** Smallest positive GAS work multiplier, at least 0.0001 and at most the maximum. Raising it helps slow tools
     * and limits penalties. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Work", meta = (ClampMin = "0.0001"))
    float MinimumWorkMultiplier;

    /** Largest GAS work multiplier, at least the minimum. Raise to allow faster harvesting from tools and perks or
     * lower to cap their combined benefit. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Work", meta = (ClampMin = "0.0001"))
    float MaximumWorkMultiplier;

    /** Seconds between local focus scans, at least 0.01. Longer intervals save traces. Shorter ones make the prompt
     * follow aim sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.01", Units = "s"))
    float FocusScanIntervalSeconds;

    /** Extra radius around the aim trace in cm, at least 0. Raise to find narrow nodes or lower to require more
     * precise aim. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.0", Units = "cm"))
    float FocusRadiusCentimeters;

    /** Local search reach in cm, at least 1 and no farther than authority reach. Raise to see prompts sooner or lower
     * to consider fewer nodes. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "1.0", Units = "cm"))
    float FocusRangeCentimeters;

    /** Largest angle from the view direction in degrees, 1 to 179. Wider angles include more peripheral nodes.
     * Narrower angles favor the crosshair. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "1.0", ClampMax = "179.0", Units = "deg"))
    float FocusMaxViewAngleDegrees;

    /** Nonnegative weight for alignment when choosing a node. Raise to favor aim over proximity. Keep at least one
     * ranking weight positive. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.0"))
    float FocusAngleWeight;

    /** Nonnegative weight for proximity when choosing a node. Raise to favor nearby nodes over alignment. Keep at
     * least one ranking weight positive. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.0"))
    float FocusDistanceWeight;

    /** Nonnegative score bonus for the currently focused node. Raise to reduce flicker or lower to switch targets
     * more readily. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.0"))
    float FocusStickinessBonus;

    /** Enable the local visibility test to hide prompts behind cover. Disabling saves a trace and leaves the server's
     * hit check in force. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus")
    bool bRequireFocusLineOfSight;

    /** Extra reach allowed on the local visibility check in cm, at least 0. Raise to tolerate small differences at
     * the surface or lower to reject occluded prompts sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.0", Units = "cm"))
    float FocusLineOfSightSlackCentimeters;

    /** Width and height of the harvest widget in pixels, both positive. Raise to give text and icons more room or
     * lower to reduce their footprint. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus")
    FVector2D PromptDrawSize;

    /** Height above the focused point in cm, at least 0. Raise to clear tall foliage or lower to bring the prompt
     * closer to the tool strike. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Focus", meta = (ClampMin = "0.0", Units = "cm"))
    float PromptAnchorLiftCentimeters;

    /** Side length of a harvest replication cell in cm, at least 100. Larger cells reduce the number of channels.
     * Smaller cells reduce how many distant nodes each client receives. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication", meta = (ClampMin = "100.0", Units = "cm"))
    float ReplicationGridSizeCentimeters;

    /** Distance to a harvest cell in cm, at least 100 and enough to cover half its diagonal plus the relevancy
     * margin. Raise for earlier updates or lower to reduce network traffic. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication", meta = (ClampMin = "100.0", Units = "cm"))
    float ReplicationCullDistanceCentimeters;

    /** Extra visibility radius outside a replication cell in cm, at least 0. Larger margins keep updates ahead of
     * moving players and require a larger cull distance. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication", meta = (ClampMin = "0.0", Units = "cm"))
    float ReplicationRelevancyMarginCentimeters;

    /** Saved nodes per world, 1 to 262144. Raise to restore larger harvest histories or lower to bound memory. The
     * server rejects saves above the limit. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication|Restore", meta = (ClampMin = "1", ClampMax = "262144"))
    int32 RestoreMaximumTouchedNodes;

    /** Contributors per saved node, 1 to 128. Raise for larger parties or lower to bound each claim. The server
     * rejects larger contributor lists. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication|Restore", meta = (ClampMin = "1", ClampMax = "128"))
    int32 RestoreMaximumContributorsPerNode;

    /** Contributions across saved nodes, 1 to 1048576. Raise for busier worlds or lower to limit restore work. Larger
     * saves are refused. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication|Restore", meta = (ClampMin = "1", ClampMax = "1048576"))
    int32 RestoreMaximumTotalContributors;

    /** Distinct harvest cells in a save, 1 to 65536. Raise for wider exploration or lower to limit memory. Larger
     * saves are refused. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication|Restore", meta = (ClampMin = "1", ClampMax = "65536"))
    int32 RestoreMaximumReplicationCells;

    /** Absolute cell index on either axis, 1 to 1000000. Raise for more distant harvests or lower to reject
     * coordinates outside a smaller world. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Replication|Restore", meta = (ClampMin = "1", ClampMax = "1000000"))
    int32 RestoreMaximumCellCoordinateMagnitude;

    /** Seconds between feedback messages, at least 0. Raise to limit repeat notifications or lower to explain failed
     * harvests sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Feedback", meta = (ClampMin = "0.0", Units = "s"))
    float FeedbackRateLimitSeconds;

    /** Seconds between pending reward retries, at least 0.05. Raise to reduce server work or lower to deliver sooner
     * once inventory space returns. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Rewards", meta = (ClampMin = "0.05", Units = "s"))
    float RewardOutboxRetryIntervalSeconds;

    /** Reward grants per retry, 1 to 256. Raise to clear a backlog sooner or lower to limit inventory work on the
     * server. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Rewards", meta = (ClampMin = "1", ClampMax = "256"))
    int32 RewardOutboxGrantBudget;

    /** Open item rewards or death stakes per character, 1 to 4096. Raise to hold more pending grants or lower to
     * reduce memory and save size. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Rewards|Persistence", meta = (ClampMin = "1", ClampMax = "4096"))
    int32 RewardItemEscrowMaximumRows;

    /** Receipts before compaction, 1 to 65536 and no higher than the receipt limit. Raise for fewer compactions or
     * lower to reclaim space sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Rewards|Persistence", meta = (ClampMin = "1", ClampMax = "65536"))
    int32 RewardReceiptCompactionThreshold;

    /** Receipts per character, from the compaction threshold to 65536. Raise for longer histories or lower to bound
     * save size. Full ledgers delay new grants. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Rewards|Persistence", meta = (ClampMin = "1", ClampMax = "65536"))
    int32 RewardReceiptMaximumRows;

    /** Seconds to combine receipt changes before a character save, 0 to 2. Raise to combine more writes or lower to
     * confirm rewards sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Rewards|Persistence", meta = (ClampMin = "0.0", ClampMax = "2.0", Units = "s"))
    float RewardReceiptSaveDebounceSeconds;

    /** Distance from a player in cm that defers visible regrowth, at least 0. Raise to hide more respawns or lower to
     * return resources sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Respawn", meta = (ClampMin = "0.0", Units = "cm"))
    float RespawnVisibilityRadiusCentimeters;

    /** Seconds between checks for deferred regrowth, at least 0.01. Raise to reduce visibility queries or lower to
     * regrow sooner after players leave. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Respawn", meta = (ClampMin = "0.01", Units = "s"))
    float RespawnVisibilityRecheckSeconds;

    /** Regrowth deadlines examined per server frame, 1 to 256, including cancelled entries. Raise to clear backlogs
     * sooner or lower to limit frame cost. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest|Respawn", meta = (ClampMin = "1", ClampMax = "256"))
    int32 RespawnEntriesPerFrame;

    virtual FName GetCategoryName() const override { return FName(TEXT("Game")); }
    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    UItemDefinition *GetCurrencyItemDefinition() const;
    bool TryClampHarvestWorkMultiplier(double RawMultiplier, double &OutMultiplier) const;
    bool CanSkin(const UItemDefinition *Item, int32 Quantity) const;
    bool ValidateHarvest(TArray<FText> &OutErrors) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
