#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "LandscapeHeightfieldCollisionComponent.h"

#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Materials/MaterialInterface.h"
#include "NavigationSystem.h"
#include "NavModifierComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "World/Camping/MythicInfluenceSourceComponent.h"
#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

FMythicPlacementParams::FMythicPlacementParams()
    : FMythicPlacementParams(UMythicIdentitySettings::Get()) {}

FMythicPlacementParams::FMythicPlacementParams(const UMythicIdentitySettings& Policy)
    : ScatterRadius(Policy.LocalScatterRadius)
    , NavExtent(Policy.NavProjectionExtent.X, Policy.NavProjectionExtent.Y, Policy.GroundNavExtentZ)
    , CapsuleRadius(Policy.PlacementCapsuleRadius)
    , CapsuleHalfHeight(Policy.PlacementCapsuleHalfHeight)
    , bRequireReachability(Policy.bRequireReachability)
    , RetryBudget(Policy.SpawnRetryBudget) {}

namespace {
constexpr float GoldenAngleRadians = UE_TWO_PI / (UE_GOLDEN_RATIO * UE_GOLDEN_RATIO);

void RegisterStructureNavigation(AActor& Structure) {
    if (Structure.FindComponentByClass<UNavModifierComponent>()) return;

    bool bHasBlocker = false;
    for (UActorComponent* Component : Structure.GetComponents()) {
        auto* Body = Cast<UPrimitiveComponent>(Component);
        if (!Body || !Body->IsRegistered() || !Body->IsCollisionEnabled() || !Body->CanEverAffectNavigation()) continue;

        // The stock modifier gathers every navigation-relevant collision body, including overlap-only shelter volumes.
        if (!Body->IsQueryCollisionEnabled() || Body->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block) {
            Body->SetCanEverAffectNavigation(false);
            continue;
        }
        if (const UBodySetup* Setup = Body->GetBodySetup()) {
            const auto& Shapes = Setup->AggGeom;
            bHasBlocker |= !Shapes.BoxElems.IsEmpty() || !Shapes.ConvexElems.IsEmpty()
                || !Shapes.SphereElems.IsEmpty() || !Shapes.SphylElems.IsEmpty();
        }
    }

    // Without simple collision the engine would block an arbitrary box at the actor origin.
    if (bHasBlocker) {
        auto* Modifier = NewObject<UNavModifierComponent>(&Structure);
        Structure.AddInstanceComponent(Modifier);
        Modifier->RegisterComponent();
    }
}

bool IsSolidCover(const FHitResult& Hit) {
    const UPrimitiveComponent* Component = Hit.GetComponent();
    const AActor* Actor = Hit.GetActor();
    if (!Component || !Actor || Actor->IsHidden()) {
        return false;
    }

    if (Component->IsA<ULandscapeHeightfieldCollisionComponent>()) {
        return true;
    }

    const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component);
    if (!Mesh || !Mesh->IsVisible() || Mesh->bHiddenInGame || Mesh->IsA<UInstancedStaticMeshComponent>()) {
        return false;
    }

    const int32 Count = Mesh->GetNumMaterials();
    for (int32 Slot = 0; Slot < Count; ++Slot) {
        const auto* Material = Mesh->GetMaterial(Slot);
        if (!Material || Material->GetBlendMode() != BLEND_Opaque) return false;
    }
    return Count > 0;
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
    return World.LineTraceSingleByObjectType(Hit, Head, Head + FVector(0.0f, 0.0f, UMythicIdentitySettings::Get().OutdoorHeadroom),
        FCollisionObjectQueryParams(ECC_WorldStatic), Query) && IsSolidCover(Hit);
}

bool TryProjectPlacementAnchor(UWorld& World, const UNavigationSystemV1& Nav, const FMythicPlacementParams& Params,
                               FVector Probe, FNavLocation& OutAnchor) {
    FVector Extent = Params.NavExtent;
    if (Params.bFindOutdoorGround) {
        if (!TryResolveOutdoorGround(World, Probe, Extent.Z)) {
            return false;
        }
        Extent.Z = UMythicIdentitySettings::Get().GroundNavExtentZ;
    }
    return Nav.ProjectPointToNavigation(Probe, OutAnchor, Extent);
}
}

namespace MythicPlacement {
FMythicPlacementParams MakeFixedAnchorParams(FMythicPlacementParams Params, const FVector& Anchor) {
    Params.CellCenterXY = Anchor;
    const auto& Policy = UMythicIdentitySettings::Get();
    Params.NavExtent = FVector(Policy.FixedAnchorNavExtent, Policy.FixedAnchorNavExtent, Policy.GroundNavExtentZ);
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
    const auto Preparation = UMythicPopulationSettings::Get().Preparation();
    if (!ensureMsgf(Preparation.IsValid(), TEXT("Mythic Population requires finite preparation limits in ascending order."))) return 0.f;
    return Preparation.ForSpeed(Pawn.GetVelocity().Size2D());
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
    const FVector ClearanceCenter = bHit ? Point + Hit.ImpactNormal * (Clearance + UMythicIdentitySettings::Get().GroundClearance) : Point;
    const bool bBlocked = Clearance > 0.0f && World->OverlapBlockingTestByChannel(ClearanceCenter,
        FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(Clearance), Params);
    OutTransform = FTransform(FRotator(0.0f, Placer.GetActorRotation().Yaw, 0.0f), Point);
    return Placeable.EvaluatePlacement(UPlaceableFragment::BuildPlacementQuery(bHit, Hit.ImpactPoint, Hit.ImpactNormal,
        TraceEnd, Placer.GetActorLocation(), bBlocked));
}

void RegisterDeployedFootprint(AActor& Structure) {
    USceneComponent* Root = Structure.GetRootComponent();
    if (!Structure.HasAuthority() || Structure.GetNetMode() == NM_Client || !Root) return;

    RegisterStructureNavigation(Structure);
    if (Structure.FindComponentByClass<UMythicSpawnProtectionComponent>() || Structure.FindComponentByClass<UMythicShelterAuraComponent>()) {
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

static EObservation Observe(const FMythicMassViewer& Viewer, const FVector& CapsuleCenter, float CapsuleRadius,
                            float CapsuleHalfHeight, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
    const auto* Controller = Viewer.Controller.Get();
    if (!Controller) return EObservation::None;
    if (Viewer.bTracksBody && FVector::DistSquared(Viewer.Location, CapsuleCenter)
            <= FMath::Square(UMythicIdentitySettings::Get().MinimumPlayerClearance + CapsuleRadius)) {
        return EObservation::Clearance;
    }
    if (Viewer.bLoading && FVector::DistSquaredXY(Viewer.Location, CapsuleCenter)
            <= FMath::Square(Viewer.PreparationDistance)) return EObservation::Loading;
    if (HasRenderedBody && HasRenderedBody(*Controller)) return EObservation::None;
    if (!Viewer.bPerspective) return EObservation::Visible;
    if (!Viewer.Intersects(CapsuleCenter, FMath::Max(CapsuleRadius, CapsuleHalfHeight))) return EObservation::None;

    const FVector Right = Viewer.Orientation.GetRightVector() * CapsuleRadius;
    const FVector Up(0.0f, 0.0f, CapsuleHalfHeight);
    const FVector Samples[] = {CapsuleCenter, CapsuleCenter + Up, CapsuleCenter - Up,
                               CapsuleCenter + Right, CapsuleCenter - Right};
    for (const FVector& Sample : Samples) {
        if (!IsOccluded(*Controller->GetWorld(), Viewer.Eye, Sample, Viewer.ViewTarget.Get(), IgnoredActor)) {
            return EObservation::Visible;
        }
    }
    return EObservation::None;
}

EObservation GetObservation(APlayerController& Controller, const FVector& CapsuleCenter, float CapsuleRadius,
                            float CapsuleHalfHeight, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
    const auto* Viewer = FMythicMassViewers::Read(*Controller.GetWorld()).Find(Controller);
    return Viewer ? Observe(*Viewer, CapsuleCenter, CapsuleRadius, CapsuleHalfHeight, IgnoredActor, HasRenderedBody) : EObservation::None;
}

bool IsObserved(const UWorld* World, const FVector& CapsuleCenter, float CapsuleRadius,
                float CapsuleHalfHeight, const AActor* IgnoredActor, const FHasRenderedBody& HasRenderedBody) {
    if (!World) return false;
    for (const auto& Viewer : FMythicMassViewers::Read(*World).All()) {
        if (Observe(Viewer, CapsuleCenter, CapsuleRadius, CapsuleHalfHeight, IgnoredActor, HasRenderedBody) != EObservation::None) {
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
    const FName WaterCollisionProfile = UMythicIdentitySettings::Get().WaterCollisionProfile;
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
    const auto& Policy = UMythicIdentitySettings::Get();
    const FVector Extent(Policy.PreparedNavExtent, Policy.PreparedNavExtent, Policy.PreparedNavTolerance);
    if (!Nav->ProjectPointToNavigation(Foot, Current, Extent)
        || FVector::DistSquared(Foot, Current.Location) > FMath::Square(Policy.PreparedNavTolerance)) {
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
    const float GroundClearance = UMythicIdentitySettings::Get().GroundClearance;
    FRandomStream Stream(HashCombineFast(Params.IdentitySeed, GetTypeHash(Params.CellCenterXY)));
    const float StartAngle = Stream.FRandRange(0.0f, UE_TWO_PI);
    for (int32 Index = 0; Index < Attempts; ++Index) {
        FNavLocation Site = Anchor;
        if (Index == 0) {
            if (!bHasAnchor) {
                continue;
            }
        } else if (Scatter <= 0.0f) {
            break;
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
            if (bHasAnchor && Params.bRequireReachability && Site.NodeRef != Anchor.NodeRef) {
                const ANavigationData* Data = Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
                if (!Data) {
                    if (OutResult) *OutResult = EMythicSpawnPlacementResult::NavigationUnavailable;
                    return false;
                }
                FPathFindingQuery Query(World, *Data, Anchor.Location, Site.Location);
                Query.SetAllowPartialPaths(false);
                if (!Nav->TestPathSync(Query)) {
                    if (OutResult) *OutResult = EMythicSpawnPlacementResult::NavigationUnavailable;
                    continue;
                }
            }
            OutTransform = FTransform(FRotator(0.0f, Stream.FRandRange(0.0f, 360.0f), 0.0f), Center);
            return true;
        }
    }
    return false;
}
}
