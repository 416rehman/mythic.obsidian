#pragma once

#include "Engine/AssetUserData.h"
#include "MythicPropCell.generated.h"

class UMythicClockSettings;
class USceneComponent;

/** One place where a light or effect burns, or where a decal lies. */
USTRUCT()
struct MYTHIC_API FMythicPropSpot {
    GENERATED_BODY()

    UPROPERTY()
    FTransform Pose;

    /** One bit per time of day. */
    UPROPERTY()
    uint8 DayTimes = MAX_uint8;

    /** World seconds this copy trails a change in the time of day. */
    UPROPERTY()
    float Delay = 0.f;

    bool Burns(const UMythicClockSettings& Clock, double WorldTime) const;
};

USTRUCT()
struct FMythicPropSource {
    GENERATED_BODY()

    /** Settings shared by every spot. This component never joins a world. */
    UPROPERTY()
    TObjectPtr<USceneComponent> Settings;

    UPROPERTY()
    TArray<FMythicPropSpot> Spots;
};

/** Lights, effects and decals taken from the props in one streaming cell. Their meshes become instances beside it. */
UCLASS()
class MYTHIC_API UMythicPropCell final : public UAssetUserData {
    GENERATED_BODY()

public:
    virtual bool NeedsLoadForServer() const override { return false; }

#if WITH_EDITOR
    /** Compares what a designer can edit. */
    static bool HasSameSettings(const UObject& A, const UObject& B);

    /** Takes a detached component from its prop, or shares the settings of an equal one. */
    void Take(USceneComponent& Part, const FMythicPropSpot& Spot);
#endif

    UPROPERTY()
    TArray<FMythicPropSource> Sources;
};
