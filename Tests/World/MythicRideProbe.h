#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"

class AMythicCharacter_Player;
enum class EMythicControl : uint8;

struct FMythicRideProbe {
    FMythicRideProbe(bool bDrive, const FString& StopFile);
    bool Started() const { return Controller.IsValid(); }
    void Watch(APlayerController& Local) { Controller = &Local; }
    void Begin(UWorld& World, APlayerController& Driver);
    bool Poll(UWorld& World, double Duration, double Now);
    void Observe(UWorld& World, double Duration, double Now);
    void Sample() const;
    bool RecordingReady() const { return bRecording; }

private:
    enum class ERecall { Ready, Backing, Stopping, Called };

    void Approach(APlayerController& PC, UWorld& World, double Duration, double Now);

    FString TargetFile;
    TWeakObjectPtr<APlayerController> Controller;
    TWeakObjectPtr<AMythicCharacter_Player> Player;
    FMassEntityHandle Animal;
    FMythicEntityId Identity;
    FMythicEntityPresentationInstance Instance;
    FVector Origin = FVector::ZeroVector;
    double PhaseStart = 0.;
    int64 CallsBefore = 0;
    int32 Rides = 0;
    ERecall Recall = ERecall::Ready;
    bool bOccupied = false;
    bool bDriver;
    bool bRecording = false;
    bool bAnimated = false;
    bool bMoved = false;
    bool bLethal = false;
    bool bCheckedView = false;
    bool bDriving = false;
    TOptional<EMythicControl> Release;
};
#endif
