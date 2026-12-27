#include "World/Switches/MythicMovingPartSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "NavigationSystem.h"
#include "World/Props/MythicPropSubsystem.h"
#include "World/Switches/MythicDoorArea.h"
#include "World/Switches/MythicMovingPartComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicMovingPartSubsystem)

namespace {
bool StopsWalkers(const UMythicMovingPartComponent& Settings) {
    return Settings.IsQueryCollisionEnabled() && Settings.GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block;
}

/** Where the moving part that was hit stands, or nothing for any other thing. */
TOptional<FTransform> FindHitPart(const FHitResult& Hit, TConstArrayView<TObjectPtr<UInstancedStaticMeshComponent>> Shared) {
    const auto* Mesh = Cast<UStaticMeshComponent>(Hit.GetComponent());
    if (!Mesh) return {};
    if (Mesh->IsA<UMythicMovingPartComponent>()) return Mesh->GetComponentTransform();
    FTransform Place;
    const auto* Copies = Cast<UInstancedStaticMeshComponent>(Mesh);
    return Copies && Shared.Contains(Copies) && Copies->GetInstanceTransform(Hit.Item, Place, true) ? Place : TOptional<FTransform>();
}

/** A character's body is its root. The triggers and held items around it are Pawns to a query too. */
bool IsBody(const FOverlapResult& Near) {
    const auto* Actor = Near.GetActor();
    return Actor && Actor->GetRootComponent() == Near.GetComponent();
}
}

bool UMythicMovingPartSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

TStatId UMythicMovingPartSubsystem::GetStatId() const {
    RETURN_QUICK_DECLARE_CYCLE_STAT(UMythicMovingPartSubsystem, STATGROUP_Tickables);
}

void UMythicMovingPartSubsystem::OnWorldBeginPlay(UWorld& World) {
    Super::OnWorldBeginPlay(World);
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::AddLevel);
    FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &ThisClass::RemoveLevel);
    for (auto* Level : World.GetLevels()) AddLevel(Level, &World);
}

void UMythicMovingPartSubsystem::Deinitialize() {
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
    Parts.Reset();
    Super::Deinitialize();
}

void UMythicMovingPartSubsystem::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    const auto* Cell = Cast<UMythicMovingPartCell>(Level->GetAssetUserDataOfClass(UMythicMovingPartCell::StaticClass()));
    if (!Cell) return;
    // A level that was there from the start can also be reported as added.
    RemoveParts([Cell](const FPart& Part) { return Part.Cell == Cell; });
    for (const auto& Source : Cell->Sources) {
        auto& Mesh = FindMesh(*Source.Settings);
        for (const auto& Spot : Source.Spots) {
            FPart Part;
            Part.Settings = Source.Settings;
            Part.Cell = Cell;
            Part.Rest = Spot.Rest;
            Part.Mesh = &Mesh;
            Part.Instance = Mesh.AddInstanceById(Spot.Rest, true);
            AddPart(Spot.Switch, MoveTemp(Part));
        }
    }
}

void UMythicMovingPartSubsystem::RemoveLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    const auto* Cell = Cast<UMythicMovingPartCell>(Level->GetAssetUserDataOfClass(UMythicMovingPartCell::StaticClass()));
    if (Cell) RemoveParts([Cell](const FPart& Part) { return Part.Cell == Cell; });
}

void UMythicMovingPartSubsystem::Add(UMythicMovingPartComponent& Component, const FGuid& Switch) {
    FPart Part;
    Part.Settings = &Component;
    Part.Own = &Component;
    Part.Rest = Component.GetComponentTransform();
    AddPart(Switch, MoveTemp(Part));
}

void UMythicMovingPartSubsystem::Remove(const UMythicMovingPartComponent& Component) {
    RemoveParts([&Component](const FPart& Part) { return Part.Own == &Component; });
}

void UMythicMovingPartSubsystem::AddPart(const FGuid& Switch, FPart Part) {
    Part.Travel = Used.Contains(Switch) ? 1.f : 0.f;
    Pose(Part);
    BlockRoutes(Switch, Part);
    Parts.FindOrAdd(Switch).Add(MoveTemp(Part));
}

void UMythicMovingPartSubsystem::RemoveParts(TFunctionRef<bool(const FPart&)> IsGone) {
    for (auto It = Parts.CreateIterator(); It; ++It) {
        It->Value.RemoveAllSwap([&](FPart& Part) {
            if (!IsGone(Part)) return false;
            ClearRoutes(Part);
            if (auto* Mesh = Part.Mesh.Get()) Mesh->RemoveInstanceById(Part.Instance);
            return true;
        });
        if (It->Value.IsEmpty()) It.RemoveCurrent();
    }
}

void UMythicMovingPartSubsystem::Pose(const FPart& Part) const {
    const auto* Settings = Part.Settings.Get();
    if (!Settings) return;
    const auto Place = Settings->FindPose(Part.Rest, Part.Travel);
    if (auto* Own = Part.Own.Get()) Own->SetWorldTransform(Place);
    if (auto* Mesh = Part.Mesh.Get()) Mesh->UpdateInstanceTransformById(Part.Instance, Place, true, true);
}

void UMythicMovingPartSubsystem::BlockRoutes(const FGuid& Switch, FPart& Part) const {
    const auto* Settings = Part.Settings.Get();
    if (!Settings || !StopsWalkers(*Settings) || GetWorld()->IsNetMode(NM_Client)) return;
    TArray<FAreaNavModifier> Obstacles;
    const TSubclassOf<UNavArea> Area = Part.Travel > 0.f ? UNavArea_Null::StaticClass()
        : Locked.Contains(Switch) ? UMythicLockedDoorArea::StaticClass() : UMythicDoorArea::StaticClass();
    FMythicPropLayout::AddObstacles(*Settings, Settings->FindPose(Part.Rest, Part.Travel), Obstacles, Area);
    Part.Obstacle = GetWorld()->GetSubsystemChecked<UMythicPropSubsystem>()->BlockRoutes(MoveTemp(Obstacles));
}

void UMythicMovingPartSubsystem::ClearRoutes(FPart& Part) const {
    if (Part.Obstacle.IsValid()) UNavigationSystemV1::RemoveNavigationElement(GetWorld(), Part.Obstacle);
    Part.Obstacle = {};
}

UInstancedStaticMeshComponent& UMythicMovingPartSubsystem::FindMesh(const UMythicMovingPartComponent& Settings) {
    const FMythicPropMeshKey Key(Settings);
    if (const auto* Index = MeshIndex.Find(Key)) return *Meshes[*Index];
    auto* World = GetWorld();
    auto* Mesh = NewObject<UInstancedStaticMeshComponent>(World->GetWorldSettings(), NAME_None, RF_Transient);
    Key.InitComponent(*Mesh);
    Mesh->SetMobility(EComponentMobility::Movable);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->RegisterComponentWithWorld(World);
    MeshIndex.Add(Key, Meshes.Add(Mesh));
    return *Mesh;
}

void UMythicMovingPartSubsystem::Follow(TConstArrayView<FGuid> NowUsed) {
    const TSet<FGuid> Next(NowUsed);
    const auto Changed = Used.Difference(Next).Union(Next.Difference(Used));
    Used = Next;
    const bool bAudible = !GetWorld()->IsNetMode(NM_DedicatedServer);
    for (const auto& Switch : Changed) {
        auto* Row = Parts.Find(Switch);
        if (!Row) continue;
        Moving.Add(Switch);
        for (auto& Part : *Row) {
            ClearRoutes(Part);
            const auto* Settings = Part.Settings.Get();
            if (bAudible && Settings && Settings->MoveSound) {
                UGameplayStatics::PlaySoundAtLocation(this, Settings->MoveSound, Settings->FindPose(Part.Rest, Part.Travel).GetLocation());
            }
        }
    }
}

void UMythicMovingPartSubsystem::Restore(TConstArrayView<FGuid> NowUsed) {
    Used = TSet<FGuid>(NowUsed);
    Moving.Reset();
    for (auto& [Switch, Row] : Parts) {
        const float Travel = Used.Contains(Switch) ? 1.f : 0.f;
        for (auto& Part : Row) {
            ClearRoutes(Part);
            Part.Travel = Travel;
            Pose(Part);
            BlockRoutes(Switch, Part);
        }
    }
}

void UMythicMovingPartSubsystem::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    for (auto It = Moving.CreateIterator(); It; ++It) {
        const float Goal = Used.Contains(*It) ? 1.f : 0.f;
        bool bArrived = true;
        auto* Row = Parts.Find(*It);
        for (int32 Index = 0; Row && Index < Row->Num(); ++Index) {
            auto& Part = (*Row)[Index];
            const auto* Settings = Part.Settings.Get();
            if (!Settings) continue;
            Part.Travel = Settings->MoveSeconds > 0.f
                ? FMath::FInterpConstantTo(Part.Travel, Goal, DeltaSeconds, 1.f / Settings->MoveSeconds) : Goal;
            Pose(Part);
            bArrived &= Part.Travel == Goal;
        }
        if (!bArrived) continue;
        for (int32 Index = 0; Row && Index < Row->Num(); ++Index) BlockRoutes(*It, (*Row)[Index]);
        It.RemoveCurrent();
    }
}

bool UMythicMovingPartSubsystem::BlocksSight(const UWorld& World, const FVector& Eye, const FVector& Aim,
    ECollisionChannel Channel, FCollisionQueryParams Query) {
    FHitResult Hit;
    if (!World.LineTraceSingleByChannel(Hit, Eye, Aim, Channel, Query)) return false;
    const auto* Parts = World.GetSubsystem<UMythicMovingPartSubsystem>();
    const auto Place = Parts ? FindHitPart(Hit, Parts->Meshes) : TOptional<FTransform>();
    if (!Place || !CastChecked<UStaticMeshComponent>(Hit.GetComponent())->GetStaticMesh()->GetBoundingBox().IsInsideOrOn(
        Place->InverseTransformPosition(Aim))) return true;
    Query.AddIgnoredComponent(Hit.GetComponent());
    return World.LineTraceTestByChannel(Hit.ImpactPoint, Aim, Channel, Query);
}

FVector UMythicMovingPartSubsystem::FindSurface(const FGuid& Switch, const FVector& Eye, const FVector& Aim) const {
    const auto* Row = Parts.Find(Switch);
    for (int32 Index = 0; Row && Index < Row->Num(); ++Index) {
        const auto& Part = (*Row)[Index];
        const auto* Settings = Part.Settings.Get();
        const auto* Mesh = Settings ? Settings->GetStaticMesh().Get() : nullptr;
        if (!Mesh) continue;
        const auto Pose = Settings->FindPose(Part.Rest, Part.Travel);
        const auto Box = Mesh->GetBoundingBox();
        const FVector Inside = Pose.InverseTransformPosition(Aim);
        if (!Box.IsInsideOrOn(Inside)) continue;
        FVector Place, Normal;
        float Share = 0.f;
        const bool bOutside = FMath::LineExtentBoxIntersection(Box, Pose.InverseTransformPosition(Eye), Inside, FVector::ZeroVector, Place, Normal, Share);
        return bOutside ? FMath::Lerp(Eye, Aim, FMath::Max(0.f, Share - UE_KINDA_SMALL_NUMBER)) : Eye;
    }
    return Aim;
}

void UMythicMovingPartSubsystem::SetLocked(const FGuid& Switch, bool bLocked) {
    if (Locked.Contains(Switch) == bLocked) return;
    if (bLocked) Locked.Add(Switch);
    else Locked.Remove(Switch);
    auto* Row = Moving.Contains(Switch) ? nullptr : Parts.Find(Switch);
    for (int32 Index = 0; Row && Index < Row->Num(); ++Index) {
        ClearRoutes((*Row)[Index]);
        BlockRoutes(Switch, (*Row)[Index]);
    }
}

FGuid UMythicMovingPartSubsystem::FindClosed(const FVector& Place, double Reach) const {
    FGuid Nearest;
    double Best = FMath::Square(Reach);
    for (const auto& [Switch, Row] : Parts) {
        for (const auto& Part : Row) {
            const auto* Settings = Part.Travel > 0.f ? nullptr : Part.Settings.Get();
            const auto* Mesh = Settings && StopsWalkers(*Settings) ? Settings->GetStaticMesh().Get() : nullptr;
            if (!Mesh) continue;
            const auto Box = Mesh->GetBoundingBox().TransformBy(Settings->FindPose(Part.Rest, 0.f));
            const double Distance = FVector::DistSquaredXY(Box.GetClosestPointTo(Place), Place);
            if (Distance > Best) continue;
            Best = Distance;
            Nearest = Switch;
        }
    }
    return Nearest;
}

bool UMythicMovingPartSubsystem::IsClear(const FGuid& Switch) const {
    const auto* Row = Parts.Find(Switch);
    const float Goal = Used.Contains(Switch) ? 0.f : 1.f;
    TArray<FOverlapResult> Near;
    for (int32 Index = 0; Row && Index < Row->Num(); ++Index) {
        const auto& Part = (*Row)[Index];
        const auto* Settings = Part.Settings.Get();
        const auto* Mesh = Settings ? Settings->GetStaticMesh().Get() : nullptr;
        if (!Mesh || !StopsWalkers(*Settings)) continue;
        const auto Place = Settings->FindPose(Part.Rest, Goal);
        const auto Box = Mesh->GetBoundingBox();
        const auto Shape = FCollisionShape::MakeBox(Box.GetExtent() * Place.GetScale3D().GetAbs());
        GetWorld()->OverlapMultiByObjectType(Near, Place.TransformPosition(Box.GetCenter()), Place.GetRotation(),
            FCollisionObjectQueryParams(ECC_Pawn), Shape, FCollisionQueryParams(SCENE_QUERY_STAT(MythicMovingPartClear)));
        if (Near.ContainsByPredicate(IsBody)) return false;
    }
    return true;
}
