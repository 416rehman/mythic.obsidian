
#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerTypes.h"
#include "DesignerSpawnerRegistry.generated.h"

UCLASS()
class MYTHIC_API UMythicDesignerSpawnerRegistry : public UObject {
    GENERATED_BODY()

public:
    /** Bump with LivingWorldSaveVersion on any change to the serialized layout. */
    static constexpr int32 SaveVersion = 2;

    FMythicDesignerSpawnerState& FindOrAdd(FName DesignerId) {
        return States.FindOrAdd(DesignerId);
    }

    const FMythicDesignerSpawnerState* Find(FName DesignerId) const {
        return States.Find(DesignerId);
    }

    bool RecordSpawn(FName DesignerId, const FMythicEntityId& Id, const FTransform& Placement);
    void RecordPlacement(FName DesignerId, const FMythicEntityId& Id, const FTransform& Placement);
    void RemoveLive(FName DesignerId, const FMythicEntityId& Id);
    bool Owns(const FMythicEntityId& Id) const { return Owners.Contains(Id); }

    void RecordDeath(FName DesignerId, double WorldTime, bool bPerma) {
        FMythicDesignerSpawnerState& S = States.FindOrAdd(DesignerId);
        S.LastDeathTime = WorldTime;
        S.bPermaDead |= bPerma;
    }

    void GetAllDesignerIds(TArray<FName>& OutIds) const {
        States.GetKeys(OutIds);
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
    TMap<FMythicEntityId, TPair<FName, int32>> Owners;
    UPROPERTY()
    TMap<FName, FMythicDesignerSpawnerState> States;
};
