#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/World/WorldData.h"
#include "MythicWorldSaveSubsystem.generated.h"

class ULevel;
struct FActorsInitializedParams;

/** World side of Save System. Slot IO may finish after travel. These rows and the startup gate may not. */
UCLASS()
class MYTHIC_API UMythicWorldSaveSubsystem final : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void OnWorldEndPlay(UWorld &InWorld) override;
    virtual void PreDeinitialize() override;

    bool IsReady() const { return Phase == EPhase::Ready; }
    bool IsWaiting() const { return Phase == EPhase::Preparing || Phase == EPhase::Restoring; }
    int32 GetDeferredPlacedActorRestoreCount() const { return DeferredPlacedActorRestores.Num(); }

private:
    friend class UMythicSaveGameSubsystem;
    enum class EPhase : uint8 { Preparing, Restoring, Ready, Failed, Ended };
    void Prepare(const FActorsInitializedParams &Params);
    void Finish(bool bSuccess);
    void Release();
    void HandleLevelAddedToWorld(ULevel *Level, UWorld *World);

    EPhase Phase = EPhase::Preparing;
    TArray<FSerializedWorldActorData> DeferredPlacedActorRestores;
};
