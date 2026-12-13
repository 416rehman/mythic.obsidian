
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Containers/ArrayView.h"
#include "MythicWeatherCombatRules.generated.h"

USTRUCT(BlueprintType)
struct FMythicWeatherDamageMod {
    GENERATED_BODY()

    /** Weather this row is live under. The CURRENT weather matches when it equals this tag or is a child of it
     *  (author Environment.Weather.Rain for rain only, or Environment.Weather to hit every weather). Invalid = row inert. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weather Combat", meta = (Categories = "Environment.Weather"))
    FGameplayTag WeatherTag;

    /** Which skill facet, source tag or status intent the hit needs. A parent includes its children.
     * Leave empty to affect every hit in this weather. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weather Combat")
    FGameplayTag DamageTypeTag;

    /** Damage multiplier applied when this row matches (0.75 = -25%, 1.25 = +25%). Matching rows MULTIPLY together.
     *  Clamped non-negative at resolve time. 1.0 = no damage change (a row can exist only for its AddStatusTag). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weather Combat", meta = (ClampMin = "0.0"))
    float Multiplier = 1.0f;

    /** Granted state of a status with buildup. The first matching row with a state adds one proc of buildup.
     * Leave empty for a damage adjustment alone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weather Combat", meta = (Categories = "GAS.Debuff"))
    FGameplayTag AddStatusTag;
};

USTRUCT(BlueprintType)
struct FMythicWeatherCombatConfig {
    GENERATED_BODY()

    /** Combat checks rows in order. Leave empty to keep damage and buildup independent of the weather. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weather Combat")
    TArray<FMythicWeatherDamageMod> Mods;

    bool IsConfigured() const { return Mods.Num() > 0; }
};

struct FMythicGameplayEffectContext;

struct FMythicWeatherCombatRules {
    struct FResult {
        float Multiplier = 1.f;
        FGameplayTag StatusBonus;
    };

    static MYTHIC_API FResult Resolve(TConstArrayView<FMythicWeatherDamageMod> Mods, FGameplayTag Weather,
                                      const FGameplayTagContainer *Tags, const FMythicGameplayEffectContext *Intents = nullptr);
};
