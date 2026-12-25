#pragma once

#include "AI/Navigation/NavigationElement.h"
#include "InstanceDataTypes.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Props/MythicPropCell.h"
#include "MythicPropSubsystem.generated.h"

class UInstancedStaticMeshComponent;
class UMythicPropScheduleComponent;
struct FAreaNavModifier;
struct FMythicPropLayout;

USTRUCT()
struct FMythicPropFlame {
    GENERATED_BODY()

    /** Exists while a local camera is near. An effect can outlast its flame until its last particle fades. */
    UPROPERTY(Transient)
    TObjectPtr<USceneComponent> Component;

    bool bBurning = false;
};

USTRUCT()
struct FMythicShownPropCell {
    GENERATED_BODY()

    TWeakObjectPtr<const UMythicPropCell> Cell;

    /** One per spot, in the order of the cell's sources. */
    UPROPERTY(Transient)
    TArray<FMythicPropFlame> Flames;
};

/** A prop that kept its actor, because its level has no streaming cells or something spawned it. */
struct FMythicPropActor {
    TWeakObjectPtr<AActor> Actor;
    FMythicPropSpot Spot;
    TOptional<bool> bBurning;
};

/** A prop that players can put down. Its copies share the same mesh components. */
USTRUCT()
struct FMythicPlacedPropKind {
    GENERATED_BODY()

    /** Keeps the parts of the layout loaded. */
    UPROPERTY(Transient)
    TObjectPtr<UClass> Prop;

    TSharedPtr<const FMythicPropLayout> Layout;

    /** One per mesh of the layout, made with the first copy. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UInstancedStaticMeshComponent>> Meshes;
};

/** One prop that players put down, while its row is near. */
struct FMythicPlacedPropCopy {
    FName Item;
    FTransform Row;
    /** One per mesh of the layout. Empty while the prop loads. */
    TArray<FPrimitiveInstanceId> Instances;
    TStrongObjectPtr<UMythicPropCell> Flames;
    /** Keeps walking routes out of it. */
    FNavigationElementHandle Obstacle;
};

/**
 * Gives nearby props their lights, effects and decals, and builds the props that players put down from their rows. Every other
 * copy is only a row in its streaming cell.
 */
UCLASS()
class MYTHIC_API UMythicPropSubsystem final : public UTickableWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual bool IsTickable() const override { return !Cells.IsEmpty() || !Actors.IsEmpty(); }
    virtual TStatId GetStatId() const override;

    void AddActor(const UMythicPropScheduleComponent& Schedule);

    /** The prop that an item becomes, or null while it is not loaded. */
    const FMythicPropLayout* FindLayout(FName Item);
    /** Runs Ready once the layout can be found, which is at once for a loaded prop. */
    void Load(FName Item, FSimpleDelegate Ready);

    /** Builds a copy with its collision where a row stands. Server and clients follow the same rows. */
    void Show(FMassEntityHandle Row, FName Item, const FTransform& Stand);
    void Hide(FMassEntityHandle Row);

    void Refresh(TConstArrayView<FVector> Eyes, double WorldTime);

    /** Keeps walkers out of these places until the navigation element is removed. Not valid without obstacles. */
    FNavigationElementHandle BlockRoutes(TArray<FAreaNavModifier> Obstacles);

    /** Distance in centimeters set on a light or effect. Zero means no limit, as for a decal. */
    static float ReadDrawDistance(const USceneComponent& Settings);

private:
    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);
    void AddCell(const UMythicPropCell& Cell);
    void RemoveCell(const UMythicPropCell& Cell);
    void Build(FMassEntityHandle Row);

    UPROPERTY(Transient)
    TArray<FMythicShownPropCell> Cells;

    TArray<FMythicPropActor> Actors;

    /** By the name of the item. */
    UPROPERTY(Transient)
    TMap<FName, FMythicPlacedPropKind> Kinds;

    TMap<FMassEntityHandle, FMythicPlacedPropCopy> Copies;
    uint64 NextObstacle = 0;
};
