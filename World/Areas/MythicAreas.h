#pragma once

#include "World/Entity/MythicEntityId.h"
#include "MythicAreas.generated.h"

class AMythicPlayerController;
class ULevel;
class UMythicAreaComponent;

/** Every area in the loaded part of the world, by place: hidden finds, landmarks and the locations quests name. */
UCLASS()
class MYTHIC_API UMythicAreas final : public UObject {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FCheckpoint {
        TSet<FMythicEntityId> Spent;
    };

    /** Null on a client. */
    static UMythicAreas* Find(const UWorld* World);

    /** Reads the areas of every loaded level and follows the ones that stream. */
    void Start();
    void Stop();

    /** The scale of Pose widens the sphere. */
    void Add(const FMythicEntityId& Id, const UMythicAreaComponent& Settings, const FTransform& Pose);
    void Remove(const FMythicEntityId& Id);
    bool Contains(const FMythicEntityId& Id) const { return Areas.Contains(Id); }

    /** True for an area that pays once in this world and has paid. */
    bool IsSpent(const FMythicEntityId& Id) const { return Spent.Contains(Id); }
    void Spend(const FMythicEntityId& Id) { Spent.Add(Id); }

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    struct FArea {
        TWeakObjectPtr<const UMythicAreaComponent> Settings;
        FSphere Place;
    };

    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);
    void VisitAreas();

    TMap<FMythicEntityId, FArea> Areas;
    /** An area is listed in every sector that its sphere touches. */
    TMultiMap<FIntPoint, FMythicEntityId> Sectors;
    /** The areas each player is inside that have nothing more for them until they come back. */
    TMap<TWeakObjectPtr<AMythicPlayerController>, TSet<FMythicEntityId>> Finished;
    TSet<FMythicEntityId> Spent;
    uint64 Cadence = 0;
};
