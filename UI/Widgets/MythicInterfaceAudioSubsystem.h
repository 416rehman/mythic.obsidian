// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonInputModeTypes.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "UI/MythicUIKit.h"
#include "MythicInterfaceAudioSubsystem.generated.h"

class UAudioComponent;
class UWidget;

/** Combines a local player's input, screen changes and results into one response per gesture. */
UCLASS()
class MYTHIC_API UMythicInterfaceAudioSubsystem : public ULocalPlayerSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    virtual void PlayerControllerChanged(APlayerController *NewPlayerController) override;

    UFUNCTION(BlueprintCallable, Category = "Interface", meta = (DefaultToSelf = "Source"))
    static void Respond(const UWidget *Source, EMythicInterfaceSound Gesture);

    void Play(EMythicInterfaceSound Gesture);
    void SetFallen(bool bActive);
    void PlaySignal(const struct FMythicPartyPing &Ping);
    double PlayHeartbeat(float ElapsedFraction);
    void PreviewVolume(float Level);
    void SetProgress(const UWidget &Source, float Progress, float FillDurationSeconds);

private:
    void SetInputMode(ECommonInputMode Mode);
    void UpdateMix();
    bool bReading = false;
    bool bFallen = false;
    void PlayPending();
    void StartPlayback(const UWidget &Source, float Progress, float FillSeconds);
    void StopPlayback();

    UPROPERTY(Transient)
    TObjectPtr<const UMythicUIKit> Kit;

    TWeakObjectPtr<class UCommonUIActionRouterBase> Router;
    TWeakObjectPtr<UWorld> ReadingWorld;
    FDelegateHandle PendingPlayback;
    EMythicInterfaceSound Pending = EMythicInterfaceSound::Silent;
    double NextMovementTime = 0;
    double LastInteraction = 0;
    int32 MovementIndex = 0;
    TOptional<float> PreviewLevel;
    TWeakObjectPtr<const UWidget> ActiveSource;
    TWeakObjectPtr<UAudioComponent> Voice;
};
