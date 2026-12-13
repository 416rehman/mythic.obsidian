#pragma once

#include "CoreMinimal.h"
#include "World/Death/MythicCorpseTypes.h"
#include "MythicCorpseHazard.generated.h"

USTRUCT()
struct FMythicCorpseHazardConfig {
    GENERATED_BODY()

    /** First contagious stage from Fresh through Skeletal. Choose an earlier stage for earlier exposure or a later one to give the party more time to bury bodies. */
    UPROPERTY(EditAnywhere, Category = "Disease")
    EMythicDecompStage DiseaseStartStage = EMythicDecompStage::Fresh;

    /** Disease reach in centimetres. Raise to expose more pawns or lower to narrow the aura. Zero disables exposure. */
    UPROPERTY(EditAnywhere, Category = "Disease", meta = (ClampMin = "0", Units = "cm"))
    float DiseaseRadius = 0;

    /** Disease severity units gained per contagious stage. Raise for stronger GAS penalties or lower to weaken them. Zero disables disease. */
    UPROPERTY(EditAnywhere, Category = "Disease", meta = (ClampMin = "0"))
    float DiseaseSeverityPerStage = 0;

    /** Power points removed per severity unit. Raise to weaken attacks more or lower to preserve damage. Zero leaves power unchanged. */
    UPROPERTY(EditAnywhere, Category = "Disease", meta = (ClampMin = "0"))
    float DiseasePowerMalusPerSeverity = 0;

    /** Health per second removed per severity unit. Raise to slow healing further or lower to ease recovery. Zero leaves regeneration unchanged. */
    UPROPERTY(EditAnywhere, Category = "Disease", meta = (ClampMin = "0"))
    float DiseaseHealthRegenMalusPerSeverity = 0;

    /** Duration in Clock sampling intervals, above zero. Raise to stay sick longer after leaving the aura or lower for faster recovery. */
    UPROPERTY(EditAnywhere, Category = "Disease", meta = (ClampMin = "0"))
    float DiseaseDurationIntervals = 0;

    /** Required unique SetByCaller name for the negative power change. It must match the disease Gameplay Effect. */
    UPROPERTY(EditAnywhere, Category = "Disease")
    FName PowerMagnitude;

    /** Required unique SetByCaller name for the negative health regeneration change. It must match the disease Gameplay Effect. */
    UPROPERTY(EditAnywhere, Category = "Disease")
    FName RegenMagnitude;

    /** Required unique SetByCaller name for disease duration in seconds. It must match the disease Gameplay Effect. */
    UPROPERTY(EditAnywhere, Category = "Disease")
    FName DurationMagnitude;

    /** Settlement penalty radius in centimetres. Raise to include more unburied bodies or lower to restrict the affected area. Zero disables the penalty. */
    UPROPERTY(EditAnywhere, Category = "Sanitation", meta = (ClampMin = "0", Units = "cm"))
    float SanitationRadius = 0;

    /** Morale points lost per fresh body at the settlement centre. Raise to make burial more important or lower to reduce the penalty. Zero removes it. */
    UPROPERTY(EditAnywhere, Category = "Sanitation", meta = (ClampMin = "0"))
    float SanitationPerFreshCorpse = 0;

    /** Scavenger attraction multiplier across all decay stages. Raise to draw more scavengers or lower for fewer. Zero disables the lure. */
    UPROPERTY(EditAnywhere, Category = "Carrion", meta = (ClampMin = "0"))
    float CarrionAttractPerStage = 0;

    /** Scavenger lure weights, at least zero, in Fresh, Bloated, Decayed and Skeletal order. Raise a weight to favour that stage or lower it to draw fewer scavengers. */
    UPROPERTY(EditAnywhere, Category = "Carrion", meta = (ClampMin = "0"))
    FVector4f CarrionProfile = FVector4f(0, 0, 0, 0);

    /** Maximum contagious bodies sampled per Clock interval, at least one. Raise to refresh more auras or lower to reduce authority overlap work. */
    UPROPERTY(EditAnywhere, Category = "Budget", meta = (ClampMin = "1"))
    int32 MaxDiseaseCorpsesPerTick = 0;

    /** Maximum distinct GAS recipients per body per interval, at least one. Raise to affect larger crowds or lower to cap effect work. */
    UPROPERTY(EditAnywhere, Category = "Budget", meta = (ClampMin = "1"))
    int32 MaxDiseaseTargetsPerCorpse = 0;

    /** Live body limit on the server. Raise for more persistent corpses or lower to evict the oldest unlocked bodies sooner. Zero removes the limit. */
    UPROPERTY(EditAnywhere, Category = "Budget", meta = (ClampMin = "0"))
    int32 MaxActiveCorpses = 0;
};

struct FMythicCorpseHazardRules {
    static constexpr int32 MaxStageInt = static_cast<int32>(EMythicDecompStage::Skeletal);

    static float SanitationPenalty(int32 DecompStageInt, float DistanceToSettlement, const FMythicCorpseHazardConfig &Cfg) {
        if (Cfg.SanitationRadius <= 0.0f) {
            return 0.0f;
        }
        const int32 Stage = FMath::Clamp(DecompStageInt, 0, MaxStageInt);
        const float Dist = FMath::Max(0.0f, DistanceToSettlement);

        const float DistanceFactor = FMath::Clamp(1.0f - (Dist / Cfg.SanitationRadius), 0.0f, 1.0f);

        const float StageFactor = static_cast<float>(MaxStageInt + 1 - Stage) / static_cast<float>(MaxStageInt + 1);

        return FMath::Max(0.0f, Cfg.SanitationPerFreshCorpse) * StageFactor * DistanceFactor;
    }

    static float DiseaseSeverity(int32 DecompStageInt, const FMythicCorpseHazardConfig &Cfg) {
        const int32 Stage = FMath::Clamp(DecompStageInt, 0, MaxStageInt);
        const int32 StartStage = FMath::Clamp(static_cast<int32>(Cfg.DiseaseStartStage), 0, MaxStageInt);
        if (Stage < StartStage) {
            return 0.0f;
        }
        const int32 StagesInto = (Stage - StartStage) + 1;
        return FMath::Max(0.0f, Cfg.DiseaseSeverityPerStage) * static_cast<float>(StagesInto);
    }

    static bool ShouldEmitDisease(int32 DecompStageInt, const FMythicCorpseHazardConfig &Cfg) {
        return DiseaseSeverity(DecompStageInt, Cfg) > 0.0f;
    }

    static float CarrionAttractiveness(int32 DecompStageInt, const FMythicCorpseHazardConfig &Cfg) {
        const int32 Stage = FMath::Clamp(DecompStageInt, 0, MaxStageInt);
        return FMath::Max(0.f, Cfg.CarrionAttractPerStage) * FMath::Max(0.f, Cfg.CarrionProfile[Stage]);
    }

    static bool ShouldEvictForCap(int32 LiveCount, int32 MaxActive) {
        return MaxActive > 0 && LiveCount > MaxActive;
    }

    template <typename FReadAge>
    static int32 PickEvictIndex(int32 Count, FReadAge &&EligibleAge) {
        int32 Best = INDEX_NONE;
        float Oldest = -1.f;
        for (int32 Index = 0; Index < Count; ++Index) {
            const float Age = EligibleAge(Index);
            if (Age > Oldest) {
                Oldest = Age;
                Best = Index;
            }
        }
        return Best;
    }
};
