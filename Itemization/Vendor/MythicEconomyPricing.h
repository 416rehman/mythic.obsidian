
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/LivingWorldTypes.h"

#include "MythicEconomyPricing.generated.h"

USTRUCT(BlueprintType)
struct FMythicEconomyPricingParams {
    GENERATED_BODY()

    /** How strongly scarcity moves prices, from zero. At 0.4, goods cost 40% more in a town whose stores are empty than in one with healthy stores. Zero gives every town the same prices. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prices", meta = (ClampMin = "0.0"))
    float Elasticity = 0.0f;

    /** The lowest share of the usual price that plenty can lead to, above zero. Lower it to make goods cheap where they are made, and trade between towns pay more. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prices", meta = (ClampMin = "0.0"))
    float MinBand = 0.75f;

    /** The highest multiple of the usual price that scarcity can lead to, from one. Raise it to make a famine dearer for everybody and more profitable for whoever brings food. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prices", meta = (ClampMin = "0.0"))
    float MaxBand = 1.5f;

    /** Units in store that count as healthy, from one up to Max Reserve. Fewer make goods dearer, more make them cheaper. Raise it to make every town feel poorer. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prices", meta = (ClampMin = "1.0"))
    float ReserveReference = 100.0f;
};

struct FMythicEconomyPricing {
    /** Hunger, production and trade all end up in the stores, so the stores alone set the price. */
    static float ComputeScarcityMultiplier(float InStore, const FMythicEconomyPricingParams &Params) {
        if (Params.Elasticity <= 0.f) return 1.f;
        const float Healthy = FMath::Max(Params.ReserveReference, 1.f);
        return FMath::Clamp(1.f + Params.Elasticity * (Healthy - InStore) / Healthy, Params.MinBand, Params.MaxBand);
    }

    static float ApplyLocalSellPressure(float BaseMultiplier, float RecentPlayerSellUnits, float PressurePerUnit, float FloorMult) {
        if (PressurePerUnit <= 0.0f || RecentPlayerSellUnits <= 0.0f || BaseMultiplier <= FloorMult) {
            return BaseMultiplier;
        }
        const float DecayFactor = FMath::Exp(-PressurePerUnit * RecentPlayerSellUnits);
        return FloorMult + (BaseMultiplier - FloorMult) * DecayFactor;
    }

    static TOptional<EMythicResourceType> ResourceForItem(const FGameplayTagContainer &ItemTypeTags,
                                                          const TMap<FGameplayTag, EMythicResourceType> &Map) {
        if (ItemTypeTags.IsEmpty() || Map.Num() == 0) {
            return {};
        }
        for (const FGameplayTag &Tag : ItemTypeTags) {
            if (const EMythicResourceType *Found = Map.Find(Tag)) {
                if (*Found != EMythicResourceType::COUNT) {
                    return *Found;
                }
            }
        }
        for (const TPair<FGameplayTag, EMythicResourceType> &Pair : Map) {
            if (Pair.Value != EMythicResourceType::COUNT && ItemTypeTags.HasTag(Pair.Key)) {
                return Pair.Value;
            }
        }
        return {};
    }
};
