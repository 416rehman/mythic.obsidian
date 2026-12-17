#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "MythicSkinningRules.generated.h"

USTRUCT(BlueprintType)
struct FMythicKillContext {
    GENERATED_BODY()

    /** The killing blow was a critical hit (the clean-kill marker — a precise shot preserves the pelt). */
    UPROPERTY(BlueprintReadWrite, SaveGame, Category = "Hunting")
    bool bCriticalKill = false;

    /** A fatal status supplies its type and granted state. A direct hit supplies its origin, action and hit tags. */
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Hunting")
    FGameplayTagContainer CauseTags;

    /** Excess lethal damage as a fraction of the victim's max health ((KillingBlow - RemainingHealth) / MaxHealth).
     *  0 = an exact kill; >= the config botch fraction = the carcass was obliterated. */
    UPROPERTY(BlueprintReadWrite, SaveGame, Category = "Hunting")
    float OverkillFraction = 0.0f;

    /** Number of strikes that removed health during the victim's current life, including a lethal strike. */
    UPROPERTY(BlueprintReadWrite, SaveGame, Category = "Hunting")
    int32 HitsTaken = 0;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPeltQualityConfig {
    GENERATED_BODY()

    /** Each matching cause adds one damage mark to a carcass. Adding a tag makes that cause more likely to ruin a hide. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pelt Quality")
    FGameplayTagContainer DamagingCauses;

    /** Any matching cause rules out the clean-kill bonus. Adding a tag prevents those kills from starting at Fine. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pelt Quality")
    FGameplayTagContainer TornCauses;

    /** Strikes before a hide earns a damage mark, at least one. Raise to forgive more strikes or lower for stricter grading. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pelt Quality", meta = (ClampMin = "1"))
    int32 MessyHitsThreshold = 0;

    /** Excess damage as a nonnegative fraction of maximum health. Raise to tolerate stronger killing blows before a mark. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pelt Quality", meta = (ClampMin = "0.0"))
    float OverkillBotchFraction = 0.f;

    /** Damage marks needed to force Ragged quality, at least one. A higher limit keeps more hides eligible for upgrades. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pelt Quality", meta = (ClampMin = "1"))
    int32 BotchScoreForRagged = 0;

    /** Highest strike count eligible for a clean kill, zero or more. Lower to reserve Fine hides for fewer strikes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pelt Quality", meta = (ClampMin = "0"))
    int32 CleanKillMaxHits = 0;
};

struct FMythicSkinningRules {
    static float ComputeSkinXpReward(float BaseXp, int32 SkinnerLevel, int32 NoGainAtOrAboveLevel) {
        if (BaseXp <= 0.0f) {
            return 0.0f;
        }
        if (NoGainAtOrAboveLevel > 0 && SkinnerLevel >= NoGainAtOrAboveLevel) {
            return 0.0f;
        }
        return BaseXp;
    }

    static int64 ComputeYieldCount(int32 BaseCount, int32 ProficiencyLevel, int32 Tier, int32 LevelsPerUnit, int32 UnitsPerTier) {
        const int64 Bonus = LevelsPerUnit > 0 ? FMath::Max(0, ProficiencyLevel) / LevelsPerUnit : 0;
        const int64 Ranks = FMath::Max(1, Tier) - 1;
        return FMath::Max(0, BaseCount) + Bonus + Ranks * FMath::Max(0, UnitsPerTier);
    }

    static TArray<int32> RollYield(int32 NumAvailable, int32 Count, FRandomStream &Rng) {
        TArray<int32> Out;
        if (NumAvailable <= 0 || Count <= 0) {
            return Out;
        }
        const int32 Take = FMath::Min(Count, NumAvailable);
        TArray<int32> Pool;
        Pool.SetNumUninitialized(NumAvailable);
        for (int32 i = 0; i < NumAvailable; ++i) {
            Pool[i] = i;
        }
        Out.Reserve(Take);
        for (int32 i = 0; i < Take; ++i) {
            const int32 j = Rng.RandRange(i, NumAvailable - 1);
            Pool.Swap(i, j);
            Out.Add(Pool[i]);
        }
        return Out;
    }


    static int32 BotchScore(const FMythicKillContext &Ctx, const FMythicPeltQualityConfig &Config) {
        int32 Score = 0;
        for (const auto Cause : Config.DamagingCauses) {
            if (Ctx.CauseTags.HasTag(Cause)) ++Score;
        }
        Score += (Ctx.OverkillFraction >= FMath::Max(0.0f, Config.OverkillBotchFraction)) ? 1 : 0;
        Score += (Ctx.HitsTaken >= FMath::Max(1, Config.MessyHitsThreshold)) ? 1 : 0;
        return Score;
    }

    static EMythicYieldQuality BaseTierForKill(const FMythicKillContext &Ctx, const FMythicPeltQualityConfig &Config) {
        const int32 Score = BotchScore(Ctx, Config);
        if (Score >= FMath::Max(1, Config.BotchScoreForRagged)) {
            return EMythicYieldQuality::Ragged;
        }
        if (Score == 0 && !Ctx.CauseTags.HasAny(Config.TornCauses) && Ctx.bCriticalKill && Ctx.HitsTaken <= FMath::Max(0, Config.CleanKillMaxHits)) {
            return EMythicYieldQuality::Fine;
        }
        return EMythicYieldQuality::Common;
    }

    static int32 DecompPenaltyTiers(EMythicDecompStage Stage) {
        return static_cast<int32>(Stage);
    }

    static EMythicYieldQuality ResolveQuality(const FMythicKillContext &Ctx, EMythicDecompStage DecompStage, int32 HuntingLevel,
                                              const FMythicYieldQualityRules &YieldRules, const FMythicPeltQualityConfig &Config,
                                              float Rand01) {
        const EMythicYieldQuality Base = BaseTierForKill(Ctx, Config);
        if (Base == EMythicYieldQuality::Ragged) {
            return EMythicYieldQuality::Ragged;
        }
        const EMythicYieldQuality Rolled = FMythicYieldQuality::RollQuality(YieldRules, Rand01, HuntingLevel,
 EMythicYieldQuality::Ragged,
 Base);
        const int32 Penalized = FMythicYieldQuality::TierIndex(Rolled) - DecompPenaltyTiers(DecompStage);
        return FMythicYieldQuality::TierFromIndex(Penalized);
    }
};

USTRUCT()
struct FMythicSkinningProgress {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    int32 Row = 0;

    UPROPERTY(SaveGame)
    int64 UnitsLeft = 0;

    UPROPERTY(SaveGame)
    int32 HuntingLevel = 0;

    UPROPERTY(SaveGame)
    EMythicYieldQuality Quality = EMythicYieldQuality::Common;

    int32 TakeStack(int64 RowTotal, int32 StackSize) {
        if (!UnitsLeft) UnitsLeft = RowTotal;
        const int32 Count = static_cast<int32>(FMath::Min<int64>(UnitsLeft, StackSize));
        UnitsLeft -= Count;
        if (!UnitsLeft) ++Row;
        return Count;
    }
};
