#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "CreatureVariationTypes.generated.h"

struct FMythicEntityId;
class UAnimSequenceBase;
class UAnimSequenceTransformProviderData;
class UMaterialInterface;
class USkinnedMeshComponent;

UENUM(BlueprintType)
enum class EMythicCreatureAge : uint8 {
    Young,
    Adult,
    Older
};

USTRUCT(BlueprintType)
struct FMythicCreatureCoat {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    TArray<TObjectPtr<UMaterialInterface>> Materials;

    /** Optional alternate silhouette on this rig. Use the same sequence layout and locomotion as the base shape. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Appearance")
    TSoftObjectPtr<UAnimSequenceTransformProviderData> Shape;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0.0"))
    float Weight = 1.0f;
};

struct FMythicCreatureIndividual {
    EMythicCreatureAge Age = EMythicCreatureAge::Adult;
    float BodyScale = 1.0f;
    float Temperament = 1.0f;
    uint8 CoatIndex = 0;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCreatureVariationProfile {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    bool bEnabled = false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float YoungFraction = .20f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float OlderFraction = .14f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    FVector2D YoungScale = FVector2D(.76f, .89f);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    FVector2D AdultScale = FVector2D(.94f, 1.07f);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    FVector2D OlderScale = FVector2D(.97f, 1.10f);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    FVector2D Temperament = FVector2D(.82f, 1.18f);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature", meta = (ClampMin = "0.0"))
    float BaseCoatWeight = 2.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature")
    TArray<FMythicCreatureCoat> Coats;

    static uint32 IdentitySeed(const FMythicEntityId &Entity, uint8 KindIndex, TOptional<uint32> GenerationSeed = {});
    static FTransform MeshOffset(const FTransform &DefaultMesh, float ForwardYaw, float BodyScale);
    FMythicCreatureIndividual Roll(uint32 Seed) const;
    void ApplyCoat(USkinnedMeshComponent &Mesh, uint8 Index) const;

    const FMythicCreatureCoat *FindCoat(uint8 Index) const {
        return Index > 0 && Coats.IsValidIndex(Index - 1) ? &Coats[Index - 1] : nullptr;
    }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicCreaturePresentationRow : public FTableRowBase {
    GENERATED_BODY()

    /** Shared Mass animation tracks for this body's mesh. Leave empty for a kind without a single-mesh view. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Presentation")
    TSoftObjectPtr<UAnimSequenceTransformProviderData> Provider;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Movement", meta = (ClampMin = "1.0"))
    float WalkSpeed = 140.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Movement", meta = (ClampMin = "1.0"))
    float RunSpeed = 320.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Movement")
    float MeshForwardYaw = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Movement")
    TObjectPtr<UAnimSequenceBase> RunAnimation;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Creature|Variation")
    FMythicCreatureVariationProfile Variation;
};
