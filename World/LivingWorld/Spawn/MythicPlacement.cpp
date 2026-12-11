#include "World/LivingWorld/Spawn/MythicPlacement.h"

#include "Algo/AllOf.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Materials/MaterialInterface.h"
#include "NavigationSystem.h"
#include "World/Camping/MythicInfluenceSourceComponent.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

namespace {
constexpr float MinimumPlayerClearance = 400.0f;
constexpr float ViewMarginDegrees = 12.0f;
constexpr float GroundClearance = 2.0f;
constexpr float OutdoorHeadroom = 800.0f;
constexpr float GroundNavExtentZ = 350.0f;
constexpr float GoldenAngleRadians = 2.3999632f;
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

bool HasStructuralRoof(const UWorld& World, const FVector& Head, const AActor* IgnoredActor) {
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicSpawnRoof), true, IgnoredActor);
    FHitResult Hit;
    return World.LineTraceSingleByObjectType(Hit, Head, Head + FVector(0.0f, 0.0f, OutdoorHeadroom),
        FCollisionObjectQueryParams(ECC_WorldStatic), Query) && IsSolidCover(Hit);
}

bool TryProjectPlacementAnchor(UWorld& World, const UNavigationSystemV1& Nav, const FMythicPlacementParams& Params,
                               FVector Probe, FNavLocation& OutAnchor) {
    FVector Extent = Params.NavExtent;
    if (Params.bFindOutdoorGround) {
        if (!TryResolveOutdoorGround(World, Probe, Extent.Z)) {
            return false;
        }
        Extent.Z = GroundNavExtentZ;
    }
    return Nav.ProjectPointToNavigation(Probe, OutAnchor, Extent);
}
}

namespace MythicPlacement {
FMythicPlacementParams MakeFixedAnchorParams(FMythicPlacementParams Params, const FVector& Anchor) {
    Params.CellCenterXY = Anchor;
    constexpr float HorizontalExtent = FixedAnchorHorizontalTolerance * 0.70f;
    Params.NavExtent = FVector(HorizontalExtent, HorizontalExtent, GroundNavExtentZ);
    Params.ScatterRadius = 0.0f;
    Params.RetryBudget = 1;
    Params.bAllowAlternateAnchor = false;
    Params.bRequireConcealment = true;
    Params.bRequireOutdoorSpace = true;
    Params.bFindOutdoorGround = false;
    return Params;
}

void SetCapsuleDimensions(const UClass* Class, FMythicPlacementParams& Params) {
    const ACharacter* Character = Class ? Cast<ACharacter>(Class->GetDefaultObject()) : nullptr;
    const UCapsuleComponent* Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
    if (Capsule) {
        Params.CapsuleRadius = Capsule->GetScaledCapsuleRadius();
        Params.CapsuleHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    }
}

float GetPreparationDistance(const APawn& Pawn) {
    const auto* LivingWorld = UGameInstance::GetSubsystem<UMythicLivingWorldSubsystem>(Pawn.GetGameInstance());
    const auto* Settings = LivingWorld ? LivingWorld->GetSettings() : nullptr;
    return GetPreparationDistance(Pawn, Settings ? *Settings : *GetDefault<UMythicLivingWorldSettings>());
}

float GetPreparationDistance(const APawn& Pawn, const UMythicLivingWorldSettings& Settings) {
    const bool bValidRange = FMath::IsFinite(Settings.MinPreparationDistance) && Settings.MinPreparationDistance >= 0.f
        && FMath::IsFinite(Settings.MaxPreparationDistance) && Settings.MaxPreparationDistance >= Settings.MinPreparationDistance
        && FMath::IsFinite(Settings.PreparationLookaheadSeconds) && Settings.PreparationLookaheadSeconds >= 0.f;
    const auto& Policy = bValidRange ? Settings : *GetDefault<UMythicLivingWorldSettings>();
    const double Speed = Pawn.GetVelocity().Size2D();
    const double Lead = FMath::IsFinite(Speed) ? Speed * Policy.PreparationLookaheadSeconds : 0.;
    return static_cast<float>(FMath::Min<double>(Policy.MinPreparationDistance + Lead, Policy.MaxPreparationDistance));
}

EPlaceablePlacementResult FindDeployablePlacement(const UPlaceableFragment& Placeable, const APawn& Placer,
    const FVector& AimOrigin, const FVector& AimDirection, FTransform& OutTransform, const AActor* PreviewActor) {
    const UWorld* World = Placer.GetWorld();
    if (!World) {
        return EPlaceablePlacementResult::NoSurface;
    }

    const FVector TraceEnd = AimOrigin + AimDirection.GetSafeNormal() * Placeable.MaxPlacementReach;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicDeployPlaceable), false, &Placer);
    if (PreviewActor) {
        Params.AddIgnoredActor(PreviewActor);
    }
    FHitResult Hit;
    const bool bHit = World->LineTraceSingleByChannel(Hit, AimOrigin, TraceEnd, ECC_Visibility, Params);
    const FVector Point = bHit ? Hit.ImpactPoint : TraceEnd;
    const float Clearance = Placeable.RequiredClearanceRadius;
    const FVector ClearanceCenter = bHit ? Point + Hit.ImpactNormal * (Clearance + GroundClearance) : Point;
    const bool bBlocked = Clearance > 0.0f && World->OverlapBlockingTestByChannel(ClearanceCenter,
        FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(Clearance), Params);
    OutTransform = FTransform(FRotator(0.0f, Placer.GetActorRotation().Yaw, 0.0f), Point);
    return Placeable.EvaluatePlacement(UPlaceableFragment::BuildPlacementQuery(bHit, Hit.ImpactPoint, Hit.ImpactNormal,
        TraceEnd, Placer.GetActorLocation(), bBlocked));
}

void RegisterDeployedFootprint(AActor& Structure) {
    USceneComponent* Root = Structure.GetRootComponent();
    if (!Structure.HasAuthority() || !Root || Structure.FindComponentByClass<UMythicSpawnProtectionComponent>()
        || Structure.FindComponentByClass<UMythicShelterAuraComponent>()) {
        return;
    }

    FBox Footprint(ForceInit);
    TInlineComponentArray<UStaticMeshComponent*> Meshes(&Structure);
    for (const UStaticMeshComponent* Component : Meshes) {
        const UStaticMesh* Mesh = Component->GetStaticMesh();
        if (Mesh && Component->IsVisible() && !Component->bHiddenInGame && !Component->IsA<UInstancedStaticMeshComponent>()) {
            const FTransform MeshToRoot = Component->GetComponentTransform().GetRelativeTransform(Root->GetComponentTransform());
            Footprint += Mesh->GetBoundingBox().TransformBy(MeshToRoot);
        }
    }
    if (!Footprint.IsValid || Footprint.GetExtent().ContainsNaN() || Footprint.GetExtent().IsNearlyZero()) {
        return;
    }
    Footprint.Min.Z = FMath::Min(Footprint.Min.Z, 0.0);

    auto* Protection = NewObject<UMythicSpawnProtectionComponent>(&Structure);
    Structure.AddInstanceComponent(Protection);
    Protection->SetupAttachment(Root);
    Protection->SetRelativeLocation(Footprint.GetCenter());
    Protection->InitBoxExtent(Footprint.GetExtent().ComponentMax(FVector(1.0f)));
    Protection->RegisterComponent();
}

EObservation GetObservation(APlayerController& Controller, const FVector& CapsuleCenter, float CapsuleRadius,
                            float CapsuleHalfHeight, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
    const float BoundsRadius = FMath::Max(CapsuleRadius, CapsuleHalfHeight);
    const APawn* Pawn = Controller.GetPawn();
    if (!Pawn && !Controller.PlayerCameraManager) return EObservation::None;
    if (Pawn && FVector::DistSquared(Pawn->GetActorLocation(), CapsuleCenter)
            <= FMath::Square(MinimumPlayerClearance + CapsuleRadius)) {
        return EObservation::Clearance;
    }

    FVector CameraLocation;
    FRotator CameraRotation;
    Controller.GetPlayerViewPoint(CameraLocation, CameraRotation);
    const APlayerCameraManager* Camera = Controller.PlayerCameraManager;
    const bool bCameraReady = Camera && Camera->GetCameraCacheTime() > 0.0f && !CameraLocation.ContainsNaN()
        && !CameraRotation.ContainsNaN();
    if (!Controller.IsLocalController() && !Controller.HasClientLoadedCurrentWorld() && Pawn
        && FVector::DistSquared2D(Pawn->GetActorLocation(), CapsuleCenter)
            <= FMath::Square(GetPreparationDistance(*Pawn))) {
        return EObservation::Loading;
    }
    if (HasRenderedBody && HasRenderedBody(Controller)) {
        return EObservation::None;
    }
    if (!bCameraReady && Pawn) {
        CameraLocation = Pawn->GetPawnViewLocation();
        CameraRotation = Controller.GetControlRotation();
    }
    const FMinimalViewInfo* View = bCameraReady ? &Camera->GetCameraCacheView() : nullptr;
    const float Fov = View ? View->FOV : 90.0f;
    float Aspect = View && View->AspectRatio > 0.0f ? View->AspectRatio : 1.33f;
    int32 Width = 0;
    int32 Height = 0;
    Controller.GetViewportSize(Width, Height);
    if (Width > 0 && Height > 0 && (!View || !View->bConstrainAspectRatio)) {
        Aspect = static_cast<float>(Width) / static_cast<float>(Height);
    } else if (!Controller.IsLocalController() && (!View || !View->bConstrainAspectRatio)) {
        Aspect = 1.0f;
    }
    if (View && View->ProjectionMode != ECameraProjectionMode::Perspective) {
        return EObservation::Visible;
    }
    if (!IntersectsView(CapsuleCenter - CameraLocation, CameraRotation, BoundsRadius, Fov, Aspect)) {
        return EObservation::None;
    }

    const FVector Right = FRotationMatrix(CameraRotation).GetUnitAxis(EAxis::Y) * CapsuleRadius;
    const FVector Up(0.0f, 0.0f, CapsuleHalfHeight);
    const FVector Samples[] = {CapsuleCenter, CapsuleCenter + Up, CapsuleCenter - Up,
                               CapsuleCenter + Right, CapsuleCenter - Right};
    for (const FVector& Sample : Samples) {
        if (!IsOccluded(*Controller.GetWorld(), CameraLocation, Sample, Controller.GetViewTarget(), IgnoredActor)) {
            return EObservation::Visible;
        }
    }
    return EObservation::None;
}

bool IsObserved(const UWorld* World, const FVector& CapsuleCenter, float CapsuleRadius,
                float CapsuleHalfHeight, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
    if (!World) return false;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        auto* Controller = It->Get();
        if (Controller && GetObservation(*Controller, CapsuleCenter, CapsuleRadius, CapsuleHalfHeight, IgnoredActor, HasRenderedBody) != EObservation::None) {
            return true;
        }
    }
    return false;
}

EMythicSpawnPlacementResult CheckSpawn(const UWorld* World, const FMythicPlacementParams& Params,
                                        const FVector& CapsuleCenter, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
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

    if (Params.bRequireOutdoorSpace
        && HasStructuralRoof(*World, CapsuleCenter + FVector(0.0f, 0.0f, HalfHeight), IgnoredActor)) {
        return EMythicSpawnPlacementResult::Protected;
    }
    if (Params.bRequireConcealment && IsObserved(World, CapsuleCenter, Radius, HalfHeight, IgnoredActor, HasRenderedBody)) {
        return EMythicSpawnPlacementResult::Observed;
    }
    return EMythicSpawnPlacementResult::Ready;
}

EMythicSpawnPlacementResult CheckPreparedSpawn(UWorld* World, const FMythicPlacementParams& Params,
                                               const FVector& CapsuleCenter, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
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
    return CheckSpawn(World, Params, CapsuleCenter, IgnoredActor, HasRenderedBody);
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

    FNavLocation Anchor;
    const bool bHasAnchor = TryProjectPlacementAnchor(*World, *Nav, Params, Params.CellCenterXY, Anchor);
    if (!bHasAnchor && !Params.bAllowAlternateAnchor) {
        return false;
    }

    const int32 Attempts = FMath::Max(1, Params.RetryBudget);
    const float Scatter = FMath::Max(0.0f, Params.ScatterRadius);
    const float HalfHeight = FMath::Max(Params.CapsuleRadius, Params.CapsuleHalfHeight);
    const float StartAngle = FMath::FRandRange(0.0f, 2.0f * UE_PI);
    for (int32 Index = 0; Index < Attempts; ++Index) {
        FNavLocation Site = Anchor;
        if (Index == 0) {
            if (!bHasAnchor) {
                continue;
            }
        } else if (Scatter <= 0.0f) {
            break;
        } else if (bHasAnchor && !Params.bFindOutdoorGround) {
            FNavLocation Sample;
            const bool bFound = Params.bRequireReachability
                ? Nav->GetRandomReachablePointInRadius(Anchor.Location, Scatter, Sample)
                : Nav->GetRandomPointInNavigableRadius(Anchor.Location, Scatter, Sample);
            if (!bFound) {
                continue;
            }
            Site = Sample;
        } else {
            const float Angle = StartAngle + GoldenAngleRadians * Index;
            const float Offset = Scatter * FMath::Sqrt(static_cast<float>(Index) / FMath::Max(1, Attempts - 1));
            const FVector Probe = Params.CellCenterXY + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f) * Offset;
            if (!TryProjectPlacementAnchor(*World, *Nav, Params, Probe, Site)) {
                continue;
            }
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
