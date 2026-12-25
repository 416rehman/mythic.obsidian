#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "Math/Float16Color.h"
#include "MythicBodyShape.generated.h"

class UMaterialInstanceDynamic;
class UMythicAppearanceMeshComponent;
class USkinnedAsset;
class UTexture2D;

/** One person's build. Every value is continuous, so bodies vary without fixed types. Skin and gear follow the same values. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicBodyShape {
    GENERATED_BODY()

    /** Body mass index. About 15 is starved, 22 slim, 30 heavy and 50 extremely heavy. Zero keeps the weight the artist sculpted. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "0", ClampMax = "50"))
    float BodyMassIndex = 0.f;

    /** Muscle from minus one, frail, to one, very strong. Zero is the average for the weight. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Muscle = 0.f;

    /** Weight carried on the belly, from minus one to one. Raise for a rounder waist. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Belly = 0.f;

    /** Weight carried on the hips and thighs, from minus one to one. Raise for wider hips. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Hips = 0.f;

    /** Chest from minus one to one. Raise for a fuller bust or a deeper chest. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Chest = 0.f;

    /** Waist from minus one to one. Raise for a straight waist, lower for a narrow one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Waist = 0.f;

    /** Shoulders from minus one to one. Raise for broader shoulders. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Shoulders = 0.f;

    /** Seat from minus one to one. Raise for a rounder seat, lower for a flat one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Seat = 0.f;

    /** Jaw width from minus one to one. Raise for a squarer jaw. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float Jaw = 0.f;

    /** Chin length from minus one to one. Raise for a longer chin. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float Chin = 0.f;

    /** Cheekbones from minus one to one. Raise for fuller, wider cheeks. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float Cheeks = 0.f;

    /** Nose width from minus one to one. Raise for a broader nose. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseWidth = 0.f;

    /** Nose length from minus one to one. Raise for a longer nose. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseLength = 0.f;

    /** Brow ridge from minus one to one. Raise for a heavier brow. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float Brow = 0.f;

    /** Mouth from minus one to one. Raise for a wider mouth. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float Mouth = 0.f;

    /** Width of the whole head from minus one to one. Raise for a broader face. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float FaceWidth = 0.f;

    /** Distance from the eyes to the chin, from minus one to one. Raise for a longer face. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float FaceLength = 0.f;

    /** Forehead from minus one to one. Raise for a taller head with a higher hairline. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float ForeheadHeight = 0.f;

    /** Chin width from minus one to one. Raise for a square chin, lower for a pointed one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float ChinWidth = 0.f;

    /** How far the chin stands out, from minus one to one. Lower for a receding chin. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float ChinDepth = 0.f;

    /** Ears from minus one to one. Raise for larger ears that stand out more. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EarSize = 0.f;

    /** Eye size from minus one to one. Raise for larger eyes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeSize = 0.f;

    /** Distance between the eyes from minus one to one. Raise to set them wider apart. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeSpacing = 0.f;

    /** Slant of the eyes from minus one to one. Raise to lift the outer corners. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeTilt = 0.f;

    /** Eyebrow height from minus one to one. Raise for a more open look. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float BrowHeight = 0.f;

    /** Slant of the eyebrows from minus one to one. Raise for a sterner look, lower for a gentler one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float BrowTilt = 0.f;

    /** Bridge of the nose from minus one to one. Raise for a hooked nose, lower for a scooped one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseBridge = 0.f;

    /** Tip of the nose from minus one to one. Raise to turn it up. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseTip = 0.f;

    /** Lips from minus one to one. Raise for fuller lips. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float LipFullness = 0.f;

    /** Eyelids from minus one to one. Raise for wide open eyes, lower for narrow ones. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeOpenness = 0.f;

    /** Eye width from minus one to one. Raise for long, almond shaped eyes, lower for round ones. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeWidth = 0.f;

    /** Outer eyelids from minus one to one. Raise for hooded eyes that fall at the outer corner. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyelidDroop = 0.f;

    /** How far forward the eyes lie, from minus one to one. Lower for deep set eyes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeDepth = 0.f;

    /** Nostrils from minus one to one. Raise for flared nostrils. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NostrilWidth = 0.f;

    /** Width of the nose tip from minus one to one. Raise for a round tip, lower for a pointed one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseTipWidth = 0.f;

    /** Width of the nose bridge from minus one to one. Raise for a broad bridge. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseBridgeWidth = 0.f;

    /** How far the nose stands out, from minus one to one. Lower for a flat nose. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float NoseDepth = 0.f;

    /** Balance of the lips from minus one to one. Raise for a fuller lower lip, lower for a fuller upper one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float LipBalance = 0.f;

    /** Curve of the upper lip from minus one to one. Raise for two clear peaks, lower for a flat edge. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float LipBow = 0.f;

    /** Corners of the mouth from minus one to one. Raise for a friendly look, lower for a sour one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float MouthCorners = 0.f;

    /** Place of the mouth from minus one to one. Raise to bring it closer to the nose. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float MouthHeight = 0.f;

    /** Skin over the upper lid from minus one to one. Raise to show the lid, lower to let the skin hang over it. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyelidFold = 0.f;

    /** Lashes past the outer corner of the eye, from minus one to one. Raise for a long flick, lower for none. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float LashTail = 0.f;

    /** Lower eyelid from minus one to one. Raise for a round eye, lower for a flat lid. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float LowerEyelid = 0.f;

    /** Highest point of the upper lid from minus one to one. Raise to move it toward the nose, lower toward the temple. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyelidPeak = 0.f;

    /** Inner corner of the eye from minus one to one. Raise for a long, low corner, lower for a short one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float InnerEyeCorner = 0.f;

    /** Brow thickness from minus one to one. Raise for bushy brows. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float BrowThickness = 0.f;

    /** Head size from minus one to one. Raise for a larger head. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face", meta = (ClampMin = "-1", ClampMax = "1"))
    float HeadSize = 0.f;

    /** Hair length from minus one to one. Raise for longer hair in the same style. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hair", meta = (ClampMin = "-1", ClampMax = "1"))
    float HairLength = 0.f;

    /** Hair volume from minus one to one. Raise for thicker hair. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hair", meta = (ClampMin = "-1", ClampMax = "1"))
    float HairVolume = 0.f;

    /** Leg length at the same body height, from minus one to one. Raise for longer legs and a shorter back. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body", meta = (ClampMin = "-1", ClampMax = "1"))
    float Legs = 0.f;

    /** Skin brightness from minus one to one, within the chosen skin color. Raise for lighter skin. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Color", meta = (ClampMin = "-1", ClampMax = "1"))
    float SkinTone = 0.f;

    /** Hair brightness from minus one to one, within the chosen hair color. Raise for lighter hair. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Color", meta = (ClampMin = "-1", ClampMax = "1"))
    float HairTone = 0.f;

    /** Eye brightness from minus one to one, within the chosen eye color. Raise for lighter eyes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Color", meta = (ClampMin = "-1", ClampMax = "1"))
    float EyeTone = 0.f;

    bool operator==(const FMythicBodyShape& Other) const;
    bool IsValid() const;

    /** Dresses one person's parts in this build. Every part gets its own material instances. */
    void ApplyTo(TConstArrayView<UMythicAppearanceMeshComponent*> Parts) const;
};

namespace MythicBodyShape {
/** Whole bytes that a float holds exactly. */
constexpr int32 BytesPerFloat = FLT_MANT_DIG / CHAR_BIT;
/** A slider at its limit. */
constexpr int32 SliderSteps = MAX_int8;
/** The worn covers share one byte, one bit each. */
constexpr int32 MaxCovers = CHAR_BIT;

/** Values that the character material reads for each person, four to a vector parameter. */
struct FMaterialValues {
    /** Place between the built weights. Below zero means the sculpted body. */
    float Weight, Muscle, Belly, Hips;
    /** One byte for the worn covers, then one signed byte for each figure slider and each face slider. */
    float Packed[16];
};
constexpr int32 NumFloats = sizeof(FMaterialValues) / sizeof(float);
/** Chest, waist, shoulders and seat in the order of the shape texture. Skin and every garment follow them. */
inline constexpr float FMythicBodyShape::* FigureSliders[] = {
    &FMythicBodyShape::Chest, &FMythicBodyShape::Waist, &FMythicBodyShape::Shoulders, &FMythicBodyShape::Seat};
/** Every face and hair slider in the order of the shape texture. */
inline constexpr float FMythicBodyShape::* FaceSliders[] = {
    &FMythicBodyShape::Jaw, &FMythicBodyShape::Chin, &FMythicBodyShape::Cheeks, &FMythicBodyShape::NoseWidth,
    &FMythicBodyShape::NoseLength, &FMythicBodyShape::Brow, &FMythicBodyShape::Mouth, &FMythicBodyShape::FaceWidth,
    &FMythicBodyShape::FaceLength, &FMythicBodyShape::ForeheadHeight, &FMythicBodyShape::ChinWidth,
    &FMythicBodyShape::ChinDepth, &FMythicBodyShape::EarSize, &FMythicBodyShape::EyeSize, &FMythicBodyShape::EyeSpacing,
    &FMythicBodyShape::EyeTilt, &FMythicBodyShape::BrowHeight, &FMythicBodyShape::BrowTilt, &FMythicBodyShape::NoseBridge,
    &FMythicBodyShape::NoseTip, &FMythicBodyShape::LipFullness, &FMythicBodyShape::HairLength,
    &FMythicBodyShape::HairVolume, &FMythicBodyShape::EyeOpenness, &FMythicBodyShape::EyeWidth,
    &FMythicBodyShape::EyelidDroop, &FMythicBodyShape::EyeDepth, &FMythicBodyShape::NostrilWidth,
    &FMythicBodyShape::NoseTipWidth, &FMythicBodyShape::NoseBridgeWidth, &FMythicBodyShape::NoseDepth,
    &FMythicBodyShape::LipBalance, &FMythicBodyShape::LipBow, &FMythicBodyShape::MouthCorners,
    &FMythicBodyShape::MouthHeight, &FMythicBodyShape::EyelidFold, &FMythicBodyShape::LashTail,
    &FMythicBodyShape::LowerEyelid, &FMythicBodyShape::EyelidPeak, &FMythicBodyShape::InnerEyeCorner,
    &FMythicBodyShape::BrowThickness, &FMythicBodyShape::HeadSize};
/** Sliders that change the pose or a color instead of the shape. */
inline constexpr float FMythicBodyShape::* PoseAndToneSliders[] = {
    &FMythicBodyShape::Legs, &FMythicBodyShape::SkinTone, &FMythicBodyShape::HairTone, &FMythicBodyShape::EyeTone};
constexpr int32 NumFigureSliders = UE_ARRAY_COUNT(FigureSliders);
constexpr int32 NumFaceSliders = UE_ARRAY_COUNT(FaceSliders);
/** Muscle, belly and hips, then the figure sliders. */
constexpr int32 NumBuildSliders = (offsetof(FMaterialValues, Packed) - offsetof(FMaterialValues, Muscle)) / sizeof(float) + NumFigureSliders;
static_assert(1 + NumFigureSliders + NumFaceSliders <= UE_ARRAY_COUNT(FMaterialValues::Packed) * BytesPerFloat);

/** Bits that each half float of the first texture block holds. The sign is a bit, and the exponent avoids its lowest and highest values. */
constexpr int32 MovesPerChannel = sizeof(FFloat16) * CHAR_BIT - 1;
/** The first block of a shape texture. Each vertex has one bit for every build slider, cover and face slider that moves it, and the material reads only those. */
constexpr int32 NumMoveBlocks = FMath::DivideAndRoundUp(NumBuildSliders + MaxCovers + NumFaceSliders, int32(sizeof(FFloat16Color) / sizeof(FFloat16)) * MovesPerChannel);
static_assert(NumMoveBlocks == 1, "The character material reads one block of bits.");
}

/** The texture coordinates of a character mesh: its surface textures, then the place of each vertex in the shape texture. */
enum class EMythicCharacterUV : uint8 { Surface, BodyShape, Num };

/** The shapes of one body part or garment, kept on its mesh so that every renderer finds them. The mesh pipeline writes this, never a person. */
UCLASS()
class MYTHIC_API UMythicBodyShapeData final : public UAssetUserData {
    GENERATED_BODY()
public:
    static const UMythicBodyShapeData* Find(const USkinnedAsset* Mesh);

    /** Tells which of the covering items somebody wears, one bit each. */
    uint32 FindCovers(TConstArrayView<const USkinnedAsset*> Worn) const;
    void Bind(UMaterialInstanceDynamic& Material) const;
    void Encode(const FMythicBodyShape& Body, uint32 Covers, TArrayView<float> Out) const;
    int32 NumBlocks() const {
        return MythicBodyShape::NumMoveBlocks + BodyMassIndices.Num() + NumBuildSliders + CoveredBy.Num() + NumFaceSliders;
    }

    /** One column of a row for every vertex. The first block of rows tells which shapes move it, then comes one block for every shape: weights, muscle, belly, hips, figure, covers, then the face. */
    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    TObjectPtr<UTexture2D> Texture;

    /** Body mass index of each weight block, rising. */
    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    TArray<float> BodyMassIndices;

    /** Meshes that hide parts of this one while both are worn. The hidden parts are drawn a little further in. */
    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    TArray<FName> CoveredBy;

    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    int32 RowsPerBlock = 0;

    /** Shape blocks for muscle, belly, hips and the figure sliders. */
    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    int32 NumBuildSliders = 0;

    /** Zero for anything that does not follow the face. */
    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    int32 NumFaceSliders = 0;

    /** Place in the drawing order of touching layers. Skin has the lowest number and a hood the highest. */
    UPROPERTY(VisibleAnywhere, Category = "Body Shape")
    float DrawLayer = 0.f;
};
