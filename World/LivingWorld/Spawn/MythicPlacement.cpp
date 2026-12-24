#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "GameFramework/GameModeBase.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicSessionPartySubsystem.h"
#include "World/Camping/MythicCampComponent.h"
#include "World/Camping/MythicCampsiteSubsystem.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "ZoneGraphSubsystem.h"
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
#include "GameFramework/CharacterMovementComponent.h"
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

FVector ScatterOffset(uint32 Seed, float Radius) {
    FRandomStream Stream(Seed);
    float Sin, Cos;
    FMath::SinCos(&Sin, &Cos, Stream.FRandRange(0.f, UE_TWO_PI));
    return FVector(Cos, Sin, 0.) * (FMath::Sqrt(Stream.FRand()) * Radius);
}

float GetPreparationDistance(const APawn& Pawn) {
    const auto Preparation = UMythicPopulationSettings::Get().Preparation();
    if (!ensureMsgf(Preparation.IsValid(), TEXT("Mythic Population requires finite preparation limits in ascending order."))) return 0.f;
    return Preparation.ForSpeed(Pawn.GetVelocity().Size2D());
}

EPlaceablePlacementResult FindDeployablePlacement(const UPlaceableFragment& Placeable, const APawn& Placer,
    const FVector& AimOrigin, const FVector& AimDirection, FTransform& OutTransform) {
    const UWorld* World = Placer.GetWorld();
    if (!World) {
        return EPlaceablePlacementResult::NoSurface;
    }

    const FVector TraceEnd = AimOrigin + AimDirection.GetSafeNormal() * Placeable.MaxPlacementReach;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicDeployPlaceable), false, &Placer);
    FHitResult Hit;
    const bool bHit = World->LineTraceSingleByChannel(Hit, AimOrigin, TraceEnd, ECC_Visibility, Params);
    const FVector Point = bHit ? Hit.ImpactPoint : TraceEnd;
    const float Clearance = Placeable.RequiredClearanceRadius;
    const FVector ClearanceCenter = bHit ? Point + Hit.ImpactNormal * (Clearance + UMythicIdentitySettings::Get().GroundClearance) : Point;
    const bool bBlocked = Clearance > 0.0f && World->OverlapBlockingTestByChannel(ClearanceCenter,
        FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(Clearance), Params);
    OutTransform = FTransform(FRotator(0., AimDirection.Rotation().Yaw, 0.), Point);
    const auto Result = Placeable.EvaluatePlacement(UPlaceableFragment::BuildPlacementQuery(bHit, Hit.ImpactPoint, Hit.ImpactNormal,
        TraceEnd, Placer.GetActorLocation(), bBlocked));
    if (Result != EPlaceablePlacementResult::Valid) return Result;
    const auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Population = Living ? Living->GetDomesticPopulation() : nullptr;
    if (!Placeable.bLivestockPen) {
        return Population && Population->Overlaps(Point, Clearance) ? EPlaceablePlacementResult::Obstructed : Result;
    }

    const auto& Settings = UMythicPopulationSettings::Get();
    const float Radius = Settings.PenRadius;
    const auto Facing = OutTransform.GetRotation();
    const FVector Center = Point + Facing.GetForwardVector() * Radius;
    if (!(Radius > 0.f) || (Population && Population->Overlaps(Center, Radius))) return EPlaceablePlacementResult::Obstructed;
    const FVector Up = FVector::UpVector * Settings.PenGroundTolerance;
    // A hit at the gate alone would allow placement over a cliff or through a building.
    if (Settings.PenSupports.IsEmpty()) return EPlaceablePlacementResult::NoSurface;
    for (const auto& Offset : Settings.PenSupports) {
        const FVector Foot = Point + Facing.RotateVector(FVector(Offset, 0.));
        FHitResult Support;
        if (!World->LineTraceSingleByChannel(Support, Foot + Up, Foot - Up, ECC_Visibility, Params)) return EPlaceablePlacementResult::NoSurface;
        if (Support.ImpactNormal.Z < Placeable.GetMinSurfaceNormalZ()) return EPlaceablePlacementResult::SurfaceTooSteep;
    }
    const FVector Extent(Radius, Radius, Settings.GateHeight);
    return World->OverlapBlockingTestByChannel(Center + Up + FVector::UpVector * Extent.Z, Facing, ECC_Pawn,
        FCollisionShape::MakeBox(Extent), Params) ? EPlaceablePlacementResult::Obstructed : Result;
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

        if (Params.bRespectSpawnProtection
            && (Component->IsA<UMythicSpawnProtectionComponent>() || Component->IsA<UMythicShelterAuraComponent>())) {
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

namespace {
struct FPlayerCandidate {
    FNavLocation Floor;
    double Score;
    bool bPartyCamp;
};

bool IsReachable(UWorld& World, const UNavigationSystemV1& Nav, const FNavLocation& From, const FNavLocation& To) {
    if (From.NodeRef == To.NodeRef) return true;
    const ANavigationData* Data = Nav.GetDefaultNavDataInstance();
    if (!Data) return false;
    FPathFindingQuery Query(&World, *Data, From.Location, To.Location);
    Query.SetAllowPartialPaths(false);
    return Nav.TestPathSync(Query);
}

// A roof can have its own nav polygon with no path to the rest of the island.
bool FindApproach(UWorld& World, UNavigationSystemV1& Nav, const FNavLocation& From, const FNavLocation& Anchor,
                  const FMythicPlacementParams& Params, const AActor* Ignore, FMythicPlayerSite& Site) {
    const auto* Data = Nav.GetDefaultNavDataInstance();
    if (!Data) return false;
    FPathFindingQuery Query(&World, *Data, From.Location, Anchor.Location);
    Query.SetRequireNavigableEndLocation(false);
    const auto Result = Nav.FindPathSync(Query);
    if (!Result.IsSuccessful() || !Result.Path || Result.Path->GetPathPoints().IsEmpty()) return false;
    if (Anchor.NodeRef && !Result.IsPartial()) return true;

    const auto& Settings = UMythicIdentitySettings::Get();
    const auto& Foot = Result.Path->GetPathPoints().Last().Location;
    if (FVector::DistSquaredXY(Foot, Site.Origin) > FMath::Square(Settings.LocalScatterRadius)) return false;
    const auto Center = Foot + FVector::UpVector * (Params.CapsuleHalfHeight + Settings.GroundClearance);
    if (CheckPreparedSpawn(&World, Params, Center, Ignore, {}) != EMythicSpawnPlacementResult::Ready) return false;
    Site.Recovery = Center;
    return true;
}

void CollectAllies(APlayerController& Player, TArray<APawn*>& Allies) {
    const auto* Party = Player.GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>();
    if (!Party || !Party->IsCooperative()) return;
    TArray<AMythicPlayerController*> Controllers;
    Party->GetReadyControllers(Controllers);
    for (auto* Controller : Controllers) {
        if (Controller == &Player) continue;
        auto* Pawn = Controller->GetPawn().Get();
        const auto* Life = UMythicLifeComponent::FindHealthComponent(Pawn);
        if (Life && Life->IsInitialized() && !Life->IsDead() && !Life->IsDowned()) Allies.Add(Pawn);
    }
}

void CollectCamps(UWorld& World, const AMythicPlayerState& State, TConstArrayView<APawn*> Allies,
                  const FMythicPlayerSite& Site, TArray<FVector>& Camps) {
    auto* Camping = World.GetSubsystem<UMythicCampsiteSubsystem>();
    if (!Camping) return;
    const auto Key = State.GetCanonicalPlayerKey();
    for (const auto& Camp : Camping->GetResolvedCamps()) {
        const auto* Anchor = Camp.Anchor.Get();
        if (!Anchor || !Site.InRange(Camp.Center)) continue;
        const auto& Owner = Anchor->GetOwnerPlayerKey();
        if (Owner.IsEmpty()) continue;
        if (Owner == Key || Allies.ContainsByPredicate([&Owner](const APawn* Pawn) {
            const auto* Member = Pawn->GetPlayerState<AMythicPlayerState>();
            return Member && Member->GetCanonicalPlayerKey() == Owner;
        })) Camps.Add(Camp.Center);
    }
}
}

bool FindPlayerSite(APlayerController& Player, const UClass* PawnClass, TOptional<FVector> Death,
                    uint32 Attempt, FMythicPlayerSite& Site) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicIdentity_PlayerPlacement);
    Site = {};
    auto* World = Player.GetWorld();
    const auto* State = Player.GetPlayerState<AMythicPlayerState>();
    if (!World || !State || !Player.HasAuthority() || !PawnClass) return false;
    const auto& Settings = UMythicIdentitySettings::Get();
    FMythicPlacementParams Params(Settings);
    SetCapsuleDimensions(PawnClass, Params);
    const FVector Lift = FVector::UpVector * (Params.CapsuleHalfHeight + Settings.GroundClearance);
    if (!Death && State->GetLoginTransform()) {
        Site.Transform = *State->GetLoginTransform();
        Site.Transform.AddToTranslation(Lift);
        return !Site.Transform.ContainsNaN();
    }
    TArray<APawn*> Allies;
    CollectAllies(Player, Allies);
    if (!Death && Allies.IsEmpty()) {
        auto* Mode = World->GetAuthGameMode();
        const AActor* First = Mode ? Mode->FindPlayerStart(&Player) : nullptr;
        if (!First) return false;
        Site.Transform = FTransform(First->GetActorRotation(), First->GetActorLocation());
        return true;
    }

    const auto& Policy = Settings.PlayerPlacement;
    const auto& Band = Death ? Policy.Rise : Policy.Join;
    Site.Origin = Death ? Death.GetValue() : Allies[0]->GetActorLocation();
    Site.MinDistanceSq = FMath::Square(double(Band.Minimum));
    Site.MaxDistanceSq = FMath::Square(double(Band.Maximum));
    auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if (!Nav || !Policy.IsValid() || Site.Origin.ContainsNaN()) return false;
    Params.bRespectSpawnProtection = false;
    Params.bRequireOutdoorSpace = false;
    Params.bRequireConcealment = false;
    const FVector Foot = Site.Origin - Lift;
    FNavLocation Anchor;
    if (!TryProjectPlacementAnchor(*World, *Nav, Params, Foot, Anchor)) {
        if (Attempt == 0) return false;
        Anchor = FNavLocation(Foot);
    }
    Params.bFindOutdoorGround = true;
    Params.NavExtent = Settings.NavProjectionExtent;

    const auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Grid = Living ? Living->GetTerritoryGrid() : nullptr;
    const auto* Towns = Living ? Living->GetSettlementRegistry() : nullptr;
    const auto* Standing = State->GetFactionStanding();
    const auto* Roads = World->GetSubsystem<UZoneGraphSubsystem>();
    FZoneGraphTagFilter Routes;
    if (Roads) {
        for (const auto Name : Policy.RouteTags) Routes.AnyTags.Add(Roads->GetTagByName(Name));
    }
    const FMythicNpcArrivalQuery Threats(*State, Allies, Site.Origin, Band.Maximum);
    TArray<FVector> Camps;
    CollectCamps(*World, *State, Allies, Site, Camps);
    const auto& Viewers = FMythicMassViewers::Read(*World);
    TArray<FPlayerCandidate, TInlineAllocator<32>> Candidates;
    const auto Hostile = [Standing](FMythicFactionId Faction) {
        return Standing && Faction.IsValid() && Standing->GetStanding(Faction) <= Standing->GetHostileThreshold();
    };
    const auto Consider = [&](FVector Probe, bool bPartyCamp) {
        FNavLocation Floor;
        if (!TryProjectPlacementAnchor(*World, *Nav, Params, Probe, Floor)) return;
        const FVector Center = Floor.Location + Lift;
        if (!Site.InRange(Center)) return;
        const auto Cell = Grid ? Grid->WorldToCell(Center) : FMythicCellCoord();
        if (Grid && !Grid->IsValidCoord(Cell)) return;
        const auto* Town = Towns ? Towns->GetSettlementAtCell(Cell) : nullptr;
        const bool bHostile = (Town && (Town->bIsHostileCamp || Hostile(Town->GoverningFaction)))
            || (Grid && Hostile(Grid->GetDominantFaction(Cell)));
        if (CheckSpawn(World, Params, Center, Player.GetPawn()) != EMythicSpawnPlacementResult::Ready) return;
        for (const auto& Viewer : Viewers.All()) {
            if (Viewer.Controller.Get() == &Player) continue;
            const auto Seen = Observe(Viewer, Center, Params.CapsuleRadius, Params.CapsuleHalfHeight, nullptr, {});
            if (Seen == EObservation::Clearance || (!Death && Seen == EObservation::Visible)) return;
        }

        double Proximity;
        if (!Threats.IsConcealed(Center, Proximity)) return;
        double Score = -Policy.Awareness * Proximity;
        if (Grid) Score -= static_cast<int32>(Grid->GetCellDangerTier(Cell)) * Policy.Danger;
        if (bHostile) Score -= Policy.HostileLand;
        if (Town && !bHostile) Score += Policy.Refuge;
        if (IsOccluded(*World, Site.Origin, Center, Player.GetPawn(), nullptr)) Score += Policy.Cover;
        if (Roads && Routes.AnyTags != FZoneGraphTagMask::None) {
            FZoneGraphLaneLocation Lane;
            float DistanceSq;
            if (Roads->FindNearestLane(FBox::BuildAABB(Floor.Location, FVector(Policy.RouteRadius)), Routes, Lane, DistanceSq)
                && DistanceSq <= FMath::Square(Policy.RouteRadius)) Score += Policy.Route;
        }
        double Nearest = Band.Maximum;
        for (const auto* Ally : Allies) Nearest = FMath::Min(Nearest, FVector::Dist2D(Center, Ally->GetActorLocation()));
        Score += Policy.Party * (1. - Nearest / Band.Maximum);
        Candidates.Add({Floor, Score, bPartyCamp && !bHostile});
    };

    for (const auto& Camp : Camps) Consider(Camp, true);
    const uint32 Seed = HashCombineFast(GetTypeHash(State->GetPersistentEntityId()), Attempt);
    const float Angle = FRandomStream(Seed).FRandRange(0.f, UE_TWO_PI);
    for (int32 Index = 0; Index < Policy.Samples; ++Index) {
        const float Theta = Angle + GoldenAngleRadians * Index;
        const double Fraction = (Index + 0.5) / Policy.Samples;
        const double Distance = FMath::Sqrt(FMath::Lerp(Site.MinDistanceSq, Site.MaxDistanceSq, Fraction));
        Consider(Site.Origin + FVector(FMath::Cos(Theta), FMath::Sin(Theta), 0.) * Distance, false);
    }
    // Test reachability in preference order to avoid a path search for every sample.
    Candidates.StableSort([](const FPlayerCandidate& A, const FPlayerCandidate& B) {
        if (A.bPartyCamp != B.bPartyCamp) return A.bPartyCamp;
        return A.Score > B.Score;
    });
    for (const auto& Candidate : Candidates) {
        const bool bReachable = Attempt == 0
            ? IsReachable(*World, *Nav, Candidate.Floor, Anchor)
            : FindApproach(*World, *Nav, Candidate.Floor, Anchor, Params, Player.GetPawn(), Site);
        if (!bReachable) continue;
        const auto Center = Candidate.Floor.Location + Lift;
        Site.Transform = FTransform(FRotator(0., (Site.Origin - Center).Rotation().Yaw, 0.), Center);
        return true;
    }
    return false;
}

bool FindStepDown(const ACharacter& Carrier, const ACharacter& Passenger, FVector& OutCenter) {
    const auto& World = *Carrier.GetWorld();
    const auto* Movement = Passenger.GetCharacterMovement();
    const auto* Base = Carrier.GetCapsuleComponent();
    const auto& Settings = UMythicIdentitySettings::Get();
    FMythicPlacementParams Site(Settings);
    Passenger.GetCapsuleComponent()->GetScaledCapsuleSize(Site.CapsuleRadius, Site.CapsuleHalfHeight);
    Site.bRespectSpawnProtection = Site.bRequireConcealment = Site.bRequireOutdoorSpace = false;
    const auto Shape = FCollisionShape::MakeCapsule(Site.CapsuleRadius, Site.CapsuleHalfHeight);
    const auto Origin = Carrier.GetActorLocation() + FVector::UpVector * (Site.CapsuleHalfHeight - Base->GetScaledCapsuleHalfHeight());
    const auto Offset = Carrier.GetActorRightVector() * (Base->GetScaledCapsuleRadius() + 2.f * Site.CapsuleRadius);
    const auto Step = FVector::UpVector * Movement->MaxStepHeight;
    const auto Lift = FVector::UpVector * Settings.GroundClearance;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicStepDown), false, &Carrier);
    Query.AddIgnoredActor(&Passenger);
    const auto* PC = Carrier.GetController<APlayerController>();
    const auto* View = PC ? FMythicMassViewers::Read(World).Find(*PC) : nullptr;
    const auto Forward = View ? View->Orientation.GetForwardVector() : Carrier.GetViewRotation().Vector();
    const auto Behind = -Forward * (Site.CapsuleHalfHeight + 2.f * Site.CapsuleRadius);
    const auto Camera = FCollisionShape::MakeCapsule(Site.CapsuleRadius,
        FMath::Max(Site.CapsuleRadius, Site.CapsuleHalfHeight - Site.CapsuleRadius));
    double BestClearance = -1.;
    // A player can step into a gap too narrow for the navigation mesh. Test the actual capsule on the way out and down.
    for (int32 Index = 0; Index < Site.RetryBudget; ++Index) {
        const auto Point = Origin + Offset.RotateAngleAxisRad(UE_TWO_PI * Index / Site.RetryBudget, FVector::UpVector);
        FHitResult Hit;
        if (!World.SweepSingleByChannel(Hit, Point + Step, Point - Step, FQuat::Identity, ECC_Pawn, Shape, Query)
            || !Movement->IsWalkable(Hit) || Cast<APawn>(Hit.GetActor())) continue;
        const auto Center = Hit.Location + Lift;
        if (FMath::Abs(Center.Z - Origin.Z) > Movement->MaxStepHeight
            || CheckSpawn(&World, Site, Center, &Passenger) != EMythicSpawnPlacementResult::Ready) continue;
        const double Height = FMath::Max(Origin.Z + Lift.Z, Center.Z);
        if (World.SweepTestByChannel(FVector(Origin.X, Origin.Y, Height), FVector(Point.X, Point.Y, Height),
            FQuat::Identity, ECC_Pawn, Shape, Query)) continue;
        // A blocked camera should never strand the rider. Keep the best physically safe exit.
        FHitResult Obstruction;
        if (!World.SweepSingleByChannel(Obstruction, Center, Center + Behind, FQuat::Identity, ECC_Camera, Camera, Query)) {
            OutCenter = Center;
            return true;
        }
        if (Obstruction.Distance > BestClearance) {
            BestClearance = Obstruction.Distance;
            OutCenter = Center;
        }
    }
    return BestClearance >= 0.;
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

    FNavLocation Goal;
    if (Params.ReachableGoal && !TryProjectPlacementAnchor(*World, *Nav, Params, *Params.ReachableGoal, Goal)) return false;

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
            const bool bReachable = Params.ReachableGoal ? IsReachable(*World, *Nav, Site, Goal)
                : !bHasAnchor || !Params.bRequireReachability || IsReachable(*World, *Nav, Anchor, Site);
            if (!bReachable) {
                if (OutResult) *OutResult = EMythicSpawnPlacementResult::NavigationUnavailable;
                continue;
            }
            OutTransform = FTransform(FRotator(0.0f, Stream.FRandRange(0.0f, 360.0f), 0.0f), Center);
            return true;
        }
    }
    return false;
}
}
