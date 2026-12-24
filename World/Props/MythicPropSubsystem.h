#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "World/Props/MythicPropCell.h"
#include "MythicPropSubsystem.generated.h"

class UMythicPropScheduleComponent;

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

/** Gives nearby props their lights and effects. Every other copy is only a row in its streaming cell. */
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

    void Refresh(TConstArrayView<FVector> Eyes, double WorldTime);

    /** Distance in centimeters set on a light or effect. Zero means no limit. */
    static float ReadDrawDistance(const USceneComponent& Settings);

private:
    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);

    UPROPERTY(Transient)
    TArray<FMythicShownPropCell> Cells;

    TArray<FMythicPropActor> Actors;
};
