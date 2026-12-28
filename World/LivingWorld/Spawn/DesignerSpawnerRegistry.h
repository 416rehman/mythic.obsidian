
#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerTypes.h"
#include "DesignerSpawnerRegistry.generated.h"

class ULevel;
class UMythicLivingWorldSubsystem;
class UMythicSpawnPointComponent;
struct FMythicNpcSpawnRequest;

struct FMythicPostDuty {
    FMythicFactionId Faction;
    FGameplayTag Role;
    bool bWorking = false;
};

UCLASS()
class MYTHIC_API UMythicDesignerSpawnerRegistry : public UObject {
    GENERATED_BODY()

public:
    /** Bump with LivingWorldSaveVersion on any change to the serialized layout. */
    static constexpr int32 SaveVersion = 5;

    /** Null on a client. */
    static UMythicDesignerSpawnerRegistry* Find(const UWorld* World);

    void Initialize(UMythicLivingWorldSubsystem& Living);

    /** Reads the spawn points of every loaded level and follows the ones that stream. */
    void Start();
    void Stop();

    void AddPoint(const FMythicEntityId& Id, const UMythicSpawnPointComponent& Settings, const FTransform& Pose);
    void RemovePoint(const FMythicEntityId& Id);
    /** Fills each loaded point that is due an NPC. */
    void FillPoints();

    struct FPoint {
        TWeakObjectPtr<const UMythicSpawnPointComponent> Settings;
        FTransform Pose;
    };
    const TMap<FMythicEntityId, FPoint>& GetPoints() const { return Points; }

    bool Spawn(const FMythicEntityId& Source, const FMythicNpcSpawnRequest& Request, const FTransform& Feet, bool bStationary);
    using FPostChanged = TDelegate<void(const FMythicPostDuty&)>;
    FMythicEntityId BindPost(const FMythicEntityId& Site, FGameplayTag Type, const FTransform& Feet, FPostChanged Changed);
    void UnbindPost(const FMythicEntityId& Id) { Posts.Remove(Id); }
    /** The loaded work site this resident is assigned to, while the post is bound. */
    FMythicEntityId FindPost(const FMythicEntityId& Id) const {
        const auto* Owner = Owners.Find(Id);
        return Owner && Posts.Contains(Id) ? Owner->Key : FMythicEntityId();
    }
    void NotifyDuty(const FMythicEntityId& Id);
    FMassEntityHandle FindEntity(const FMythicEntityId& Id) const;
    FMythicPostDuty ReadDuty(const FMythicEntityId& Id) const;
    bool Restore();
    bool Owns(const FMythicEntityId& Id) const { return Owners.Contains(Id); }

    const auto& GetStates() const { return States; }
    const FMythicDesignerSpawnerState* Find(const FMythicEntityId& Source) const {
        return States.Find(Source);
    }

    virtual void Serialize(FArchive& Ar) override;

    struct FCheckpoint {
        TMap<FMythicEntityId, TPair<FMythicEntityId, int32>> ByEntity;
        TMap<FMythicEntityId, FMythicDesignerSpawnerState> BySpawner;
    };
    bool CaptureCheckpoint(FCheckpoint &Pending);
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    void OnDeath(FName Signal, TConstArrayView<FMassEntityHandle> Entities);
    void RemoveLive(const FMythicEntityId& Id);
    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);
    void Fill(const FMythicEntityId& Id, const UMythicSpawnPointComponent& Settings, const FTransform& Pose);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> WorldOwner;
    TMap<FMythicEntityId, FPostChanged> Posts;
    TMap<FMythicEntityId, TPair<FMythicEntityId, int32>> Owners;
    TMap<FMythicEntityId, FMythicDesignerSpawnerState> States;
    TMap<FMythicEntityId, FPoint> Points;
    uint64 Cadence = 0;
};
