#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/World/WorldData.h"
#include "MythicWorldSaveSubsystem.generated.h"

class AActor;
class ULevel;
class ULevelStreaming;
struct FActorsInitializedParams;

/** World side of Save System. Slot IO may finish after travel. These rows and the startup gate may not. */
UCLASS()
class MYTHIC_API UMythicWorldSaveSubsystem final : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void PostInitialize() override;
    virtual void OnWorldEndPlay(UWorld &InWorld) override;
    virtual void PreDeinitialize() override;

    bool IsReady() const { return Phase == EPhase::Ready; }
    bool IsWaiting() const { return Phase == EPhase::Preparing || Phase == EPhase::Restoring; }
    int32 GetDeferredPlacedActorRestoreCount() const { return DeferredPlacedActorRestores.Num(); }

    /** Returns live actors implementing IMythicSaveableActor tracked since world seed, spawn, Destroy, and streaming. */
    void CollectLiveSaveableActors(TArray<AActor *> &OutActors);
    int32 GetRegisteredSaveableActorCount() const { return LiveSaveableActors.Num(); }

private:
    friend class UMythicSaveGameSubsystem;
    enum class EPhase : uint8 { Preparing, Restoring, Ready, Failed, Ended };
    void Prepare(const FActorsInitializedParams &Params);
    void Finish(bool bSuccess);
    void Release();
    void BeginLevelVisibility(UWorld *World, const ULevelStreaming *Streaming, ULevel *Level);
    void RegisterLevelSaveableActors(ULevel *Level);
    void UnregisterLevelSaveableActors(ULevel *Level);
    void HandleActorSpawned(AActor *Actor);
    void HandleActorDestroyed(AActor *Actor);
    void HandleLevelAddedToWorld(ULevel *Level, UWorld *World);
    void HandleLevelRemovedFromWorld(ULevel *Level, UWorld *World);

    EPhase Phase = EPhase::Preparing;
    TArray<FSerializedWorldActorData> DeferredPlacedActorRestores;
    TSet<TWeakObjectPtr<AActor>> LiveSaveableActors;
    FDelegateHandle ActorSpawnedHandle;
    FDelegateHandle ActorDestroyedHandle;
    FDelegateHandle LevelRemovedHandle;
};
