#pragma once

#include "CoreMinimal.h"

class AActor;
class APawn;
class APlayerController;
class UClass;
class UMythicLivingWorldSettings;
class UPlaceableFragment;
class UWorld;
enum class EPlaceablePlacementResult : uint8;

enum class EMythicSpawnPlacementResult : uint8 {
    Ready,
    NavigationUnavailable,
    Occupied,
    Protected,
    Water,
    Observed
};

struct FMythicPlacementParams {
    FVector CellCenterXY = FVector::ZeroVector;
    float ScatterRadius = 250.0f;
    FVector NavExtent = FVector(250.0f, 250.0f, 350.0f);
    float CapsuleRadius = 42.0f;
    float CapsuleHalfHeight = 96.0f;
    bool bWaterCapable = false;
    bool bRequireReachability = true;
    bool bRequireConcealment = true;
    bool bRequireOutdoorSpace = true;
    bool bFindOutdoorGround = false;
    bool bAllowAlternateAnchor = true;
    int32 RetryBudget = 6;
};

namespace MythicPlacement {
    inline constexpr float FixedAnchorHorizontalTolerance = 100.0f;
    using FHasRenderedBody = TFunction<bool(const APlayerController&)>;
    enum class EObservation : uint8 { None, Clearance, Loading, Visible };

    MYTHIC_API void SetCapsuleDimensions(const UClass* Class, FMythicPlacementParams& Params);
    MYTHIC_API FMythicPlacementParams MakeFixedAnchorParams(FMythicPlacementParams Params, const FVector& Anchor);
    MYTHIC_API float GetPreparationDistance(const APawn& Pawn);
    MYTHIC_API float GetPreparationDistance(const APawn& Pawn, const UMythicLivingWorldSettings& Settings);
    MYTHIC_API EPlaceablePlacementResult FindDeployablePlacement(const UPlaceableFragment& Placeable, const APawn& Placer,
        const FVector& AimOrigin, const FVector& AimDirection, FTransform& OutTransform, const AActor* PreviewActor = nullptr);
    MYTHIC_API void RegisterDeployedFootprint(AActor& Structure);
    MYTHIC_API bool IsObserved(const UWorld* World, const FVector& CapsuleCenter, float CapsuleRadius,
                               float CapsuleHalfHeight, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API EObservation GetObservation(APlayerController& Controller, const FVector& CapsuleCenter, float CapsuleRadius,
                                           float CapsuleHalfHeight, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API EMythicSpawnPlacementResult CheckSpawn(const UWorld* World, const FMythicPlacementParams& Params,
                                                      const FVector& CapsuleCenter, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API EMythicSpawnPlacementResult CheckPreparedSpawn(UWorld* World, const FMythicPlacementParams& Params,
                                                              const FVector& CapsuleCenter, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API bool FindValidSpawn(UWorld* World, const FMythicPlacementParams& Params, FTransform& OutTransform,
                                   EMythicSpawnPlacementResult* OutResult = nullptr);
}
