#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "MythicWorldSaveSubsystem.generated.h"

struct FActorsInitializedParams;

/** World side of Save System. Slot IO may finish after travel. The startup gate may not. */
UCLASS()
class MYTHIC_API UMythicWorldSaveSubsystem final : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void OnWorldEndPlay(UWorld &InWorld) override;
    virtual void PreDeinitialize() override;

    bool IsReady() const { return Phase == EPhase::Ready; }
    bool IsWaiting() const { return Phase == EPhase::Preparing || Phase == EPhase::Restoring; }

    /** Saves this world and tells its players, while their connections are still open. */
    void Close();

private:
    friend class UMythicSaveGameSubsystem;
    enum class EPhase : uint8 { Preparing, Restoring, Ready, Failed, Ended };
    void Prepare(const FActorsInitializedParams &Params);
    void Finish(bool bSuccess);
    void Release();

    EPhase Phase = EPhase::Preparing;
};
