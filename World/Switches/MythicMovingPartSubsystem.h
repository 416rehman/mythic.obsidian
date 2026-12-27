#pragma once

#include "AI/Navigation/NavigationElement.h"
#include "InstanceDataTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "World/Props/MythicPropLayout.h"
#include "MythicMovingPartSubsystem.generated.h"

class UInstancedStaticMeshComponent;
class UMythicMovingPartCell;
class UMythicMovingPartComponent;

/**
 * Draws every loaded door leaf, gate and other part that a switch moves, with its collision. The server and each client
 * are told which switches were used and move the same parts the same way.
 */
UCLASS()
class MYTHIC_API UMythicMovingPartSubsystem final : public UTickableWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual bool IsTickable() const override { return !Moving.IsEmpty(); }
    virtual TStatId GetStatId() const override;

    /** A part that kept its actor, because its level has no streaming cells. */
    void Add(UMythicMovingPartComponent& Part, const FGuid& Switch);
    void Remove(const UMythicMovingPartComponent& Part);

    /** Moves the parts of every switch that changed. NowUsed holds each switch that is not as its level placed it. */
    void Follow(TConstArrayView<FGuid> NowUsed);
    /** The same at once and in silence, as when a world loads. */
    void Restore(TConstArrayView<FGuid> NowUsed);

    /**
     * Whether something stands between an eye and the point players aim at. A moving part around that point is what they
     * aim at, so a closed door can be used, and somebody using it seen, from both sides.
     */
    static bool BlocksSight(const UWorld& World, const FVector& Eye, const FVector& Aim, ECollisionChannel Channel, FCollisionQueryParams Query);

    /**
     * Where a line of sight to Aim has to end. That is Aim itself, or the front of the part of this switch that is around it, so a closed
     * door can be used from both sides.
     */
    FVector FindSurface(const FGuid& Switch, const FVector& Eye, const FVector& Aim) const;

    /** True when nobody stands where the parts of this switch would go next. */
    bool IsClear(const FGuid& Switch) const;

    /** Says whether a lock holds the parts of this switch, so NPCs prefer another way. */
    void SetLocked(const FGuid& Switch, bool bLocked);
    /** The switch of the closest part that stands as its level placed it within Reach of a place on the ground. */
    FGuid FindClosed(const FVector& Place, double Reach) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicSwitchTestAccess;
#endif
    struct FPart {
        TWeakObjectPtr<const UMythicMovingPartComponent> Settings;
        /** Its streaming cell. Null for a part that kept its actor. */
        TWeakObjectPtr<const UMythicMovingPartCell> Cell;
        /** The part itself where it kept its actor. */
        TWeakObjectPtr<UMythicMovingPartComponent> Own;
        FTransform Rest;
        /** The share of the way it has gone, from 0 to 1. */
        float Travel = 0.f;
        TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh;
        FPrimitiveInstanceId Instance;
        /** Keeps walking routes out of it while it stands still, or marks the door that they have to open. */
        FNavigationElementHandle Obstacle;
    };

    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);
    void AddPart(const FGuid& Switch, FPart Part);
    void RemoveParts(TFunctionRef<bool(const FPart&)> IsGone);
    /** Shows the part as far along as it has gone. */
    void Pose(const FPart& Part) const;
    void BlockRoutes(const FGuid& Switch, FPart& Part) const;
    void ClearRoutes(FPart& Part) const;
    UInstancedStaticMeshComponent& FindMesh(const UMythicMovingPartComponent& Settings);

    /** By switch. */
    TMap<FGuid, TArray<FPart>> Parts;
    TSet<FGuid> Used;
    TSet<FGuid> Moving;
    TSet<FGuid> Locked;

    TMap<FMythicPropMeshKey, int32> MeshIndex;
    /** Each is shared by every part that looks the same. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Meshes;
};
