
#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "MythicCorpseTypes.generated.h"

UENUM()
enum class EMythicCorpseImpactSource : uint8 {
    None,
    AttackerBearing,
    HitContact
};

struct FMythicLethalBodyImpact {
    FVector Direction = FVector::ZeroVector;
    FVector2D Contact = FVector2D::ZeroVector;
    float DamageFraction = 0.f;
    float WeaponImpactScale = 1.f;
    bool bCritical = false;
    EMythicCorpseImpactSource Source = EMythicCorpseImpactSource::None;
};

USTRUCT()
struct FMythicCorpseMotionSettings {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", ClampMax = "520", Units = "cm/s"))
    float ImpactSpeed = 315.f;

    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", ClampMax = "1"))
    float MomentumRetention = .75f;

    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", ClampMax = "25", Units = "deg"))
    float ImpactYawVariation = 12.f;
};

struct FMythicCorpsePresentation {
    FVector LaunchVelocity = FVector::ZeroVector;
    FVector AngularVelocity = FVector::ZeroVector;
    float GroundSlide = 0.f;
    float GroundBankDegrees = 0.f;
    float MaxTravel = 185.f;
};

USTRUCT()
struct FMythicCorpseMotion {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    FVector_NetQuantizeNormal FallDirection = FVector::ZeroVector;

    UPROPERTY(SaveGame)
    uint32 Seed = 0;

    UPROPERTY(SaveGame)
    EMythicCorpseImpactSource Source = EMythicCorpseImpactSource::None;

    UPROPERTY()
    FVector_NetQuantize10 CarriedVelocity = FVector::ZeroVector;

    UPROPERTY()
    FVector_NetQuantize10 ImpactVelocity = FVector::ZeroVector;

    // Signed normalized offsets across the body and above its center, quantized to [-100, 100].
    UPROPERTY(SaveGame)
    int8 ContactSide = 0;

    UPROPERTY(SaveGame)
    int8 ContactHeight = 0;

    UPROPERTY()
    uint8 QuantizedWeaponImpactScale = 64;

    float GetWeaponImpactScale() const { return QuantizedWeaponImpactScale / 64.f; }

    MYTHIC_API FMythicCorpsePresentation ResolvePresentation() const;
    static MYTHIC_API FMythicCorpseMotion Resolve(const FMythicLethalBodyImpact& Impact, const FVector& VictimVelocity,
        const FVector& Forward, float MassKg, uint32 Seed, const FMythicCorpseMotionSettings& Settings);
};

USTRUCT()
struct FMythicCorpseLootItem {
    GENERATED_BODY()

    UPROPERTY()
    FGuid ItemId;

    UPROPERTY()
    FText Name;

    UPROPERTY()
    int32 Slot = INDEX_NONE;

    UPROPERTY()
    int32 Quantity = 0;
};

UENUM(BlueprintType)
enum class EMythicDecompStage : uint8 {
    Fresh = 0,
    Bloated = 1,
    Decayed = 2,
    Skeletal = 3
};

struct FMythicCorpseRules {
    static EMythicDecompStage StageForAge(float AgeSeconds, TConstArrayView<float> StageThresholds) {
        int32 Stage = 0;
        for (int32 i = 0; i < StageThresholds.Num(); ++i) {
            if (AgeSeconds >= StageThresholds[i]) {
                ++Stage;
            }
            else {
                break;
            }
        }
        const int32 MaxStage = static_cast<int32>(EMythicDecompStage::Skeletal);
        return static_cast<EMythicDecompStage>(FMath::Clamp(Stage, 0, MaxStage));
    }

    static bool IsRaisable(EMythicDecompStage Stage, EMythicDecompStage MaxRaisableStage, bool bAlreadyRaised) {
        if (bAlreadyRaised) {
            return false;
        }
        return static_cast<uint8>(Stage) <= static_cast<uint8>(MaxRaisableStage);
    }

    static float DecayLifetimeForTier(int32 Tier, float BaseLifetime, float PerTier) {
        const int32 TiersAboveNormal = FMath::Max(0, Tier - 1);
        return BaseLifetime + static_cast<float>(TiersAboveNormal) * PerTier;
    }
};
