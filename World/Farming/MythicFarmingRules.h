
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "MythicFarmingRules.generated.h"

class UMythicContextActionDefinition;

struct FMythicMoistureSample {
    float NewMoisture = 0.0f;
    float WetSeconds = 0.0f;
    float DrySeconds = 0.0f;
};

struct FMythicCropQualityInputs {
    float WetUptimeFraction = 0.0f;
    bool bFertilized = false;
    bool bGraveEssence = false;
    float PollinationMagnitude = 0.0f;
    bool bSeasonMatch = false;
    int32 FarmingLevel = 0;
};

/** What players do at a farm plot or a beehive. Each action sets its own key, range and words. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFarmActions {
    GENERATED_BODY()

    /** Puts a carried seed into bare soil. It says why when the player has none that can grow now. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Plant;

    /** Fills the soil of a growing crop with water. It is unavailable while the soil is wet. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Water;

    /** Uses up a carried fertilizer for better produce. Players see it only while they carry some. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Fertilize;

    /** Buries a nearby body in bare soil, which feeds the next crop. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Bury;

    /** Takes the produce of a grown crop and leaves bare soil. Players see it once the crop is ripe. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Harvest;

    /** Takes the compost of a crop that died of drought and leaves bare soil. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Clear;

    /** Takes all honey from a beehive. It is unavailable while the hive is empty. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Farm Actions")
    TSoftObjectPtr<UMythicContextActionDefinition> Collect;

    /** Calls Visit with the name of each action and the action. */
    void ForEach(TFunctionRef<void(const TCHAR*, const TSoftObjectPtr<UMythicContextActionDefinition>&)> Visit) const {
        Visit(TEXT("Plant"), Plant);
        Visit(TEXT("Water"), Water);
        Visit(TEXT("Fertilize"), Fertilize);
        Visit(TEXT("Bury"), Bury);
        Visit(TEXT("Harvest"), Harvest);
        Visit(TEXT("Clear"), Clear);
        Visit(TEXT("Collect"), Collect);
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFarmingConfig {
    GENERATED_BODY()

    /** The actions that players get at farm plots and beehives. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions")
    FMythicFarmActions Actions;

    /** Water that soil loses each second, where 1 is full. The default empties it in an hour. Raise it to make players water more often. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moisture", meta = (ClampMin = "0.0"))
    float MoistureDecayPerSecond = 1.0f / 3600.0f;

    /** Soil at or above this counts as wet, from 0 to 1. Time spent wet improves the produce. Raise it to ask for more careful watering. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moisture", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WetMoistureThreshold = 0.5f;

    /** Growing speed in dry soil, where 1 is full speed. Lower it to make watering speed up the harvest. A crop never stops growing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moisture", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DryGrowthSpeedMultiplier = 1.0f;

    /** Seconds of fully dry soil that kill a growing crop. Zero means that drought kills nothing. A dead crop still gives compost, and a ripe one never dies. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moisture", meta = (ClampMin = "0.0", Units = "s"))
    float WitherAfterDrySeconds = 0.0f;

    /** Lets rain fill the soil of every plot under open weather. Turn it off to make players water in any weather. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moisture")
    bool bRainRefillsMoisture = true;

    /** Players can water a crop once the moisture of its soil falls below this, from 0 to 1. Raise it to let them water more often. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moisture", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WaterBelowMoisture = 0.9f;

    /** Added chance of Fine produce for a crop whose soil was wet the whole time. Raise it to reward steady watering. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WetUptimeFineChanceBonus = 0.10f;

    /** Added chance of Pristine produce for a crop whose soil was wet the whole time. Raise it to reward steady watering. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float WetUptimePristineChanceBonus = 0.03f;

    /** Added chance of Fine produce for a fertilized crop. Raise it to make fertilizer worth more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float FertilizerFineChanceBonus = 0.10f;

    /** Added chance of Pristine produce for a fertilized crop. Raise it to make fertilizer worth more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float FertilizerPristineChanceBonus = 0.03f;

    /** Added chance of Fine produce for a crop that grows over a buried body. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float GraveEssenceFineChanceBonus = 0.10f;

    /** Added chance of Pristine produce for a crop that grows over a buried body. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float GraveEssencePristineChanceBonus = 0.05f;

    /** Added chance of Fine produce for each beehive within Hive Reach, up to the cap below. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PollinationFineChanceBonusPerMagnitude = 0.05f;

    /** Added chance of Pristine produce for each beehive within Hive Reach, up to the cap below. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PollinationPristineChanceBonusPerMagnitude = 0.02f;

    /** Beehives above this number add nothing more to a crop. Raise it to reward larger apiaries. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0"))
    float PollinationMagnitudeCap = 2.0f;

    /** Added chance of Fine produce for a crop harvested in its preferred season. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SeasonMatchFineChanceBonus = 0.05f;

    /** Added chance of Pristine produce for a crop harvested in its preferred season. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SeasonMatchPristineChanceBonus = 0.02f;

    /** Highest chance of Fine produce after all bonuses. Lower it to keep good produce uncertain for the best farmer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxFineChance = 0.60f;

    /** Highest chance of Pristine produce after all bonuses. Lower it to keep the best produce rare for the best farmer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quality", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MaxPristineChance = 0.30f;

    /** How far from a beehive crops profit from its bees, and the hive from different crops, in centimeters. Raise it for looser farms. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pollination", meta = (ClampMin = "0.0", Units = "cm"))
    float HiveReach = 1500.0f;

    /** Chance of one more unit of produce for each beehive within Hive Reach, up to the cap above. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pollination", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PollinationYieldBonusChancePerMagnitude = 0.10f;

    /** How close a body must lie to bare soil before players can bury it there, in centimeters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Burial", meta = (ClampMin = "100.0", Units = "cm"))
    float GraveburyRadius = 400.0f;

    /** How much raiders learn from each raid that a scarecrow turns away. Raise it to make them see through it sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scarecrow", meta = (ClampMin = "0.0"))
    float HabituationPerDeterredCheck = 1.0f;

    /** How much of that raiders forget each second. The default forgets one raid in half an hour. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scarecrow", meta = (ClampMin = "0.0"))
    float HabituationDecayPerSecond = 1.0f / 1800.0f;

    /** How much each raid they remember weakens a scarecrow. Zero keeps scarecrows at full strength forever. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scarecrow", meta = (ClampMin = "0.0"))
    float HabituationEffectFactor = 0.5f;

#if WITH_EDITOR
    /** Adds a message for each action that is missing. */
    void FindProblems(TArray<FText>& Problems) const;
#endif
};

struct FMythicFarmingRules {
    static bool CanPlantInSeason(const FGameplayTagContainer &AllowedSeasons, const FGameplayTag &CurrentSeason) {
        if (AllowedSeasons.IsEmpty() || !CurrentSeason.IsValid()) {
            return true;
        }
        return AllowedSeasons.HasTag(CurrentSeason);
    }

    static int32 ComputeHarvestYield(int32 BaseYield, int32 FarmingLevel, float BonusPerLevel, float Roll01) {
        if (BaseYield <= 0) {
            return 0;
        }
        const float Level = static_cast<float>(FMath::Max(0, FarmingLevel));
        const float Bonus = FMath::Max(0.0f, BonusPerLevel);
        const float Raw = static_cast<float>(BaseYield) * (1.0f + Level * Bonus);

        const float NearestInt = FMath::RoundToFloat(Raw);
        const float Scaled = FMath::IsNearlyEqual(Raw, NearestInt, KINDA_SMALL_NUMBER) ? NearestInt : Raw;

        const int32 Whole = FMath::FloorToInt(Scaled);
        const float Frac = Scaled - static_cast<float>(Whole);
        const float Roll = FMath::Clamp(Roll01, 0.0f, 1.0f);
        const int32 Extra = (Roll < Frac) ? 1 : 0;
        return FMath::Max(0, Whole + Extra);
    }

    static int32 PollinationBonusYield(float PollinationMagnitude, const FMythicFarmingConfig &Config, float Roll01) {
        const float Capped = FMath::Clamp(PollinationMagnitude, 0.0f, FMath::Max(0.0f, Config.PollinationMagnitudeCap));
        const float Chance = FMath::Clamp(Capped * FMath::Max(0.0f, Config.PollinationYieldBonusChancePerMagnitude), 0.0f, 1.0f);
        return (FMath::Clamp(Roll01, 0.0f, 1.0f) < Chance) ? 1 : 0;
    }

    static FMythicMoistureSample SampleMoistureWindow(float StartMoisture, float WindowSeconds, float DecayPerSecond,
                                                      float WetThreshold) {
        FMythicMoistureSample Out;
        const float M = FMath::Clamp(StartMoisture, 0.0f, 1.0f);
        const float Gap = FMath::Max(0.0f, WindowSeconds);
        const float Decay = FMath::Max(0.0f, DecayPerSecond);
        const float Threshold = FMath::Clamp(WetThreshold, 0.0f, 1.0f);

        if (Decay <= 0.0f) {
            Out.NewMoisture = M;
            Out.WetSeconds = (M >= Threshold) ? Gap : 0.0f;
            Out.DrySeconds = (M <= 0.0f) ? Gap : 0.0f;
            return Out;
        }

        Out.NewMoisture = FMath::Clamp(M - Decay * Gap, 0.0f, 1.0f);
        Out.WetSeconds = FMath::Clamp((M - Threshold) / Decay, 0.0f, Gap);
        const float SecondsToZero = M / Decay;
        Out.DrySeconds = FMath::Clamp(Gap - SecondsToZero, 0.0f, Gap);
        return Out;
    }

    static constexpr float MinGrowthSpeed = 0.05f;
    static float GrowthTimeScale(float Moisture01, float DryGrowthSpeedMultiplier) {
        const float Dry = FMath::Clamp(DryGrowthSpeedMultiplier, 0.0f, 1.0f);
        const float Speed = FMath::Lerp(Dry, 1.0f, FMath::Clamp(Moisture01, 0.0f, 1.0f));
        return FMath::Clamp(Speed, MinGrowthSpeed, 1.0f);
    }

    static bool WitherCheck(float DryStreakSeconds, float WitherAfterDrySeconds) {
        return WitherAfterDrySeconds > 0.0f && DryStreakSeconds >= WitherAfterDrySeconds;
    }

    static float WetUptimeFraction(float WetSeconds, float GrowSeconds) {
        return (GrowSeconds > 0.0f) ? FMath::Clamp(WetSeconds / GrowSeconds, 0.0f, 1.0f) : 0.0f;
    }

    static EMythicYieldQuality ComputeCropQuality(const FMythicCropQualityInputs &In, const FMythicYieldQualityRules &QualityRules,
                                                  const FMythicFarmingConfig &Config, float Roll01) {
        const float Wet = FMath::Clamp(In.WetUptimeFraction, 0.0f, 1.0f);
        const float Poll = FMath::Clamp(In.PollinationMagnitude, 0.0f, FMath::Max(0.0f, Config.PollinationMagnitudeCap));

        float FineChance = FMythicYieldQuality::FineChanceAtLevel(QualityRules, In.FarmingLevel);
        FineChance += Wet * FMath::Max(0.0f, Config.WetUptimeFineChanceBonus);
        FineChance += In.bFertilized ? FMath::Max(0.0f, Config.FertilizerFineChanceBonus) : 0.0f;
        FineChance += In.bGraveEssence ? FMath::Max(0.0f, Config.GraveEssenceFineChanceBonus) : 0.0f;
        FineChance += Poll * FMath::Max(0.0f, Config.PollinationFineChanceBonusPerMagnitude);
        FineChance += In.bSeasonMatch ? FMath::Max(0.0f, Config.SeasonMatchFineChanceBonus) : 0.0f;
        FineChance = FMath::Clamp(FineChance, 0.0f, FMath::Clamp(Config.MaxFineChance, 0.0f, 1.0f));

        float PristineChance = FMythicYieldQuality::PristineChanceAtLevel(QualityRules, In.FarmingLevel);
        PristineChance += Wet * FMath::Max(0.0f, Config.WetUptimePristineChanceBonus);
        PristineChance += In.bFertilized ? FMath::Max(0.0f, Config.FertilizerPristineChanceBonus) : 0.0f;
        PristineChance += In.bGraveEssence ? FMath::Max(0.0f, Config.GraveEssencePristineChanceBonus) : 0.0f;
        PristineChance += Poll * FMath::Max(0.0f, Config.PollinationPristineChanceBonusPerMagnitude);
        PristineChance += In.bSeasonMatch ? FMath::Max(0.0f, Config.SeasonMatchPristineChanceBonus) : 0.0f;
        PristineChance = FMath::Clamp(PristineChance, 0.0f, FMath::Clamp(Config.MaxPristineChance, 0.0f, 1.0f));

        const float Roll = FMath::Clamp(Roll01, 0.0f, 1.0f);
        if (Roll < PristineChance) {
            return EMythicYieldQuality::Pristine;
        }
        if (Roll < PristineChance + FineChance) {
            const EMythicYieldQuality FineFloor = FMythicYieldQuality::MasteryFloor(QualityRules, In.FarmingLevel, EMythicYieldQuality::Common);
            return FMythicYieldQuality::TierFromIndex(FMath::Max(
                FMythicYieldQuality::TierIndex(EMythicYieldQuality::Fine),
                FMythicYieldQuality::TierIndex(FineFloor)));
        }
        const EMythicYieldQuality Floor = FMythicYieldQuality::MasteryFloor(QualityRules, In.FarmingLevel, EMythicYieldQuality::Common);
        return Floor;
    }

    static float HabituationAtTime(float Deposits, double LastTime, double Now, float DecayPerSecond) {
        const double Gap = FMath::Max(0.0, Now - LastTime);
        return FMath::Max(0.0f, Deposits - FMath::Max(0.0f, DecayPerSecond) * static_cast<float>(Gap));
    }

    static float DeterrenceEffectiveness(float TotalMagnitude, float HabituationDeposits, float HabituationEffectFactor) {
        const float Mag = FMath::Max(0.0f, TotalMagnitude);
        const float Deposits = FMath::Max(0.0f, HabituationDeposits);
        const float Factor = FMath::Max(0.0f, HabituationEffectFactor);
        return Mag / (1.0f + Deposits * Factor);
    }
};
