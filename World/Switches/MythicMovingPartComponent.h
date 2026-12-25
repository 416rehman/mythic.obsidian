#pragma once

#include "Components/StaticMeshComponent.h"
#include "Engine/AssetUserData.h"
#include "MythicMovingPartComponent.generated.h"

class USoundBase;

/**
 * A mesh that a Mythic Switch in the same prop moves, such as the leaf of a door or the bars of a gate. Copies share one
 * mesh in play, so a thousand doors add no actors. Players, NPCs and walking routes are blocked wherever it stands.
 */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Moving Part"))
class MYTHIC_API UMythicMovingPartComponent final : public UStaticMeshComponent {
    GENERATED_BODY()

public:
    UMythicMovingPartComponent();

    /**
     * Where the part goes when its switch is used, in centimeters and degrees from where you place it. Turn it by a yaw of
     * 90 to open a door around its pivot, or raise it to lift a gate. Using the switch again brings it back.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moving Part")
    FTransform Moved;

    /** Seconds the part takes to get there, zero or more. Raise it for something heavy. Zero moves it at once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moving Part", meta = (ClampMin = "0", Units = "s"))
    float MoveSeconds = 1.f;

    /** Heard from the part when it starts to move, in both directions. Leave it empty for a silent part. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Moving Part")
    TObjectPtr<USoundBase> MoveSound;

    /** The part's place in the world when a copy that starts at Rest has gone this share of the way, from 0 to 1. */
    FTransform FindPose(const FTransform& Rest, float Travel) const;

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

/** One copy of a moving part. */
USTRUCT()
struct FMythicMovingPartSpot {
    GENERATED_BODY()

    /** The switch that moves it. */
    UPROPERTY()
    FGuid Switch;

    /** Where its level places it. */
    UPROPERTY()
    FTransform Rest;
};

USTRUCT()
struct FMythicMovingPartSource {
    GENERATED_BODY()

    /** Settings shared by every spot. This component never joins a world. */
    UPROPERTY()
    TObjectPtr<UMythicMovingPartComponent> Settings;

    UPROPERTY()
    TArray<FMythicMovingPartSpot> Spots;
};

/** The moving parts of the props in one streaming cell. */
UCLASS()
class MYTHIC_API UMythicMovingPartCell final : public UAssetUserData {
    GENERATED_BODY()

public:
#if WITH_EDITOR
    /** Takes a detached part from its prop, or shares the settings of an equal one. */
    void Take(UMythicMovingPartComponent& Part, const FMythicMovingPartSpot& Spot);
#endif

    UPROPERTY()
    TArray<FMythicMovingPartSource> Sources;
};
