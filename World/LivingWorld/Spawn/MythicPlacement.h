#pragma once

#include "CoreMinimal.h"

class AActor;
class APawn;
class UClass;
class UWorld;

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
    bool bFindOutdoorGround = false;
    int32 RetryBudget = 6;
};

namespace MythicPlacement {
    MYTHIC_API void SetCapsuleDimensions(const UClass* Class, FMythicPlacementParams& Params);
    MYTHIC_API float GetPreparationDistance(const APawn& Pawn);
    MYTHIC_API bool IsObserved(const UWorld* World, const FVector& CapsuleCenter, float CapsuleRadius,
                               float CapsuleHalfHeight, const AActor* IgnoredActor = nullptr);
    MYTHIC_API EMythicSpawnPlacementResult CheckSpawn(const UWorld* World, const FMythicPlacementParams& Params,
                                                      const FVector& CapsuleCenter, const AActor* IgnoredActor = nullptr);
    MYTHIC_API EMythicSpawnPlacementResult CheckPreparedSpawn(UWorld* World, const FMythicPlacementParams& Params,
                                                              const FVector& CapsuleCenter, const AActor* IgnoredActor = nullptr);
    MYTHIC_API bool FindValidSpawn(UWorld* World, const FMythicPlacementParams& Params, FTransform& OutTransform,
                                   EMythicSpawnPlacementResult* OutResult = nullptr);
}
