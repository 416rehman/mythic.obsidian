
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPtr.h"
#include "World/LivingWorld/Pressure/MythicTags_Pressure.h"
#include "MythicApexHuntRules.generated.h"

class UItemDefinition;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicApexHuntSpecies {
    GENERATED_BODY()

    /** Codex key used to qualify and complete the hunt. Choose the species page whose knowledge and kill record should count. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex", meta = (Categories = "Codex.Bestiary"))
    FGameplayTag BestiaryKey;

    /** Wild kind the player can track and kill. Choose a kind with the same Bestiary entry or clear to disable this hunt. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex", meta = (Categories = "Npc.Kind"))
    FGameplayTag Kind;

    /** Regional channel shared by kills and hunt availability. Select a species channel for local pressure or clear to share general hunt pressure. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex", meta = (Categories = "Pressure.Hunt"))
    FGameplayTag HuntPressureChannel;

    /** Optional item awarded for a completed hunt. Set a definition to add a trophy or clear to leave the hunt loot only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex")
    TSoftObjectPtr<UItemDefinition> TrophyItem;

    /** Name shown in the hunt offer. Set the localised target name for the objective and journal. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex")
    FText SpeciesName;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicApexHuntConfig {
    GENERATED_BODY()

    /** Seconds between authority checks, at least 10. Raise to check less often or lower for faster responses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "10.0"))
    float CheckIntervalSeconds = 0.f;

    /** Hunting pressure above which offers stop, nonnegative. Raise to allow more hunting or lower for earlier protection. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "0.0"))
    float PopulationPressureThreshold = 0.f;

    /** Seconds between offers, zero or more. Raise to space hunts out or lower for more frequent offers. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "0.0"))
    float OfferCooldownSeconds = 0.f;

    /** Seconds before a hunt expires, at least 60. Raise to give more time or lower for a shorter pursuit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "60.0"))
    float OfferLifetimeSeconds = 0.f;

    /** Minimum hunt distance in cm, at least 1000. Raise to send the party farther afield or lower for a shorter journey. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "1000.0"))
    float SpawnMinDistance = 0.f;

    /** Maximum hunt distance in cm, at least the minimum. Raise for longer journeys or lower to keep targets nearer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "1000.0"))
    float SpawnMaxDistance = 0.f;

    /** Number of hunt clues, at least one. Raise for more trail markers or lower for sparser guidance. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "0"))
    int32 TrailNodeCount = 0;

    /** Kills needed for full bestiary knowledge, zero or more. Raise to delay offers or lower for earlier access. Zero uses the bestiary threshold. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "0"))
    int32 KillThresholdFullOverride = 0;

    /** Nonnegative local pressure added per kill, even without offers. Raise to close hunts sooner or lower to permit more hunting. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts", meta = (ClampMin = "0.0"))
    float HuntPressurePerKill = 0.f;

    /** One row per bestiary key. Add a row to make that hunt available or remove it to stop offers for that species. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Apex Hunts")
    TArray<FMythicApexHuntSpecies> Species;
};

struct FMythicApexHuntRules {
    static FGameplayTag PressureChannel(const FMythicApexHuntSpecies *Row) {
        return Row && Row->HuntPressureChannel.IsValid() ? Row->HuntPressureChannel : TAG_Pressure_Hunt.GetTag();
    }

    static bool ShouldOfferApexHunt(bool bMasterEnabled, bool bKnowledgeFull, float HuntPressure, float PopulationThreshold,
                                    bool bOfferActiveForSpecies, double SecondsSinceLastOffer, float CooldownSeconds) {
        if (!bMasterEnabled || !bKnowledgeFull || bOfferActiveForSpecies) {
            return false;
        }
        if (PopulationThreshold > 0.0f && HuntPressure >= PopulationThreshold) {
            return false;
        }
        if (SecondsSinceLastOffer >= 0.0 && SecondsSinceLastOffer < FMath::Max(0.0f, CooldownSeconds)) {
            return false;
        }
        return true;
    }
};
