#include "UI/Widgets/MythicHoldAudioSubsystem.h"

#include "Components/AudioComponent.h"
#include "Components/Widget.h"
#include "Engine/LocalPlayer.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

namespace {
constexpr float AttackSeconds = 0.015f;
constexpr float ReleaseFadeSeconds = 0.11f;
constexpr float DecayTailSeconds = 0.60f;
constexpr float DefaultFillSeconds = 0.78f;
constexpr float StartVolume = 0.56f;
constexpr float PeakVolume = 1.35f;
}

UMythicHoldAudioSubsystem::UMythicHoldAudioSubsystem() {
    static ConstructorHelpers::FObjectFinder<USoundBase> Short(
        TEXT("/Game/Mythic/Audio/UI/S_HoldMetalRiseShort.S_HoldMetalRiseShort"));
    static ConstructorHelpers::FObjectFinder<USoundBase> Standard(
        TEXT("/Game/Mythic/Audio/UI/S_HoldMetalRiseStandard.S_HoldMetalRiseStandard"));
    static ConstructorHelpers::FObjectFinder<USoundBase> Long(
        TEXT("/Game/Mythic/Audio/UI/S_HoldMetalRiseLong.S_HoldMetalRiseLong"));
    HoldSounds = {Short.Object, Standard.Object, Long.Object};
}

void UMythicHoldAudioSubsystem::Deinitialize() {
    StopPlayback();
    Super::Deinitialize();
}

void UMythicHoldAudioSubsystem::PlayerControllerChanged(APlayerController *NewPlayerController) {
    StopPlayback();
    Super::PlayerControllerChanged(NewPlayerController);
}

void UMythicHoldAudioSubsystem::SetProgress(const UWidget &Source, const float Progress,
                                           const float FillDurationSeconds) {
    const UWidget *CurrentSource = ActiveSource.Get();
    if (CurrentSource && CurrentSource != &Source) {
        return;
    }

    if (Progress <= 0.0f) {
        if (CurrentSource == &Source) {
            if (UAudioComponent *Audio = Voice.Get()) {
                Audio->FadeOut(ReleaseFadeSeconds, 0.0f, EAudioFaderCurve::SCurve);
            }
            ActiveSource.Reset();
            Voice.Reset();
        }
        return;
    }

    if (Progress >= 1.0f) {
        if (CurrentSource) {
            if (UAudioComponent *Audio = Voice.Get()) {
                Audio->SetVolumeMultiplier(PeakVolume * VolumeVariation);
            }
            // Keep playing the same recording when the prompt resets or another hold begins.
            ActiveSource.Reset();
            Voice.Reset();
        }
        return;
    }

    if (!CurrentSource) {
        StopPlayback();
        ActiveSource = &Source;
        PitchVariation = FMath::FRandRange(0.975f, 1.025f);
        VolumeVariation = FMath::FRandRange(0.97f, 1.03f);
    }

    const float Volume = FMath::Lerp(StartVolume, PeakVolume, FMath::Square(Progress)) * VolumeVariation;
    if (UAudioComponent *Audio = Voice.Get()) {
        Audio->SetVolumeMultiplier(Volume);
    } else {
        const float FillSeconds = FMath::IsFinite(FillDurationSeconds) && FillDurationSeconds > 0.0f
            ? FillDurationSeconds : DefaultFillSeconds;
        StartPlayback(Source, Progress, FillSeconds, Volume);
    }
}

void UMythicHoldAudioSubsystem::StartPlayback(const UWidget &Source, const float Progress,
                                             const float FillSeconds, const float Volume) {
    USoundBase *Sound = nullptr;
    float BestDifference = MAX_flt;
    float RiseSeconds = 0.0f;
    for (USoundBase *Candidate : HoldSounds) {
        const float CandidateRise = Candidate ? Candidate->GetDuration() - DecayTailSeconds : 0.0f;
        if (CandidateRise <= 0.0f) {
            continue;
        }
        const float Difference = FMath::Abs(FMath::Log2(CandidateRise / FillSeconds));
        if (Difference < BestDifference) {
            Sound = Candidate;
            BestDifference = Difference;
            RiseSeconds = CandidateRise;
        }
    }
    if (!Sound) {
        return;
    }

    const float Pitch = FMath::Clamp(RiseSeconds / FillSeconds, 0.65f, 1.55f) * PitchVariation;
    const float RemainingSeconds = FillSeconds * (1.0f - Progress);
    const float StartSeconds = RiseSeconds - RemainingSeconds * Pitch;
    if (StartSeconds < 0.0f) {
        return;
    }
    if (UAudioComponent *Audio = UGameplayStatics::CreateSound2D(Source.GetWorld(), Sound, Volume, Pitch)) {
        Voice = Audio;
        Audio->FadeIn(AttackSeconds, 1.0f, StartSeconds, EAudioFaderCurve::SCurve);
    }
}

void UMythicHoldAudioSubsystem::StopPlayback() {
    if (UAudioComponent *Audio = Voice.Get()) {
        Audio->Stop();
    }
    ActiveSource.Reset();
    Voice.Reset();
}
