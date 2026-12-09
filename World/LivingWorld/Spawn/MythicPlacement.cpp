#include "World/LivingWorld/Spawn/MythicPlacement.h"

#include "Algo/AllOf.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "NavigationSystem.h"
#include "World/Camping/MythicInfluenceSourceComponent.h"
#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

namespace {
constexpr float MinimumPlayerClearance = 400.0f;
constexpr float ViewMarginDegrees = 12.0f;
constexpr float GroundClearance = 2.0f;
const FName WaterCollisionProfile(TEXT("WaterBodyCollision"));

bool IsSolidCover(const FHitResult& Hit) {
    const UPrimitiveComponent* Component = Hit.GetComponent();
    const AActor* Actor = Hit.GetActor();
    if (!Component || !Actor || Actor->IsHidden()) {
        return false;
    }

    const UClass* LandscapeCollisionClass =
        FindObject<UClass>(nullptr, TEXT("/Script/Landscape.LandscapeHeightfieldCollisionComponent"));
    if (LandscapeCollisionClass && Component->IsA(LandscapeCollisionClass)) {
        return true;
    }

    const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component);
    if (!Mesh || !Mesh->IsVisible() || Mesh->bHiddenInGame || Mesh->IsA<UInstancedStaticMeshComponent>()) {
        return false;
    }

    const TArray<UMaterialInterface*> Materials = Mesh->GetMaterials();
    return !Materials.IsEmpty() && Algo::AllOf(Materials, [](const UMaterialInterface* Material) {
        return Material && Material->GetBlendMode() == BLEND_Opaque;
    });
}

bool IsOccluded(const UWorld& World, const FVector& Camera, const FVector& Sample,
                const AActor* ViewTarget, const AActor* IgnoredActor) {
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicSpawnCover), true, ViewTarget);
    if (IgnoredActor) {
        Query.AddIgnoredActor(IgnoredActor);
    }
    FHitResult Hit;
    return World.LineTraceSingleByChannel(Hit, Camera, Sample, ECC_Visibility, Query) && IsSolidCover(Hit);
}

bool IntersectsView(const FVector& CenterOffset, const FRotator& Rotation, float BoundsRadius,
                    float Fov, float AspectRatio) {
    const FVector CameraSpace = Rotation.UnrotateVector(CenterOffset);
    if (CameraSpace.X < -BoundsRadius) {
        return false;
    }

    const float Horizontal = FMath::DegreesToRadians(FMath::Clamp(Fov * 0.5f, 20.0f, 78.0f));
    const float Vertical = FMath::Atan(FMath::Tan(Horizontal) / FMath::Clamp(AspectRatio, 1.0f, 3.0f));
    const auto IntersectsPlane = [Depth = CameraSpace.X, BoundsRadius](float Axis, float Angle) {
        return FMath::Abs(Axis) * FMath::Cos(Angle) - Depth * FMath::Sin(Angle) <= BoundsRadius;
    };
    const float Margin = FMath::DegreesToRadians(ViewMarginDegrees);
    return IntersectsPlane(CameraSpace.Y, Horizontal + Margin)
        && IntersectsPlane(CameraSpace.Z, Vertical + Margin);
}

bool TryResolveOutdoorGround(UWorld& World, FVector& Probe, float ZRange) {
    const FVector Height(0.0f, 0.0f, FMath::Max(1.0f, ZRange));
    FHitResult Hit;
    if (!World.LineTraceSingleByObjectType(Hit, Probe + Height, Probe - Height,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(MythicSpawnGround), true))) {
        return false;
    }
    Probe.Z = Hit.ImpactPoint.Z;
    return true;
}
}

namespace MythicPlacement {
void SetCapsuleDimensions(const UClass* Class, FMythicPlacementParams& Params) {
    const ACharacter* Character = Class ? Cast<ACharacter>(Class->GetDefaultObject()) : nullptr;
    const UCapsuleComponent* Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
    if (Capsule) {
        Params.CapsuleRadius = Capsule->GetScaledCapsuleRadius();
        Params.CapsuleHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    }
}

float GetPreparationDistance(const APawn& Pawn) {
    constexpr float MinimumDistance = 10000.0f;
    constexpr float MaximumDistance = 20000.0f;
    constexpr float PreparationSeconds = 4.0f;
    return FMath::Clamp(MinimumDistance + Pawn.GetVelocity().Size2D() * PreparationSeconds,
                        MinimumDistance, MaximumDistance);
}

bool IsObserved(const UWorld* World, const FVector& CapsuleCenter, float CapsuleRadius,
                float CapsuleHalfHeight, const AActor* IgnoredActor) {
    if (!World) {
        return false;
    }

    const float BoundsRadius = FMath::Max(CapsuleRadius, CapsuleHalfHeight);
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        const APlayerController* Controller = It->Get();
        if (!Controller || (!Controller->GetPawn() && !Controller->PlayerCameraManager)) {
            continue;
        }

        const APawn* Pawn = Controller->GetPawn();
        if (Pawn && FVector::DistSquared(Pawn->GetActorLocation(), CapsuleCenter)
                <= FMath::Square(MinimumPlayerClearance + CapsuleRadius)) {
            return true;
        }

        FVector CameraLocation;
        FRotator CameraRotation;
        Controller->GetPlayerViewPoint(CameraLocation, CameraRotation);
        const APlayerCameraManager* Camera = Controller->PlayerCameraManager;
        const FMinimalViewInfo* View = Camera ? &Camera->GetCameraCacheView() : nullptr;
        const float Fov = View ? View->FOV : 90.0f;
        float Aspect = View && View->AspectRatio > 0.0f ? View->AspectRatio : 1.33f;
        int32 Width = 0;
        int32 Height = 0;
        Controller->GetViewportSize(Width, Height);
        if (Width > 0 && Height > 0 && (!View || !View->bConstrainAspectRatio)) {
            Aspect = static_cast<float>(Width) / static_cast<float>(Height);
        }
        if (View && View->ProjectionMode != ECameraProjectionMode::Perspective) {
            return true;
        }
        if (!IntersectsView(CapsuleCenter - CameraLocation, CameraRotation, BoundsRadius, Fov, Aspect)) {
            continue;
        }

        const FVector Right = FRotationMatrix(CameraRotation).GetUnitAxis(EAxis::Y) * CapsuleRadius;
        const FVector Up(0.0f, 0.0f, CapsuleHalfHeight);
        const FVector Samples[] = {CapsuleCenter, CapsuleCenter + Up, CapsuleCenter - Up,
                                   CapsuleCenter + Right, CapsuleCenter - Right};
        for (const FVector& Sample : Samples) {
            if (!IsOccluded(*World, CameraLocation, Sample, Controller->GetViewTarget(), IgnoredActor)) {
                return true;
            }
        }
    }

    return false;
}

EMythicSpawnPlacementResult CheckSpawn(const UWorld* World, const FMythicPlacementParams& Params,
                                        const FVector& CapsuleCenter, const AActor* IgnoredActor) {
    if (!World) {
        return EMythicSpawnPlacementResult::NavigationUnavailable;
    }

    const float Radius = FMath::Max(1.0f, Params.CapsuleRadius);
    const float HalfHeight = FMath::Max(Radius, Params.CapsuleHalfHeight);
    const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Radius, HalfHeight);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicSpawnOccupancy), false);
    if (IgnoredActor) {
        Query.AddIgnoredActor(IgnoredActor);
    }

    TArray<FOverlapResult> Overlaps;
    World->OverlapMultiByChannel(Overlaps, CapsuleCenter, FQuat::Identity, ECC_Pawn, Capsule, Query);
    for (const FOverlapResult& Overlap : Overlaps) {
        const UPrimitiveComponent* Component = Overlap.GetComponent();
        if (!Component) {
            continue;
        }

        if (Component->IsA<UMythicSpawnProtectionComponent>() || Component->IsA<UMythicShelterAuraComponent>()) {
            return EMythicSpawnPlacementResult::Protected;
        }
        if (!Params.bWaterCapable && Component->GetCollisionProfileName() == WaterCollisionProfile) {
            return EMythicSpawnPlacementResult::Water;
        }
        if (Overlap.bBlockingHit) {
            return EMythicSpawnPlacementResult::Occupied;
        }
    }

    if (Params.bRequireConcealment && IsObserved(World, CapsuleCenter, Radius, HalfHeight, IgnoredActor)) {
        return EMythicSpawnPlacementResult::Observed;
    }
    return EMythicSpawnPlacementResult::Ready;
}

EMythicSpawnPlacementResult CheckPreparedSpawn(UWorld* World, const FMythicPlacementParams& Params,
                                               const FVector& CapsuleCenter, const AActor* IgnoredActor) {
    UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!Nav) {
        return EMythicSpawnPlacementResult::NavigationUnavailable;
    }
    const FVector Foot = CapsuleCenter - FVector(0.0f, 0.0f, Params.CapsuleHalfHeight);
    FNavLocation Current;
    if (!Nav->ProjectPointToNavigation(Foot, Current, FVector(30.0f, 30.0f, 40.0f))
        || FVector::DistSquared(Foot, Current.Location) > FMath::Square(40.0f)) {
        return EMythicSpawnPlacementResult::NavigationUnavailable;
    }
    return CheckSpawn(World, Params, CapsuleCenter, IgnoredActor);
}

bool FindValidSpawn(UWorld* World, const FMythicPlacementParams& Params, FTransform& OutTransform,
                    EMythicSpawnPlacementResult* OutResult) {
    if (OutResult) {
        *OutResult = EMythicSpawnPlacementResult::NavigationUnavailable;
    }
    UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!Nav) {
        return false;
    }

    FVector Probe = Params.CellCenterXY;
    FVector Extent = Params.NavExtent;
    if (Params.bFindOutdoorGround) {
        if (!TryResolveOutdoorGround(*World, Probe, Extent.Z)) {
            return false;
        }
        Extent.Z = 350.0f;
    }
    FNavLocation Anchor;
    if (!Nav->ProjectPointToNavigation(Probe, Anchor, Extent)) {
        return false;
    }

    const int32 Attempts = FMath::Max(1, Params.RetryBudget);
    const float Scatter = FMath::Max(0.0f, Params.ScatterRadius);
    const float HalfHeight = FMath::Max(Params.CapsuleRadius, Params.CapsuleHalfHeight);
    for (int32 Index = 0; Index < Attempts; ++Index) {
        FNavLocation Site = Anchor;
        if (Scatter > 0.0f && Index + 1 < Attempts) {
            FNavLocation Sample;
            const bool bFound = Params.bRequireReachability
                ? Nav->GetRandomReachablePointInRadius(Anchor.Location, Scatter, Sample)
                : Nav->GetRandomPointInNavigableRadius(Anchor.Location, Scatter, Sample);
            if (!bFound) {
                continue;
            }
            Site = Sample;
        }

        const FVector Center = Site.Location + FVector(0.0f, 0.0f, HalfHeight + GroundClearance);
        const EMythicSpawnPlacementResult Result = CheckSpawn(World, Params, Center);
        if (OutResult) {
            *OutResult = Result;
        }
        if (Result == EMythicSpawnPlacementResult::Ready) {
            OutTransform = FTransform(FRotator(0.0f, FMath::FRandRange(0.0f, 360.0f), 0.0f), Center);
            return true;
        }
    }
    return false;
}
}
