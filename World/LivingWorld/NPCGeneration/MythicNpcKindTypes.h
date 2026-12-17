#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "MythicNpcKindTypes.generated.h"

class UMythicEntityIdentityDefinition;
class UItemDefinition;
class AMythicNPCCharacter;
struct FMythicEntityId;
class UAnimSequenceTransformProviderData;
class UMaterialInterface;
class USkinnedMeshComponent;

UENUM(BlueprintType)
enum class EMythicNpcHabitat : uint8 {
    Wild,
    Domestic,
    Scheduled
};

USTRUCT(BlueprintType)
struct FMythicNpcHarvestYield {
    GENERATED_BODY()

    /** Material with one Yield Quality fragment. The server grades each stack when a player skins this NPC. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Hunting")
    TObjectPtr<UItemDefinition> Item;

    /** Base units per carcass starting at one. Raise to grant more before bonuses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Hunting", meta = (ClampMin = "1"))
    int32 Quantity = 1;

    /** Hunting levels needed for one extra unit of this material. Zero omits the skill bonus. Raise for slower gains. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Hunting", meta = (ClampMin = "0"))
    int32 LevelsPerUnit = 0;

    /** Extra units per combat tier above Normal. Raise for larger hauls from stronger NPCs or leave at zero for fixed tier yields. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "Hunting", meta = (ClampMin = "0"))
    int32 UnitsPerTier = 0;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcProfile {
    GENERATED_BODY()

    uint32 KindSeed = 0;
    void RefreshSeed();

    /** Unique kind tag used for Mass, Decision and the bestiary. A child kind inherits its parent's relation rules. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity", meta = (Categories = "Npc.Kind"))
    FGameplayTag KindTag;

    /** Name shown on the NPC label until the viewer learns a personal name. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    FText DisplayName;

    /** Cover shown to strangers. Scheduled roles can provide their own public identity. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Presentation")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> PublicIdentityDefinition;

    /** Character class used to validate the combat setup of a scheduled kind. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Presentation")
    TSoftClassPtr<AMythicNPCCharacter> EmbodimentClass;

    /** Wild kinds occupy biome homes. Domestic kinds use livestock anchors. Scheduled kinds follow roles. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Habitat")
    EMythicNpcHabitat Habitat = EMythicNpcHabitat::Wild;

    /** Number of NPCs at an eligible livestock anchor. Increase it to grow the herd. Zero disables this source. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Habitat", meta = (ClampMin = "0"))
    uint8 StockPerAnchor = 2;

    /** Wild homes can form only in the selected biome. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    EMythicBiome Biome = EMythicBiome::Plains;

    /** Aggression before territory or competition, from zero to one. Higher values make an NPC more willing to fight. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BaseAggression = 0.0f;

    /** Use the pack size range for each home and link the members so they can share alarm. Leave off for solitary NPCs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    bool bFormsPacks = false;

    /** Territory radius in cells. Higher values extend the aggression bonus farther from home. Zero covers the home cell. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "0"))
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

    /** Fewest members at a pack home, at least one. Raise this to make small packs less common. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "1"))
    uint8 MinPackSize = 1;

    /** Most members at a pack home, at least the minimum. Higher values allow larger groups. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "1"))
    uint8 MaxPackSize = 1;

    /** Nearby carrion increases the odds of occupying an available home. It cannot replace a lost member early. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Habitat")
    bool bIsScavenger = false;

    /** Materials available after skinning this kind. Each entry uses the victim’s harvest quality. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Hunting")
    TArray<FMythicNpcHarvestYield> HarvestYields;
};

UENUM(BlueprintType)
enum class EMythicNpcAge : uint8 {
    Young,
    Adult,
    Older
};

USTRUCT(BlueprintType)
struct FMythicNpcCoat {
    GENERATED_BODY()

    /** One material per mesh slot in rig order. A coat replaces all slots on the live NPC, mount and corpse. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    TArray<TObjectPtr<UMaterialInterface>> Materials;

    /** Optional alternate silhouette on this rig. Use the same sequence layout and locomotion as the base shape. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Appearance")
    TSoftObjectPtr<UAnimSequenceTransformProviderData> Shape;

    /** Relative chance of this coat. Raise it to see more of this look. Zero excludes it from random selection. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "0.0"))
    float Weight = 1.0f;
};

struct FMythicNpcIndividual {
    EMythicNpcAge Age = EMythicNpcAge::Adult;
    float BodyScale = 1.0f;
    float Temperament = 1.0f;
    uint8 CoatIndex = 0;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcVariation {
    GENERATED_BODY()

    /** Enable seeded age, scale, temperament and coat choices. Disable to keep every NPC at adult size with its base coat. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    bool bEnabled = false;

    /** Fraction born young, from 0 to 1. Raise for more small dependants and fewer adults. Leave room for the older fraction. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float YoungFraction = .20f;

    /** Fraction born older, from 0 to 1 minus the young fraction. Raising it replaces adults with older NPCs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float OlderFraction = .14f;

    /** Minimum and maximum size multipliers for young NPCs, both positive. Larger values increase reach, stride and collision size. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    FVector2D YoungScale = FVector2D(.76f, .89f);

    /** Minimum and maximum adult size multipliers, both positive. Larger adults take longer strides and need wider paths. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    FVector2D AdultScale = FVector2D(.94f, 1.07f);

    /** Minimum and maximum size multipliers for older NPCs, both positive. Raising either makes older NPCs larger and increases reach. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    FVector2D OlderScale = FVector2D(.97f, 1.10f);

    /** Minimum and maximum fight drive, both nonnegative. One is neutral. Higher values favour engaging over fleeing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    FVector2D Temperament = FVector2D(.82f, 1.18f);

    /** Relative chance of the default look. Raise for fewer variants. Zero leaves only the weighted coats. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind", meta = (ClampMin = "0.0"))
    float BaseCoatWeight = 2.0f;

    /** Alternate coats in saved order. Each weight competes with the base coat and all other variants. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind")
    TArray<FMythicNpcCoat> Coats;

    static uint32 IdentitySeed(const FMythicEntityId &Entity, uint32 KindSeed, TOptional<uint32> GenerationSeed = {});
    bool IsValid() const;
    FMythicNpcIndividual Roll(uint32 Seed) const;
    void ApplyCoat(USkinnedMeshComponent &Mesh, uint8 Index) const;

    const FMythicNpcCoat *FindCoat(uint8 Index) const {
        return Index > 0 && Coats.IsValidIndex(Index - 1) ? &Coats[Index - 1] : nullptr;
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicNpcPresentation {
    GENERATED_BODY()

    /** Shared Mass animation tracks for this body's mesh. Leave empty for a kind without a single-mesh view. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    TSoftObjectPtr<UAnimSequenceTransformProviderData> Provider;

    /** Walking speed in cm/s above both movement thresholds. Increasing it speeds up single-mesh NPCs and changes stride timing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Movement", meta = (ClampMin = "1.0"))
    float WalkSpeed = 140.0f;

    /** Running speed in cm/s, at least the walking speed and faster for a single mesh. Raise to cover more ground during a chase. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Movement", meta = (ClampMin = "1.0"))
    float RunSpeed = 320.0f;

    /** Yaw in degrees from the mesh's forward axis to its travel direction. Positive values turn the model clockwise viewed from above. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Movement")
    float MeshForwardYaw = 0.0f;

    /** Age, scale, temperament and coat ranges for this kind. The same identity repeats its choices when it returns. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kind|Variation")
    FMythicNpcVariation Variation;
};
