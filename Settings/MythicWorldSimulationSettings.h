#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "World/EnvironmentController/EnvironmentTypes.h"
#include "World/Death/MythicCemeteryRules.h"
#include "World/Death/MythicCorpseConfig.h"
#include "World/Death/MythicCorpseHazard.h"
#include "World/Death/MythicEpitaph.h"
#include "World/Farming/MythicFarmingRules.h"
#include "World/Farming/MythicLivestockGenome.h"
#include "World/Fishing/MythicFishStockRules.h"
#include "World/Gathering/MythicHarvestPressureRules.h"
#include "World/LivingWorld/Pressure/MythicRegionalPressureRules.h"
#include "World/Trading/MythicTradingConfig.h"
#include "MythicWorldSimulationSettings.generated.h"

class UItemDefinition;
class UMythicFactionDatabaseSettings;
class UMythicSettlementSettings;
class UMythicTerritoryGridSettings;

USTRUCT()
struct FMythicSeasonalWeather {
    GENERATED_BODY()

    /** One distinct front. Its asset supplies the transition rules, lifetime, visibility, news and sky parameters. */
    UPROPERTY(EditAnywhere, Category = "Weather")
    TSoftObjectPtr<UWeatherType> Asset;

    /** Sky face shader row from 0 to 255. Choose the matching artwork for this front, including distinct skies that share a gameplay tag. */
    UPROPERTY(EditAnywhere, Category = "Weather")
    uint8 SkyFaceIndex = 0;

    /** Relative spring weight, zero or higher. Raise it for more frequent spring fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Spring = 0;

    /** Relative summer weight, zero or higher. Raise it for more frequent summer fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Summer = 0;

    /** Relative autumn weight, zero or higher. Raise it for more frequent autumn fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Autumn = 0;

    /** Relative winter weight, zero or higher. Raise it for more frequent winter fronts or set it to zero to exclude them. */
    UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "0"))
    float Winter = 0;

    float Weight(ESeason Season) const;
};

/** Faction production, military index, raiding, and inter-faction trade tuning read on the world simulation thread. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEconomyTuning {
    GENERATED_BODY()

    /** Minimum supply divisor floor used when computing prices and arm materials ratios, above zero. Raise to damp extreme price spikes during zero-supply shortages. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0001"))
    float SupplyFloor = 0.f;

    /** Multiplier mapping MilitaryStrength * TaxRate to mercenary wealth supply when a faction meets contract thresholds, zero or more. Raise to make martial minor factions richer from stipends. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float ContractWealthMultiplier = 0.f;

    /** Share of raided trade volume converted into Wealth supply for raider factions, zero or more. Raise to make raiding pay more coin; combine with RaidMaterialsShare. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float RaidWealthShare = 0.f;

    /** Share of raided trade volume converted into Materials supply for raider factions, zero or more. Raise to fuel raider arms production from plunder. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float RaidMaterialsShare = 0.f;

    /** Weight of non-negative Arms reserves in normalized faction MilitaryStrength, zero or more. Combined with MilitaryWealthWeight before dividing by MaxReserve. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float MilitaryArmsWeight = 0.f;

    /** Weight of non-negative Wealth reserves in normalized faction MilitaryStrength, zero or more. Raise to let rich factions project higher military capability. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float MilitaryWealthWeight = 0.f;

    /** Per-tick retention multiplier applied to pairwise TradeVolume history, from zero to one. Lower to forget past trade sooner or raise for longer trade inertia. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float TradeVolumeDecay = 0.f;

    /** Trade price multiplier charged between Allied factions, zero or more. Lower than 1.0 discounts allied exchanges. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float AlliedTradePriceModifier = 0.f;

    /** Trade price multiplier charged between Friendly factions, zero or more. Sits between AlliedTradePriceModifier and neutral 1.0 pricing. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float FriendlyTradePriceModifier = 0.f;

    /** Fraction of the min(surplus, deficit) gap cleared per bilateral trade step, from zero to one. Raise to equilibrate faction reserves faster each sim tick. Read by FMythicWorldSimThread::TickEconomy. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float TradeTransferFraction = 0.f;

    /** Reference controlled-cell count at which base faction production yields 100 percent output, at least 1. Lower to help smaller factions reach full output or raise to reward larger empires. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "1"))
    int32 ReferenceCellCount = 20;

    /** Food consumed per faction member per simulation tick, zero or higher. Raise to increase agricultural demand on populous settlements or lower to ease starvation pressure. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float FoodPerCapita = 0.001f;

    /** Arms reserves consumed per unit of MilitaryStrength per simulation tick, zero or higher. Raise to make standing armies harder to sustain or lower for cheaper militarization. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float ArmsUpkeepRate = 0.01f;

    /** Wealth reserves consumed per unit of MilitaryStrength per simulation tick as troop wages, zero or higher. Raise to demand stronger tax bases behind large militaries. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float WealthUpkeepRate = 0.005f;

    /** Materials reserve units spent to forge one unit of Arms in faction production, zero or higher. Raise so armaments rely more heavily on material-producing cells. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float MaterialsPerArm = 2.0f;

    /** Maximum Arms produced per simulation tick when Materials suffice, zero or higher. Raise to accelerate rearmament after losses or lower to slow recovery. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float ArmsProductionRate = 0.05f;

    /** Wealth taxed per faction member per simulation tick for jurisdictions above TaxAuthorityThreshold, zero or higher. Raise to strengthen civilized state treasuries. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float TaxRate = 0.0005f;

    /** Hard stockpile clamp applied each tick in range [-MaxReserve, +MaxReserve] per axis, at least 1. Also normalizes MilitaryStrength; raise carefully with famine and deficit thresholds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "1.0"))
    float MaxReserve = 100.0f;

    /** Reserve surplus threshold above which a faction offers exports in bilateral trade, zero or higher. Raise to hoard larger buffers or lower to trade surpluses immediately. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0"))
    float TradeSurplusThreshold = 5.0f;

    /** Reserve threshold at or below which a faction seeks imports from friendly neighbors. Lower for earlier emergency imports or raise tolerance for minor shortages. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
    float TradeDeficitThreshold = -2.0f;

    /** Minimum Theft ideology required for a faction to skim passing trade volume via raids, 0 to 1. Raise so only overt criminal factions raid trade routes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RaidIdeologyThreshold = 0.3f;

    /** Share of nearby bilateral trade volume stolen per tick by raiding factions, 0 to 1. Raise to make banditry more lucrative or lower to blunt raid drain on routes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RaidFraction = 0.1f;

    /** Minimum Authority ideology required before a faction collects population tax revenue, -1 to 1. Raise so only strongly authoritarian states tax citizens cleanly. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float TaxAuthorityThreshold = -0.5f;

    /** Minimum MilitaryStrength required for minor factions below ContractPopulationCeiling to earn mercenary contract stipends, 0 to 1. Raise to restrict contracts to battle-ready bands. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ContractMilitaryThreshold = 0.6f;

    /** Maximum faction population eligible for mercenary contract income, zero or higher. Keeps empires from earning small-warband stipends alongside tax revenue. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ClampMin = "0"))
    int32 ContractPopulationCeiling = 200;
};

/** Faction birth, death, emigration, and kill attrition rules processed by world simulation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWorldSimDemographicsConfig {
    GENERATED_BODY()

    /** Maximum civilian population supported per controlled territory cell, at least 1. Scales carrying capacity in WorldSimThread population ticks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "1"))
    int32 PopulationPerCell = 100;

    /** People of a faction that one town resident stands for, at least 1. Raise it so that each birth, death or move of a resident
     * weighs more in the faction's taxes, food demand and recruits, or lower it to bring the number closer to the visible crowd. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "1"))
    int32 PeoplePerResident = 10;

    /** Share of the free homes that children coming of age fill per game day when food is plentiful, 0 to 1. Raise it for a faster
     * recovery after a war or lower it for slower growth. Towns and the people outside them both use it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BaseBirthRate = 0.01f;

    /** Share of a town's free homes that people from the countryside move into per game day when food is plentiful, 0 to 1. Raise it
     * to refill an emptied town sooner or lower it so that losses stay visible for longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SettlingRate = 0.1f;

    /** Share of the people who die of old age per game day, 0 to 1. Lower it for longer lives or raise it for more funerals. The
     * oldest residents of a town go first. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BaseDeathRate = 0.005f;

    /** Simulation steps of food demand a faction needs in store to count as fully fed, above zero. Raise it so that shortages are
     * felt earlier or lower it so that a small reserve is enough. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Food", meta = (ClampMin = "0.1"))
    float FedReserveSteps = 10.0f;

    /** Highest food security a large store can give, 1 or more, where 1 is fully fed. Raise it to let overfull stores speed up births
     * and newcomers further. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Food", meta = (ClampMin = "1.0"))
    float MaxFoodSecurity = 2.0f;

    /** Food security below which people die of hunger, 0 to 1, where 1 is fully fed. Raise it so that famine kills sooner or lower it
     * so that people hold out for longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Food", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StarvingThreshold = 0.3f;

    /** Share of the people who die per game day when there is no food at all, 0 to 1. It falls to zero at the starving threshold.
     * Raise it for deadlier famines or lower it to give players more time to bring food. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Food", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HungerDeathRate = 0.05f;

    /** Share of the people who leave for a better fed place per game day when there is no food at all, 0 to 1. It falls to zero at the
     * migration threshold. Raise it to empty famine areas faster. Nobody leaves when no place will take them. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Food", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MigrationRate = 0.1f;

    /** Food security below which people begin to leave, 0 to 2, where 1 is fully fed. Raise it so that shortages drive people away
     * earlier or lower it so that they endure longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Food", meta = (ClampMin = "0.0", ClampMax = "2.0"))
    float MigrationFoodThreshold = 0.5f;

    /** People that a faction without families or an economy gains per controlled cell and game day, zero or higher. Raise it to refill
     * lairs faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0"))
    float SpawnRatePerCell = 5.0f;

    /** Recruits that a faction without families gains per unit of stored Wealth and game day, zero or higher. Raise it so that rich
     * warbands grow faster. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0.0"))
    float RecruitmentPerWealth = 0.5f;

    /** Arms reserves drained from a faction when one of its armed roles dies permanently, zero or higher. Lowers recomputed MilitaryStrength over subsequent sim ticks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0.0"))
    float KillMilitaryArmsLoss = 0.75f;

#if WITH_EDITOR
    void FindProblems(TArray<FText> &Problems) const;
#endif

    /** From zero with empty stores to MaxFoodSecurity. One is fully fed. */
    float FoodSecurity(float Stored, float EatenPerStep) const {
        return EatenPerStep > UE_KINDA_SMALL_NUMBER ? FMath::Clamp(Stored / (EatenPerStep * FedReserveSteps), 0.f, MaxFoodSecurity) : 1.f;
    }

    /** Share of the people per day who die of hunger at this food security. */
    float HungerShare(float FoodSecurity) const { return ShortageShare(HungerDeathRate, StarvingThreshold, FoodSecurity); }
    /** Share of the people per day who want to leave at this food security. */
    float LeavingShare(float FoodSecurity) const { return ShortageShare(MigrationRate, MigrationFoodThreshold, FoodSecurity); }

private:
    static float ShortageShare(float Most, float Threshold, float FoodSecurity) {
        return FoodSecurity < Threshold ? Most * (1.f - FoodSecurity / Threshold) : 0.f;
    }
};

/** Territorial transition, schism, resistance, conquest, and shop succession rules read by world simulation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWorldSimEvolutionConfig {
    GENERATED_BODY()

    /** Controlled cell count above which a roaming faction evolves into a territorial civil state, at least 1, paired with MinTerritorialPopulation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "1"))
    int32 TerritorialCellThreshold = 5;

    /** Minimum faction population required alongside TerritorialCellThreshold before evolving territorial governance, at least 1. Prevents empty land claims forming states. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "1"))
    int32 MinTerritorialPopulation = 50;

    /** Controlled cell count at or below which a weakened territorial faction devolves to nomadic status, zero or higher. Lower to let tiny city-states endure longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0"))
    int32 DevolveCellThreshold = 1;

    /** Minimum controlled cells a faction must hold before geographic schism checks run, at least 2. Prevents small cohesive factions from splitting prematurely. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "2"))
    int32 MinSchismSize = 8;

    /** Summed moral-axis ideology divergence required in a cluster of cells to trigger a schism, zero or higher. Lower for frequent civil splits or raise for cohesive realms. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0"))
    float SchismIdeologyThreshold = 1.5f;

    /** Minimum population inside a diverging cell cluster required before a schism forms a splinter faction, at least 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "1"))
    int32 MinSchismPopulation = 30;

    /** Deeds with a moral side that a faction's own people must have done since its last split before their values can split it again,
     * at least 1. Raise it so that a few thieves do not divide a realm. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "1"))
    int32 MinSchismDeeds = 12;

    /** Share of the people outside the towns who follow a splinter faction that breaks away over its values, 0 to 1. Raise it for
     * stronger rebels or lower it to leave the old faction most of its people. Land that is cut off takes the people who live on it,
     * and the residents of a town go with the town. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SchismPopulationShare = 0.5f;

    /** Military strength below which a faction with almost no land loses its rule over territory, 0 to 1. Raise it so that weakened
     * city-states fall apart sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DevolveMilitaryStrength = 0.1f;

    /** Military strength below which rivals hear that a faction is weak, 0 to 1. Raise it so that schemes and quests notice sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WeaknessMilitaryStrength = 0.1f;

    /** People a faction needs before anybody cares that it is weak, zero or higher. Raise it to keep small bands out of the news. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0"))
    int32 WeaknessMinPopulation = 10;

    /** Survivors of a destroyed faction per unit of Wealth and Arms it still held, zero or higher. Raise it so that a rich faction
     * leaves a larger resistance behind. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0"))
    float SurvivorsPerReserve = 0.5f;

    /** Most survivors a destroyed faction can leave behind as a resistance, zero or higher. Raise it for stronger comebacks. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0"))
    int32 MaxResistanceSurvivors = 50;

    /** Military strength that a new resistance starts with, 0 to 1. Raise it so that it can take land back sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ResistanceMilitaryStrength = 0.1f;

    /** Share of a defeated faction's survivors absorbed as refugees by allied factions, 0 to 1; remaining population is lost. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float AbsorptionFraction = 0.3f;

    /** Plus-or-minus random ideology mutation applied to each moral axis of a newly split schism splinter faction, 0 to 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SchismIdeologyMutation = 0.1f;

    /** Surviving population required upon annihilation to spawn an underground resistance remnant instead of full absorption, 1 to 100. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "1", ClampMax = "100"))
    int32 ResistancePopulationThreshold = 10;

    /** Territory cell count a resistance remnant must recapture to restore full faction governance, 1 to 20. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Evolution", meta = (ClampMin = "1", ClampMax = "20"))
    int32 RestorationCellThreshold = 3;

    /** Fraction of a settlement's covered territory a hostile conqueror must hold to flip settlement ownership cleanly, 0.5 to 1.0. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Territory", meta = (ClampMin = "0.5", ClampMax = "1.0"))
    float SettlementConquestThreshold = 0.6f;

    /** Game-time seconds before a settlement assigns a replacement NPC to a vacated shop or key civic role, 10 to 600s. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Succession", meta = (ClampMin = "10.0", ClampMax = "600.0", Units = "s"))
    float ShopSuccessionDelaySeconds = 120.0f;
};

/** Faction ideology drift and cultural bleed parameters read by world simulation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWorldSimIdeologyConfig {
    GENERATED_BODY()

    /** Speed at which faction moral ideology axes drift toward nearby lived events each tick, 0 to 1. Set near zero for unchanging ideals or raise for reactive cultures. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float IdeologyDriftRate = 0.001f;

    /** Minimum causal event significance required before an event influences faction ideology drift, zero or higher. Lower to let minor acts shift policy or raise for major crises only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "0.0"))
    float DriftMinSignificance = 0.3f;

    /** Rate at which non-territorial factions operating in a territory bleed moral stance into the ruling faction, 0 to 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float IdeologyBleedRate = 0.0005f;

    /** Maximum causal fabric events scanned per faction during each ideology drift pass, 1 to 50. Raise for fuller history weighting or lower to bound thread time. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "1", ClampMax = "50"))
    int32 IdeologyEventScanCap = 10;

    /** Recent events of a faction read when its way of life is judged, at least 1. Raise it for slower, steadier cultures or lower it so
     * that the latest events decide. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Culture", meta = (ClampMin = "1"))
    int32 CultureEventScan = 64;

    /** Events a faction needs before they can change its way of life, at least 1. Raise it so that quiet factions stay as authored. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Culture", meta = (ClampMin = "1"))
    int32 CultureMinEvents = 8;

    /** Share of the read events that must be of one kind, such as war or trade, to shape a faction, 0 to 1. Raise it so that only one
     * sided histories do. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Culture", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CultureShare = 0.5f;

    /** How far one simulation step moves the shaped moral axis, 0 to 1. Raise it for cultures that change within days or lower it for
     * change over years. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Culture", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float CultureDrift = 0.02f;
};

/** How people choose another town and what the towns remember of births, deaths and moves. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTownLifeConfig {
    GENERATED_BODY()

    /** Extra people a full town takes in from other towns, as a share of its homes, zero or higher. Raise it so that refugees find
     * shelter more often, at the cost of crowded homes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0"))
    float RefugeRoom = 0.15f;

    /** What one relative who already lives in a town is worth to somebody who chooses where to go, zero or higher. Raise it so that
     * families find each other again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0"))
    float KinWeight = 1.0f;

    /** What the food security of a town is worth to somebody who chooses where to go, zero or higher. Raise it so that people follow
     * the food. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0"))
    float FoodWeight = 1.0f;

    /** What a town of their own faction is worth to somebody who chooses where to go, zero or higher. Raise it so that
     * few people change sides. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0"))
    float AllegianceWeight = 2.0f;

    /** Share of AllegianceWeight that a town of an allied faction is worth, from 0 to 1. Raise it so that more people move to allies. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float AlliedShare = 0.75f;

    /** Share of AllegianceWeight that a town of a friendly faction is worth, from 0 to 1. A neutral town is worth none of it, and nobody moves to an unfriendly one. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float FriendlyShare = 0.5f;

    /** What each kilometer of the way costs somebody who chooses where to go, zero or higher. Raise it so that people stay close. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Leaving", meta = (ClampMin = "0.0"))
    float CostPerKilometer = 0.25f;

    /** Births, deaths and moves that each town lists by name in the inspector, zero or higher. The totals are kept in any case. Raise it
     * for a longer list at the cost of a larger save. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inspector", meta = (ClampMin = "0"))
    int32 ListedChanges = 24;
};

/** Faction scheme generation caps and resolution impacts run inside world simulation. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWorldSimSchemeConfig {
    GENERATED_BODY()

    /** Share of a target faction's positive Wealth and Materials reserves drained by a TradeDisruption scheme, 0 to 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SchemeTradeDisruptionFraction = 0.1f;

    /** Arms reserve units destroyed when a MilitaryRaid scheme succeeds against an enemy faction, zero or higher. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "0.0"))
    float SchemeRaidArmsLoss = 10.0f;

    /** Share of the target faction's people killed by a successful MilitaryRaid scheme, 0 to 1. The residents among them die in the
     * town nearest to the raiders and leave graves and mourners. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SchemeRaidPopulationLossFraction = 0.05f;

    /** Territory cells flipped from the victim to the initiator upon a successful TerritoryReclaim scheme, zero or higher. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "0"))
    int32 SchemeTerritoryReclaimCells = 1;

    /** Simulation ticks between faction scheme generation passes, 1 to 50. Higher reduces scheme CPU evaluations and slows plot frequency. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "1", ClampMax = "50"))
    int32 SchemeGenerationTickInterval = 10;

    /** Base probability per eligible faction per generation pass to start a new scheme, 0 to 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SchemeBaseProbability = 0.05f;

    /** Maximum concurrent active schemes permitted per initiating faction, 1 to 10. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "1", ClampMax = "10"))
    int32 MaxSchemesPerFaction = 5;

    /** Global ceiling on active schemes across all factions in the simulation, 1 to 100. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Schemes", meta = (ClampMin = "1", ClampMax = "100"))
    int32 MaxTotalSchemes = 50;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic World Simulation"))
class MYTHIC_API UMythicWorldSimulationSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicWorldSimulationSettings &Get() { return *GetDefault<UMythicWorldSimulationSettings>(); }

    /** Primary faction definitions asset setting starting factions, ideologies, and maximum faction capacity for LivingWorld initialization. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "World")
    TSoftObjectPtr<UMythicFactionDatabaseSettings> FactionSettings;

    /** Territory grid dimensions, cell world size, origin, and influence bleed configuration shared by World Simulation, Mass grids, and Harvest replication validation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Territory")
    TSoftObjectPtr<UMythicTerritoryGridSettings> TerritorySettings;

    /** Default settlement capacities, capital boosts, and district parameters resolved by UMythicSettlementRegistry. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Settlements")
    TSoftObjectPtr<UMythicSettlementSettings> SettlementSettings;

    /** Enable per-player region danger tracking HUD readouts sampled on the PlayerFeedback clock cadence. Disable to stop regional danger tracking updates cleanly. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Territory")
    bool bRegionDangerTrackerEnabled = true;

    /** Food reserves in supply units below which a faction enters famine, zero or less. Raise to warn sooner or lower to tolerate a deeper shortage before World Record informs local NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Economy", meta = (ClampMax = "0"))
    float FamineFoodThreshold;

    /** Faction production, military rating, raiding, and inter-faction trade parameters read by world simulation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Economy")
    FMythicEconomyTuning Economy;

    /** The faction reserve that goods of each type fill and draw from. It moves vendor prices, what a stall sale adds, and what residents
     * gather when their settlement runs short. A type also covers the types below it. Goods without a row change no reserve. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Economy", meta = (ForceInlineRow, Categories = "Itemization.Type"))
    TMap<FGameplayTag, EMythicResourceType> GoodsReserves;

    TOptional<EMythicResourceType> FindReserve(const UItemDefinition& Goods) const;

    /** Births, deaths, hunger and moves per game day, and how many people one resident stands for. Towns and the people outside them share
     * these rates. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Population")
    FMythicWorldSimDemographicsConfig Demographics;

    /** Where people go when they leave a town, and how much each town remembers for the inspector. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Population")
    FMythicTownLifeConfig TownLife;

    /** State evolution, schism detection, resistance restoration, settlement conquest, and shop succession rules read by world simulation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Evolution")
    FMythicWorldSimEvolutionConfig Evolution;

    /** Faction moral ideology drift and non-territorial cultural bleed rates read by world simulation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Ideology")
    FMythicWorldSimIdeologyConfig Ideology;

    /** Faction covert scheme generation cadence, active limits, and resource or casualty effects read by SchemeEngine. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Schemes")
    FMythicWorldSimSchemeConfig Schemes;

    /** Farming plot moisture decay, dry growth scaling, wither, Gravebloom radius, quality bonuses, and scarecrow habituation rules. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Farming")
    FMythicFarmingConfig Farming;

    /** Enable livestock breeding between fed pen pairs to pass heritable Yield and Quality traits to offspring. Disable to block breeding and read neutral yields. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Livestock Breeding")
    bool bLivestockBreedingEnabled = true;

    /** Livestock genome mutation magnitude, clamp bounds, and yield or quality trait multipliers read while bLivestockBreedingEnabled is true. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Livestock Breeding")
    FMythicBreedingParams Breeding;

    /** Regional ecological pressure tick interval, exponential decay, fallback cell size, and mature plot accumulation rate. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Regional Pressure")
    FMythicRegionalPressureConfig RegionalPressure;

    /** Enable folding regional harvest pressure into yield depletion and regrowth delay curves. Disable for baseline yields while still recording pressure history. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest Pressure")
    bool bHarvestPressureEnabled = true;

    /** Harvest commons depletion per gather, minimum yield floor, respawn gate threshold, and fallow recovery rules read by regional pressure. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Harvest Pressure")
    FMythicHarvestPressureConfig HarvestPressure;

    /** Enable finite regenerating fish stocks per spot that degrade catch tables when overfished. Disable to keep every fishing spot bottomless. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Fishing")
    bool bFishStocksEnabled = false;

    /** Default fish spot stock limit, clock regeneration seconds per unit, and hunting/harvest pressure pushes per catch when bFishStocksEnabled is enabled. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Fishing")
    FMythicFishStockConfig FishStocks;

    /** Enable the dynamic regional trade ledger, famine delivery contracts, and away stall sales. Disable to keep stalls as storage containers without contract emissions. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Trading")
    bool bEnableTrading = false;

    /** Trading ledger staleness, rumor thresholds, contract lifetime, stall sales, cargo heat, and reserve injection clamp shared across vendors, stalls, and World Simulation. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Trading")
    FMythicTradingConfig Trading;

    /** Maximum nominations, settlement transfers, births, moves and permanent deaths applied per simulation step, at least one. Raise it for faster succession or lower it to spread large battles across more steps. */
    UPROPERTY(Config, EditAnywhere, Category = "Population", meta = (ClampMin = "1"))
    int32 MaxPopulationCommandsPerTick;

    /** NPC roles whose deaths cost military supplies as well as population. Add a role to include it in the faction's arms loss. */
    UPROPERTY(Config, EditAnywhere, Category = "Population", meta = (Categories = "NPC.Role"))
    TArray<FGameplayTag> ArmedRoles;

    /** One row per weather asset. Order breaks ties between equally short routes and decides which front a shared gameplay tag requests. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (TitleProperty = "Asset"))
    TArray<FMythicSeasonalWeather> WeatherTypes;

    /** Collection for sky, precipitation and wind. Select the collection shared by the landscape and foliage materials. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather")
    TSoftObjectPtr<UMaterialParameterCollection> WeatherMPC;

    /** Scalar parameter for wind strength. A different name must match the collection and foliage materials. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather")
    FName WindSpeedName;

    /** Vector parameter for the wind target position. A different name must match the collection and foliage materials. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather")
    FName WindTargetName;

    /** Metres per second at full collection strength, zero or above. Raise to bend foliage more in wind or lower to calm it. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (ClampMin = "0", Units = "m/s"))
    float FullWindSpeedMetersPerSecond;

    /** Calendar minutes above zero for sky, fog and wind to blend. Raise it for slower changes or lower it for faster changes to gameplay weather. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (ClampMin = "0", Units = "min"))
    float TransitionDurationInMins;

    /** Season news significance from zero to one. Raise it for more prominent Chronicle entries, lower it for quieter entries or set it to zero to disable them. */
    UPROPERTY(Config, EditAnywhere, Category = "Weather", meta = (ClampMin = "0", ClampMax = "1"))
    float SeasonNewsSignificance;

    /** How the bodies of dead NPCs fall, lie, are searched and go away. */
    UPROPERTY(Config, EditAnywhere, Category = "Bodies")
    FMythicCorpseConfig Bodies;

    /** Sets the cost and strength of corpse disease, settlement sanitation and carrion attraction.
     * Raise budgets to cover more bodies or lower them to reduce server work. */
    UPROPERTY(Config, EditAnywhere, Category = "Corpse Hazards")
    FMythicCorpseHazardConfig CorpseHazards;

    /** Required authority Clock cadence ID. Shorter intervals refresh disease sooner at higher server cost.
     * Longer intervals reduce overlap work and lengthen the resulting disease effects. */
    UPROPERTY(Config, EditAnywhere, Category = "Corpse Hazards")
    FName CorpseHazardCadenceId;

    /** Status applied to nearby bodies when a corpse becomes contagious. Select a world exposure whose GAS curves use disease severity as their input. */
    UPROPERTY(Config, EditAnywhere, Category = "Corpse Hazards", meta = (Categories = "Status.Type"))
    FGameplayTag DiseaseStatus;

    /** Rules controlling which deaths warrant graves in settlement or wild Cemeteries and how grave yards are spaced and capped. Raise thresholds to reserve memorials for major figures or lower them to record more fallen townsfolk. */
    UPROPERTY(Config, EditAnywhere, Category = "Cemetery")
    FMythicCemeteryConfig Cemetery;

    /** Authored epitaph templates matched by role and faction specificity whenever the Cemetery inscribes a new grave. Edit, add, or reorder entries to customize memorial lines stamped using Clock days and persisted grave identities. */
    UPROPERTY(Config, EditAnywhere, Category = "Cemetery")
    TArray<FMythicEpitaphTemplate> EpitaphTemplates;

    virtual FName GetCategoryName() const override { return FName("Game"); }

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;
    bool LoadWeatherTypes(TArray<TObjectPtr<UWeatherType>> &OutAssets) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
