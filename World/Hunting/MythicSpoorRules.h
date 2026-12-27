#pragma once

#include "MythicSpoorRules.generated.h"

class UMythicContextActionDefinition;
class UMythicEntityIdentityDefinition;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSpoorConfig {
    GENERATED_BODY()

    /** The name of a set of tracks and, as its Stationary Mesh, how the ground looks there. Hunts leave no trail while this is empty. */
    UPROPERTY(EditAnywhere, Category = "Spoor")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> Tracks;

    /** The action that reads a set of tracks and shows the next one. It sets the key, the hold time, the range in centimeters and the line of sight. */
    UPROPERTY(EditAnywhere, Category = "Spoor")
    TSoftObjectPtr<UMythicContextActionDefinition> ReadAction;

    /** World seconds before unread tracks fade, above zero. Raise it to give hunters more time, or lower it to make a hunt more urgent. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spoor", meta = (ClampMin = "10.0", Units = "s"))
    float Lifetime = 0.f;

    /** Share of the time that tracks have left when it starts to rain, from near zero to one. They get it back when the rain ends. Lower it to make rain wash trails away sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spoor", meta = (ClampMin = "0.05", ClampMax = "1.0"))
    float RainLifetimeMultiplier = 0.f;

    /** Distance in centimeters between one set of tracks and the next. Raise it for longer searches, or lower it for a trail that is easier to follow. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spoor", meta = (ClampMin = "200.0", Units = "cm"))
    float StepDistance = 0.f;

    /** How far a trail may bend away from the quarry at each step, in degrees to either side. Raise it for a winding trail. Zero leads straight there. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spoor", meta = (ClampMin = "0.0", ClampMax = "80.0", Units = "deg"))
    float StepJitter = 0.f;

    /** What the hunter reads when the trail goes on. */
    UPROPERTY(EditAnywhere, Category = "Spoor")
    FText LeadsOn;

    /** What the hunter reads at the last tracks, when the quarry is within one step. */
    UPROPERTY(EditAnywhere, Category = "Spoor")
    FText QuarryClose;

    /** What the hunter reads when the quarry is gone or the trail cannot go on. */
    UPROPERTY(EditAnywhere, Category = "Spoor")
    FText GoneCold;

#if WITH_EDITOR
    void FindProblems(TArray<FText>& Problems) const;
#endif
};

struct FMythicSpoorRules {
    /** The next place on a trail. Roll runs from zero to one and picks the bend. */
    static FVector NextStep(const FVector& From, const FVector& Quarry, double StepDistance, double Jitter, double Roll) {
        const FVector Way = (Quarry - From) * FVector(1., 1., 0.);
        if (Way.SizeSquared() <= FMath::Square(StepDistance)) return FVector(Quarry.X, Quarry.Y, From.Z);
        return From + Way.GetSafeNormal().RotateAngleAxis(FMath::Lerp(-Jitter, Jitter, Roll), FVector::UpVector) * StepDistance;
    }
};
