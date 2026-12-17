
#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerTypes.h"
#include "DesignerSpawnerRegistry.generated.h"

class UMythicLivingWorldSubsystem;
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
    static constexpr int32 SaveVersion = 3;

    void Initialize(UMythicLivingWorldSubsystem& Living);
    bool Spawn(FName Source, const FMythicNpcSpawnRequest& Request, const FTransform& Feet, bool bStationary, bool bFinalLife);
    using FPostChanged = TDelegate<void(const FMythicPostDuty&)>;
    FMythicEntityId BindPost(const FMythicEntityId& Site, FGameplayTag Type, const FTransform& Feet, FPostChanged Changed);
    void UnbindPost(const FMythicEntityId& Id) { Posts.Remove(Id); }
    void NotifyDuty(const FMythicEntityId& Id);
    FMassEntityHandle FindEntity(const FMythicEntityId& Id) const;
    FMythicPostDuty ReadDuty(const FMythicEntityId& Id) const;
    bool Restore();
    bool Owns(const FMythicEntityId& Id) const { return Owners.Contains(Id); }

    const auto& GetStates() const { return States; }
    const FMythicDesignerSpawnerState* Find(FName DesignerId) const {
        return States.Find(DesignerId);
    }

    virtual void Serialize(FArchive& Ar) override;

    struct FCheckpoint {
        TMap<FMythicEntityId, TPair<FName, int32>> ByEntity;
        TMap<FName, FMythicDesignerSpawnerState> BySpawner;
    };
    bool CaptureCheckpoint(FCheckpoint &Pending);
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    void OnDeath(FName Signal, TConstArrayView<FMassEntityHandle> Entities);
    void RemoveLive(const FMythicEntityId& Id);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> WorldOwner;
    TMap<FMythicEntityId, FPostChanged> Posts;
    TMap<FMythicEntityId, TPair<FName, int32>> Owners;
    UPROPERTY()
    TMap<FName, FMythicDesignerSpawnerState> States;
};
