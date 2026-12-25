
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

    /** Centimeters per second an average hit gives an average body, from 0 up. Raise it for heavier blows. The share of
     * health the hit took, the weapon and the weight of the victim change it further. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", Units = "cm/s"))
    float ImpactSpeed = 0.f;

    /** Share of the victim's own speed that carries into the fall, from 0 to 1. Raise it so runners tumble further. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", ClampMax = "1"))
    float MomentumRetention = 0.f;

    /** Degrees the fall may turn away from the direction of the hit, from 0 to 90. Raise it so repeated kills look less
     * alike. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", ClampMax = "90", Units = "deg"))
    float ImpactYawVariation = 0.f;

    /** Weight in kilograms of a person of normal size, above 0. Heavier victims fly less far from the same hit. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "1", Units = "kg"))
    float ReferenceMassKg = 0.f;

    /** Body mass index of a person of that weight, above 0. Raise it to throw everybody a little further. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "10", ClampMax = "50"))
    float ReferenceBodyMassIndex = 0.f;

    /** Highest speed in centimeters per second a victim brings into the fall, above 0. Lower it when runners slide too far. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "1", Units = "cm/s"))
    float MaxCarriedSpeed = 0.f;

    /** Highest speed in centimeters per second one hit adds, above 0. Lower it when strong hits throw bodies too far. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "1", Units = "cm/s"))
    float MaxImpactSpeed = 0.f;

    /** Highest speed in centimeters per second of a body when the fall begins, above 0. It limits the hit and the victim's
     * own speed together. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "1", Units = "cm/s"))
    float MaxLaunchSpeed = 0.f;

    /** Farthest a body moves from where the person stood, in centimeters, above 0. Each player sees their own fall, so a
     * larger value lets the same body lie in more different places. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "1", Units = "cm"))
    float MaxTravel = 0.f;

    /** Centimeters before Max Travel at which a body starts to slow down, from 0 up. Raise it for a softer stop. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", Units = "cm"))
    float BrakeDistance = 0.f;

    /** Share of the outward speed that braking takes away, from 0 to 1. Raise it so bodies stop sooner. */
    UPROPERTY(EditAnywhere, Category = "Death Motion", meta = (ClampMin = "0", ClampMax = "1"))
    float BrakeStrength = 0.f;

    /** Weight in kilograms of a person of this size. Without a body mass index the person has a normal build. */
    float MassOf(float Scale, float BodyMassIndex) const {
        return ReferenceMassKg * FMath::Cube(Scale) * (BodyMassIndex > 0.f ? BodyMassIndex / ReferenceBodyMassIndex : 1.f);
    }
};

struct FMythicCorpsePresentation {
    FVector LaunchVelocity = FVector::ZeroVector;
    FVector AngularVelocity = FVector::ZeroVector;
    float GroundSlide = 0.f;
    float GroundBankDegrees = 0.f;
};

USTRUCT()
struct FMythicCorpseMotion {
    GENERATED_BODY()

    UPROPERTY()
    FVector_NetQuantizeNormal FallDirection = FVector::ZeroVector;

    UPROPERTY()
    uint32 Seed = 0;

    UPROPERTY()
    EMythicCorpseImpactSource Source = EMythicCorpseImpactSource::None;

    UPROPERTY()
    FVector_NetQuantize10 CarriedVelocity = FVector::ZeroVector;

    UPROPERTY()
    FVector_NetQuantize10 ImpactVelocity = FVector::ZeroVector;

    // Signed normalized offsets across the body and above its center, quantized to [-100, 100].
    UPROPERTY()
    int8 ContactSide = 0;

    UPROPERTY()
    int8 ContactHeight = 0;

    UPROPERTY()
    uint8 QuantizedWeaponImpactScale = 64;

    float GetWeaponImpactScale() const { return QuantizedWeaponImpactScale / 64.f; }

    MYTHIC_API FMythicCorpsePresentation ResolvePresentation(const FMythicCorpseMotionSettings& Settings) const;
    static MYTHIC_API FMythicCorpseMotion Resolve(const FMythicLethalBodyImpact& Impact, const FVector& VictimVelocity,
        const FVector& Forward, float MassKg, uint32 Seed, const FMythicCorpseMotionSettings& Settings);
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

    static float DecayLifetimeForTier(int32 Tier, float BaseLifetime, float PerTier) {
        const int32 TiersAboveNormal = FMath::Max(0, Tier - 1);
        return BaseLifetime + static_cast<float>(TiersAboveNormal) * PerTier;
    }
};
