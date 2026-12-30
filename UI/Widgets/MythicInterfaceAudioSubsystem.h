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
    void PlayTravelError();
    void PlayTravelFocus();
    /** Preview this level using one interface sound. Never play a voice or song when a control moves. */
    bool Audition(FName Setting);
    void StopAudition(FName Except = NAME_None);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FSoundCaption, const FText &, const FSlateBrush *);
    FSoundCaption OnCaption;

    void SetFallen(bool bActive);
    void PlaySignal(const struct FMythicPartyPing &Ping);
    double PlayHeartbeat(float ElapsedFraction);
    void SetProgress(const UWidget &Source, float Progress, float FillDurationSeconds);

private:
    void OnTravelVisibilityChanged(bool bVisible);
    void SetInputMode(ECommonInputMode Mode);
    void UpdateMix();
    void SetListeningWorld(UWorld *Next);
    void UpdateLevels(FName Setting);
    float ListeningLevel(FName Setting) const;

    TWeakObjectPtr<class UMythicSettingAccess> Preferences;
    TWeakObjectPtr<class ULoadingScreenManager> Loader;
    TOptional<double> TravelStarted;
    EMythicInterfaceSound TravelResult = EMythicInterfaceSound::Arrival;
    TWeakObjectPtr<UWorld> ListeningWorld;
    TWeakObjectPtr<UAudioComponent> Sample;
    FName SampleKey;
    double NextAudition = 0.;
    bool bReading = false;
    bool bFallen = false;
    bool bNamedHeartbeat = false;
    void Queue(EMythicInterfaceSound Gesture);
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
    double NextDenialTime = 0;
    double NextQuillTime = 0;
    double LastInteraction = 0;
    int32 MovementIndex = 0;
    TWeakObjectPtr<const UWidget> ActiveSource;
    TWeakObjectPtr<UAudioComponent> Voice;
};
