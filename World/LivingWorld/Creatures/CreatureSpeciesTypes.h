
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "CreatureSpeciesTypes.generated.h"

class UMythicEntityIdentityDefinition;
class UItemDefinition;
class AMythicNPCCharacter;

UENUM(BlueprintType)
enum class EMythicCreatureHabitat : uint8 {
    Wild,
    Domestic
};

USTRUCT(BlueprintType)
struct FMythicCreatureHarvestYield {
    GENERATED_BODY()

    /** Material with one Yield Quality fragment. The server grades each stack when a player skins this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Hunting")
    TObjectPtr<UItemDefinition> Item;

    /** Base units per carcass from one to Max Skinning Quantity in Mythic Items. Raise to grant more before bonuses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Hunting", meta = (ClampMin = "1"))
    int32 Quantity = 1;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCreatureSpeciesRow : public FTableRowBase {
    GENERATED_BODY()

    /** Unique compact index for ecology and network rows. Zero is reserved for the kind used by roles. Saves use the tag. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    uint8 SpeciesId = 0;

    /** Unique kind tag used for Mass, Decision and the bestiary. A child kind inherits its parent's relation rules. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity", meta = (Categories = "Npc.Kind"))
    FGameplayTag SpeciesTag;

    /** Player-facing localized species name used when the viewer has not learned an individual creature's name. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    FText DisplayName;

    /**
     * Explicit public species/cover identity used by contextual presentation. SpeciesTag remains canonical ecology
     * truth; leaving this empty presents a generic creature until the viewer learns more.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Presentation")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> PublicIdentityDefinition;

    /** Actor class used when this species is embodied. A species without one stays Mass-only. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Presentation")
    TSoftClassPtr<AMythicNPCCharacter> EmbodimentClass;

    /** Domestic species stock settlement livestock anchors instead of spawning by Biome. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Habitat")
    EMythicCreatureHabitat Habitat = EMythicCreatureHabitat::Wild;

    /** Population maintained at a livestock anchor that accepts this species. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Habitat", meta = (ClampMin = "0"))
    uint8 DomesticAnimalsPerAnchor = 2;

    /** Biome this species inhabits. The spawner only considers species whose Biome matches the cell's biome. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    EMythicBiome Biome = EMythicBiome::Plains;

    /** Base aggression [0,1] copied into FMythicCreatureFragment.BaseAggression (herbivores low, predators high). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BaseAggression = 0.0f;

    /** If true, spawns as a pack/herd (PackId allocated, MinPackSize..MaxPackSize members). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    bool bIsPackAnimal = false;

    /** Cells within which this creature gets its territorial aggression boost (copied to FMythicCreatureFragment). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0"))
    uint8 DefaultTerritorialRadius = 2;

    /** Minimum separation of homes of this kind in territory cells, at least one. Increase for wider gaps between groups in the same biome. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Habitat", meta = (ClampMin = "1"))
    int32 HomeSpacingCells = 1;

    /** Game days before a lost member can be replaced, above zero. Increase to keep wild homes or settlement herds depleted longer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Habitat", meta = (ClampMin = "0.001"))
    float RecoveryDays = 1.f;

    /** Odds of a suitable home being occupied, above zero. One gives an even chance. Higher values also favour this kind in encounters. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Habitat", meta = (ClampMin = "0.0"))
    float SpawnWeight = 1.0f;

    /** Minimum pack/herd size (inclusive). Ignored when bIsPackAnimal is false (treated as 1). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "1"))
    uint8 MinPackSize = 1;

    /** Maximum pack/herd size (inclusive). Ignored when bIsPackAnimal is false (treated as 1). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "1"))
    uint8 MaxPackSize = 1;

    /** Nearby carrion increases the odds of occupying an available home. It cannot replace a lost member early. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Habitat")
    bool bIsScavenger = false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Hunting")
    TArray<FMythicCreatureHarvestYield> HarvestYields;
};
