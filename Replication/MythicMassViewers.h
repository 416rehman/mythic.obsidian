#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MassLODSubsystem.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class APawn;
class UMythicPlayerRegistrySubsystem;
class UMythicTerritoryGrid;

// The stock handle owns viewer lifetime. Body demand follows the pawn even when its camera looks elsewhere.
struct MYTHIC_API FMythicMassViewer {
    FMassViewerHandle Handle;
    TWeakObjectPtr<APlayerController> Controller;
    TWeakObjectPtr<AActor> ViewTarget;
    TWeakObjectPtr<APawn> Pawn;
    FMythicEntityPresentationInstance Instance;
    FMythicEntityId Character;
    FMassEntityHandle Entity;
    FVector Location = FVector::ZeroVector;
    FVector Eye = FVector::ZeroVector;
    FQuat Orientation = FQuat::Identity;
    FVector2D Horizontal = FVector2D::ZeroVector;
    FVector2D Vertical = FVector2D::ZeroVector;
    float PreparationDistance = 0.f;
    bool bTracksBody = false;
    bool bPerspective = false;
    bool bLoading = false;
    bool bLocal = false;

    bool Intersects(const FVector &Point, double Radius) const;
};

class MYTHIC_API FMythicMassViewers {
public:
    /** Borrow until the end of this world frame. Clients receive only their own stock viewers. Other threads can read them once the game
     * thread has in the same frame. */
    static const FMythicMassViewers &Read(const UWorld &World);
    /** Mass detail selection needs the original views, including cameras with no pawn. */
    static void CollectForReplication(const UMassLODSubsystem &LOD, TConstArrayView<FMassViewerHandle> Handles, TArray<FViewerInfo> &Out);
    TConstArrayView<FMythicMassViewer> All() const { return Rows; }
    const FMythicMassViewer *Find(const APlayerController &Controller) const;
    TConstArrayView<FMythicCellCoord> Cells(const UMythicTerritoryGrid &Grid, bool bDistinct = false) const;
    bool WithinRange(const FVector &Point, double Radius) const;
    double NearestSquared(const FVector &Position, double ExtraRange, int32 *OutIndex = nullptr) const;
    APawn *NearestPawn(const FVector &Location, double Radius) const;
    double LocalEyeDistanceSquared(const FVector &Location) const;
    TConstArrayView<FVector> LocalEyes() const { return Eyes; }
    int32 NumPlayers() const { return PlayerCount; }
    uint64 CaptureCount() const { return Captures; }

private:
    void Capture(const UWorld &World, const UMythicPlayerRegistrySubsystem &Players, UMassLODSubsystem &LOD);
    TArray<FMythicMassViewer> Rows;
    TArray<FVector> Eyes;
    mutable TArray<FMythicCellCoord> PlayerCells;
    mutable TArray<FMythicCellCoord> DistinctCells;
    mutable TWeakObjectPtr<const UMythicTerritoryGrid> CellGrid;
    uint64 Frame = MAX_uint64;
    uint64 Captures = 0;
    int32 PlayerCount = 0;
};
