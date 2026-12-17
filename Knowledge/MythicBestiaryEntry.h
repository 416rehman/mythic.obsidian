
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Knowledge/MythicCodexTypes.h"
#include "Itemization/MythicDataAsset.h"
#include "MythicBestiaryEntry.generated.h"

class UTexture2D;

UCLASS(BlueprintType)
class MYTHIC_API UMythicBestiaryEntry : public UMythicDataAsset {
    GENERATED_BODY()

public:
    /** Kills and sightings use the page selected by the NPC’s kind or assignment. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity", meta = (Categories = "Codex.Bestiary"))
    FGameplayTag CodexKey;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity")
    FText DisplayName;

    /** Field notes revealed when this page reaches Basic. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity", meta = (MultiLine = true))
    FText Lore;

    // Sighted-tier art: the mystery silhouette shown before the player has killed enough for the real portrait.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Art")
    TSoftObjectPtr<UTexture2D> Silhouette;

    // Basic-tier art: the full portrait.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Art")
    TSoftObjectPtr<UTexture2D> Portrait;

    // Authored combat intel — revealed at FULL tier only (FMythicBestiaryRules::RevealsResistances). Authored (not
    // derived from live GEs) so the codex shows the designed identity of the archetype, not a snapshot of one spawn.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Intel", meta = (Categories = "DamageType"))
    FGameplayTagContainer Resistances;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Intel", meta = (Categories = "DamageType"))
    FGameplayTagContainer Weaknesses;

    // "Known to carry ..." hint — revealed at Basic tier.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Intel", meta = (MultiLine = true))
    FText DropHint;

    /** Kills required for lore and drop hints, starting at one. Raise for a longer investigation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thresholds", meta = (ClampMin = "1"))
    int32 KillThresholdBasic = 1;

    /** Kills required for combat details, recipes and hunts. Raise to delay mastery. Must be at least the Basic threshold. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thresholds", meta = (ClampMin = "1"))
    int32 KillThresholdFull = 10;

    EMythicCodexTier Tier(const FMythicBestiaryRecord &Record) const {
        return FMythicBestiaryRules::TierForKills(Record.KillCount, Record.bEncountered, KillThresholdBasic, KillThresholdFull);
    }

    FGameplayTag MasteryTag() const;
};
