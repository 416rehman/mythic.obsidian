#pragma once

#include "CoreMinimal.h"

class AActor;
class ACharacter;
class APawn;
class APlayerController;
class UClass;
class UMythicIdentitySettings;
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

struct MYTHIC_API FMythicPlacementParams {
    FMythicPlacementParams();
    explicit FMythicPlacementParams(const UMythicIdentitySettings& Policy);

    uint32 IdentitySeed = 0;
    FVector CellCenterXY = FVector::ZeroVector;
    TOptional<FVector> ReachableGoal;
    float ScatterRadius;
    FVector NavExtent;
    float CapsuleRadius;
    float CapsuleHalfHeight;
    bool bWaterCapable = false;
    bool bRequireReachability;
    bool bRequireConcealment = true;
    bool bRespectSpawnProtection = true;
    bool bRequireOutdoorSpace = true;
    bool bFindOutdoorGround = false;
    bool bAllowAlternateAnchor = true;
    int32 RetryBudget;
};

struct MYTHIC_API FMythicArrivalBounds {
    FVector Origin = FVector::ZeroVector;
    double MinDistanceSq = 0.;
    double MaxDistanceSq = 0.;

    bool InRange(const FVector& Location) const {
        const double DistanceSq = FVector::DistSquaredXY(Location, Origin);
        return MaxDistanceSq == 0. || (DistanceSq >= MinDistanceSq && DistanceSq <= MaxDistanceSq);
    }
};

struct MYTHIC_API FMythicPlayerSite : FMythicArrivalBounds {
    FTransform Transform = FTransform::Identity;
    /** Ground the player can walk to, for a gravestone that would stand out of reach. */
    TOptional<FVector> Recovery;
};

namespace MythicPlacement {
    using FHasRenderedBody = TFunction<bool(const APlayerController&)>;
    enum class EObservation : uint8 { None, Clearance, Loading, Visible };

    MYTHIC_API bool FindPlayerSite(APlayerController& Player, const UClass* PawnClass,
        TOptional<FVector> Death, uint32 Attempt, FMythicPlayerSite& Site);
    MYTHIC_API void SetCapsuleDimensions(const UClass* Class, FMythicPlacementParams& Params);
    MYTHIC_API FMythicPlacementParams MakeFixedAnchorParams(FMythicPlacementParams Params, const FVector& Anchor);
    MYTHIC_API FVector ScatterOffset(uint32 Seed, float Radius);
    MYTHIC_API float GetPreparationDistance(const APawn& Pawn);
    MYTHIC_API EPlaceablePlacementResult FindDeployablePlacement(const UPlaceableFragment& Placeable, const APawn& Placer,
        const FVector& AimOrigin, const FVector& AimDirection, FTransform& OutTransform);
    MYTHIC_API bool IsObserved(const UWorld* World, const FVector& CapsuleCenter, float CapsuleRadius,
                               float CapsuleHalfHeight, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API EObservation GetObservation(APlayerController& Controller, const FVector& CapsuleCenter, float CapsuleRadius,
                                           float CapsuleHalfHeight, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API EMythicSpawnPlacementResult CheckSpawn(const UWorld* World, const FMythicPlacementParams& Params,
                                                      const FVector& CapsuleCenter, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API EMythicSpawnPlacementResult CheckPreparedSpawn(UWorld* World, const FMythicPlacementParams& Params,
                                                              const FVector& CapsuleCenter, const AActor* IgnoredActor = nullptr, const FHasRenderedBody& HasRenderedBody = {});
    MYTHIC_API bool FindStepDown(const ACharacter& Carrier, const ACharacter& Passenger, FVector& OutCenter);
    MYTHIC_API bool FindValidSpawn(UWorld* World, const FMythicPlacementParams& Params, FTransform& OutTransform,
                                   EMythicSpawnPlacementResult* OutResult = nullptr);
}
