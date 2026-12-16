#include "Replication/MythicMassViewers.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicReplicationSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

bool FMythicMassViewer::Intersects(const FVector &Point, double Radius) const {
    if (!bPerspective) return true;
    const FVector Local = Orientation.UnrotateVector(Point - Eye);
    return Local.X >= -Radius
        && FMath::Abs(Local.Y) * Horizontal.X - Local.X * Horizontal.Y <= Radius
        && FMath::Abs(Local.Z) * Vertical.X - Local.X * Vertical.Y <= Radius;
}

const FMythicMassViewers &FMythicMassViewers::Read(const UWorld &World) {
    check(IsInGameThread());
    static const FMythicMassViewers Empty;
    auto *Players = World.GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (!Players) return Empty;
    auto &Projection = Players->MassViewers;
    if (Projection.Frame != GFrameCounter) {
        if (auto *LOD = World.GetSubsystem<UMassLODSubsystem>()) {
            Projection.Capture(World, *Players, *LOD);
        } else {
            Projection.Frame = GFrameCounter;
            Projection.Rows.Reset();
            Projection.Eyes.Reset();
            Projection.CellGrid.Reset();
            Projection.PlayerCount = 0;
            Projection.Coverage = 0.;
        }
    }
    return Projection;
}

void FMythicMassViewers::Capture(const UWorld &World, const UMythicPlayerRegistrySubsystem &Players, UMassLODSubsystem &LOD) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicReplication_ViewerProjection);
    Frame = GFrameCounter;
    ++Captures;
    Rows.Reset();
    Eyes.Reset();
    PlayerCount = 0;
    CellGrid.Reset();
    const auto &Config = UMythicReplicationSettings::Get();
    const double Margin = FMath::DegreesToRadians(UMythicIdentitySettings::Get().ViewMarginDegrees);
    // Mass also gathers streaming sources and editor viewports. Only real players create gameplay demand.
    for (const FViewerInfo &Source : LOD.GetSynchronizedViewers()) {
        if (!Source.Handle.IsValid()) continue;
        auto *Controller = Source.GetPlayerController();
        if (!IsValid(Controller) || Controller->GetWorld() != &World) continue;
        APawn *Pawn = Controller->GetPawn().Get();
        if (auto* Seat = Cast<AMythicRiddenPawn>(Pawn); Seat && Seat->GetOccupant().Rider.Get()) Pawn = Seat->GetOccupant().Rider.Get();
        const APlayerCameraManager *Camera = Controller->PlayerCameraManager;
        if (!Pawn && !Camera) continue;

        auto &Row = Rows.AddDefaulted_GetRef();
        Row.Handle = Source.Handle;
        Row.Controller = Controller;
        Row.bLocal = Controller->IsLocalController();
        Row.ViewTarget = Controller->GetViewTarget();
        if (Pawn) {
            ++PlayerCount;
            Row.bTracksBody = true;
            Row.Pawn = Pawn;
            Row.Location = Pawn->GetActorLocation();
            Row.PreparationDistance = MythicPlacement::GetPreparationDistance(*Pawn);
            const auto *Player = Cast<AMythicCharacter_Player>(Pawn);
            if (const auto *Component = Player ? Player->GetEntityPresentationComponent_Implementation() : nullptr) {
                Row.Instance = Component->GetPresentationInstance();
                Row.Entity = Players.FindPlayerEntity(Row.Instance);
            }
            // A streamed world can be ready before the owner agrees on a walkable floor.
            FVector Pending;
            Row.bLoading = (!Row.bLocal && !Controller->HasClientLoadedCurrentWorld())
                || (Player && Player->GetPendingSpawnGroundingAnchor(Pending));
        }

        const bool bCameraReady = Camera && Camera->GetCameraCacheTime() > 0.f
            && !Source.Location.ContainsNaN() && !Source.Rotation.ContainsNaN();
        Row.Eye = !bCameraReady && Pawn ? Pawn->GetPawnViewLocation() : Source.Location;
        Row.Orientation = (!bCameraReady && Pawn ? Controller->GetControlRotation() : Source.Rotation).Quaternion();
        if (Row.bLocal && (Pawn || bCameraReady)) Eyes.Add(Row.Eye);
        const auto *View = bCameraReady ? &Camera->GetCameraCacheView() : nullptr;
        Row.bPerspective = !View || View->ProjectionMode == ECameraProjectionMode::Perspective;
        if (!Row.bPerspective) continue;

        // Remote controllers have no local viewport. Keep the wider vertical cone until an aspect is known.
        const float Fov = !Row.bLocal && View ? View->FOV : Source.FOV;
        const float Aspect = Row.bLocal ? Source.AspectRatio
            : (View && View->bConstrainAspectRatio ? View->AspectRatio : Config.MinimumViewAspect);
        if (!FMath::IsFinite(Fov) || Fov <= 0.f || !FMath::IsFinite(Aspect) || Aspect <= 0.f) {
            Row.bPerspective = false;
            continue;
        }
        const double HalfAngle = FMath::DegreesToRadians(FMath::Clamp(Fov * 0.5f, Config.MinimumViewHalfAngle, Config.MaximumViewHalfAngle));
        const double Height = FMath::Atan(FMath::Tan(HalfAngle) / FMath::Clamp(Aspect, Config.MinimumViewAspect, Config.MaximumViewAspect));
        FMath::SinCos(&Row.Horizontal.Y, &Row.Horizontal.X, FMath::Min(HalfAngle + Margin, UE_DOUBLE_HALF_PI));
        FMath::SinCos(&Row.Vertical.Y, &Row.Vertical.X, FMath::Min(Height + Margin, UE_DOUBLE_HALF_PI));
    }

    // A party standing together sees one crowd. Let the budget grow continuously until the preparation ranges separate.
    Coverage = 0.;
    for (const auto& Viewer : Rows) {
        if (!Viewer.bTracksBody) continue;
        double Shared = 1.;
        for (const auto& Other : Rows) {
            if (&Viewer == &Other || !Other.bTracksBody) continue;
            const double Reach = Viewer.PreparationDistance + Other.PreparationDistance;
            if (Reach <= 0.) continue;
            Shared += FMath::Max(0., 1. - FVector::Dist2D(Viewer.Location, Other.Location) / Reach);
        }
        Coverage += 1. / Shared;
    }
}

const FMythicMassViewer *FMythicMassViewers::Find(const APlayerController &Controller) const {
    return Rows.FindByPredicate([&](const FMythicMassViewer &Row) { return Row.Controller.Get() == &Controller; });
}

TConstArrayView<FMythicCellCoord> FMythicMassViewers::Cells(const UMythicTerritoryGrid &Grid, bool bDistinct) const {
    if (CellGrid.Get() != &Grid) {
        CellGrid = &Grid;
        PlayerCells.Reset();
        DistinctCells.Reset();
        for (const auto &Row : Rows) {
            if (!Row.bTracksBody) continue;
            const auto Cell = Grid.WorldToCell(Row.Location);
            PlayerCells.Add(Cell);
            DistinctCells.AddUnique(Cell);
        }
    }
    return bDistinct ? DistinctCells : PlayerCells;
}

bool FMythicMassViewers::WithinRange(const FVector &Point, double Radius) const {
    const double RadiusSquared = FMath::Square(Radius);
    for (const auto &Row : Rows) {
        if (Row.bTracksBody && FVector::DistSquaredXY(Row.Location, Point) <= RadiusSquared) return true;
    }
    return false;
}

APawn *FMythicMassViewers::NearestPawn(const FVector &Location, double Radius) const {
    APawn *Best = nullptr;
    double Limit = FMath::Square(Radius);
    for (const auto &Row : Rows) {
        const double Distance = FVector::DistSquared(Location, Row.Location);
        if (Distance <= Limit && Row.Pawn.IsValid()) {
            Limit = Distance;
            Best = Row.Pawn.Get();
        }
    }
    return Best;
}

double FMythicMassViewers::LocalEyeDistanceSquared(const FVector &Location) const {
    double Nearest = TNumericLimits<double>::Max();
    for (const auto &Eye : Eyes) Nearest = FMath::Min(Nearest, FVector::DistSquared(Eye, Location));
    return Nearest;
}

double FMythicMassViewers::NearestSquared(const FVector &Position, double ExtraRange, int32 *OutIndex) const {
    double Best = TNumericLimits<double>::Max();
    int32 Nearest = INDEX_NONE;
    for (int32 Index = 0; Index < Rows.Num(); ++Index) {
        const auto &Row = Rows[Index];
        if (!Row.bTracksBody) continue;
        const double Distance = FVector::DistSquaredXY(Row.Location, Position);
        if (Distance < Best && Distance <= FMath::Square(Row.PreparationDistance + ExtraRange)) {
            Nearest = Index;
            Best = Distance;
        }
    }
    if (OutIndex) *OutIndex = Nearest;
    return Best;
}
