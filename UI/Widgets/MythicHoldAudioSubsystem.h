#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "MythicHoldAudioSubsystem.generated.h"

class UAudioComponent;
class USoundBase;
class UWidget;

/** Plays the local player's hold sound through its natural decay. */
UCLASS()
class UMythicHoldAudioSubsystem : public ULocalPlayerSubsystem {
    GENERATED_BODY()

public:
    UMythicHoldAudioSubsystem();

    virtual void Deinitialize() override;
    virtual void PlayerControllerChanged(APlayerController *NewPlayerController) override;

    void SetProgress(const UWidget &Source, float Progress, float FillDurationSeconds);

private:
    void StartPlayback(const UWidget &Source, float Progress, float FillSeconds, float Volume);
    void StopPlayback();

    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> HoldSounds;

    TWeakObjectPtr<const UWidget> ActiveSource;
    TWeakObjectPtr<UAudioComponent> Voice;
    float PitchVariation = 1.0f;
    float VolumeVariation = 1.0f;
};
