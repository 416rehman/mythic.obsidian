// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "Sound/SoundAttenuation.h"

#include "Components/AudioComponent.h"
#include "Components/Widget.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "LoadingScreenManager.h"
#include "Sound/SoundWave.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundClass.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CoreDelegates.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundMix.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/MythicSignalPalette.h"

namespace {
using EGesture = EMythicInterfaceSound;

float InterfaceLevel(ULocalPlayer *Player) {
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const float Volume = Settings ? Settings->GetInterfaceVolume() : 1.f;
    const auto *Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(Player);
    return Draft ? FMath::Clamp(Draft->ReadPreview(UMythicUserSettings::InterfaceVolumeKey(), Volume), 0.f, 1.f) : Volume;
}

bool IsMovement(EGesture Gesture) {
    return Gesture == EGesture::Focus || Gesture == EGesture::Change || Gesture == EGesture::Adjust
        || Gesture == EGesture::LeafBack || Gesture == EGesture::Stroke;
}
}

void UMythicInterfaceAudioSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Kit = UMythicUIKit::Get();
    Loader = UGameInstance::GetSubsystem<ULoadingScreenManager>(GetLocalPlayer()->GetGameInstance());
    if (Loader.IsValid()) {
        Loader->OnLoadingScreenVisibilityChangedDelegate().AddUObject(this, &ThisClass::OnTravelVisibilityChanged);
        Loader->OnConnectionCancelled.AddWeakLambda(this, [this] { TravelResult = EGesture::Back; });
    }
    Collection.InitializeDependency<UMythicSettingAccess>();
    Preferences = GetLocalPlayer()->GetSubsystem<UMythicSettingAccess>();
    if (Preferences.IsValid()) Preferences->OnPreviewChanged.AddUObject(this, &ThisClass::UpdateLevels);
    Collection.InitializeDependency<UMythicUIActionRouter>();
    Router = GetLocalPlayer()->GetSubsystem<UCommonUIActionRouterBase>();
    if (Router.IsValid()) {
        Router->OnActiveInputModeChanged().AddUObject(this, &ThisClass::SetInputMode);
        SetInputMode(Router->GetActiveInputMode());
    }
}

void UMythicInterfaceAudioSubsystem::PlayTravelError() {
    // A failed connection can return to the title while the outgoing scene is still covered.
    if (TravelStarted) TravelResult = EGesture::Denied;
    else Play(EGesture::Denied);
}

void UMythicInterfaceAudioSubsystem::OnTravelVisibilityChanged(bool bVisible) {
    if (Loader.IsValid() && Loader->IsStartupCover()) return;
    const double Now = FPlatformTime::Seconds();
    EGesture Cue = EGesture::Departure;
    if (bVisible) {
        if (TravelStarted) return;
        TravelStarted = Now;
        TravelResult = EGesture::Arrival;
        Pending = EGesture::Silent;
    } else {
        if (!TravelStarted) return;
        const double Elapsed = Now - *TravelStarted;
        TravelStarted.Reset();
        if (TravelResult == EGesture::Arrival && Kit && Elapsed < Kit->Audio.ArrivalAfter) return;
        Cue = TravelResult;
    }
    auto *Player = GetLocalPlayer();
    if (!Kit || !Player->IsPrimaryPlayer()) return;
    USoundBase *Sound = Kit->Audio.Cues.FindRef(Cue);
    const float Volume = InterfaceLevel(Player);
    if (Sound && Volume > 0.f && GetWorld()) {
        UGameplayStatics::SpawnSound2D(GetWorld(), Sound, Volume, 1.f, 0.f, nullptr, bVisible);
    }
}

void UMythicInterfaceAudioSubsystem::Deinitialize() {
    if (Loader.IsValid()) {
        Loader->OnLoadingScreenVisibilityChangedDelegate().RemoveAll(this);
        Loader->OnConnectionCancelled.RemoveAll(this);
    }
    if (Router.IsValid()) Router->OnActiveInputModeChanged().RemoveAll(this);
    bFallen = false;
    SetInputMode(ECommonInputMode::All);
    StopPlayback();
    SetListeningWorld(nullptr);
    if (Preferences.IsValid()) Preferences->OnPreviewChanged.RemoveAll(this);
    Preferences.Reset();
    Kit = nullptr;
    Super::Deinitialize();
}

void UMythicInterfaceAudioSubsystem::PlayerControllerChanged(APlayerController *NewPlayerController) {
    bFallen = false;
    SetInputMode(ECommonInputMode::All);
    StopPlayback();
    Super::PlayerControllerChanged(NewPlayerController);
    SetListeningWorld(NewPlayerController ? NewPlayerController->GetWorld() : nullptr);
    if (NewPlayerController && Router.IsValid()) SetInputMode(Router->GetActiveInputMode());
}

void UMythicInterfaceAudioSubsystem::SetListeningWorld(UWorld *Next) {
    StopAudition();
    if (!Kit || !Kit->Audio.PlayerMix || ListeningWorld.Get() == Next) return;
    if (ListeningWorld.IsValid()) {
        UGameplayStatics::PopSoundMixModifier(ListeningWorld.Get(), Kit->Audio.PlayerMix);
    }
    ListeningWorld = Next;
    if (Next) {
        UpdateLevels(NAME_None);
        UGameplayStatics::PushSoundMixModifier(Next, Kit->Audio.PlayerMix);
    }
}

float UMythicInterfaceAudioSubsystem::ListeningLevel(FName Setting) const {
    if (!Preferences.IsValid()) return 1.f;
    FMythicSettingDefinition Def;
    Def.Source = EMythicSettingSource::Property;
    Def.SourceName = Setting;
    return FMath::Clamp(Preferences->ReadPreview(Setting, Preferences->ReadCommittedValue(Def)), 0.f, 1.f);
}

void UMythicInterfaceAudioSubsystem::UpdateLevels(FName Setting) {
    if (!Kit || !ListeningWorld.IsValid()) return;
    if (Setting.IsNone() || Setting == UMythicUserSettings::MasterVolumeKey() ||
        Setting == UMythicUserSettings::InterfaceVolumeKey()) StopAudition();
    const auto &Bank = Kit->Audio;
    for (const auto &Pair : Bank.Channels) {
        if (!Setting.IsNone() && Setting != Pair.Key) continue;
        const float Level = ListeningLevel(Pair.Key);
        for (USoundClass *Channel : Pair.Value.Classes) {
            // Effects can use the engine default class. Its children are mixed independently.
            if (Channel) UGameplayStatics::SetSoundMixClassOverride(ListeningWorld.Get(), Bank.PlayerMix,
                Channel, Level, 1.f, Level > 0.f ? Bank.Attack : 0.f, false);
        }
        if (Level <= 0.f && SampleKey == Pair.Key) StopAudition();
    }
}

bool UMythicInterfaceAudioSubsystem::Audition(FName Setting) {
    if (!Kit || !ListeningWorld.IsValid()) return false;
    const auto *Channel = Kit->Audio.Channels.Find(Setting);
    if (!Channel) return false;
    const double Now = FPlatformTime::Seconds();
    if (SampleKey == Setting && Now < NextAudition) return true;
    StopAudition();
    // The game channel fades to its new level. The preview must start at the new level immediately.
    const float Gain = Channel->Gain * ListeningLevel(Setting) * InterfaceLevel(GetLocalPlayer());
    if (!Channel->Sample || Gain <= 0.f || ListeningLevel(UMythicUserSettings::MasterVolumeKey()) <= 0.f) return true;
    if (auto *Component = UGameplayStatics::CreateSound2D(ListeningWorld.Get(), Channel->Sample, Gain)) {
        SampleKey = Setting;
        Sample = Component;
        Component->Play();
        NextAudition = Now + FMath::Max(Kit->Audio.MovementInterval, Channel->Sample->GetDuration());
    }
    return true;
}

void UMythicInterfaceAudioSubsystem::StopAudition(FName Except) {
    if (!Except.IsNone() && SampleKey == Except) return;
    if (auto *Component = Sample.Get(); Component && Component->IsPlaying()) {
        Component->FadeOut(Kit->Audio.Release, 0.f, EAudioFaderCurve::SCurve);
    }
    SampleKey = NAME_None;
    Sample.Reset();
}

void UMythicInterfaceAudioSubsystem::SetInputMode(ECommonInputMode Mode) {
    bReading = Mode == ECommonInputMode::Menu;
    UpdateMix();
}

void UMythicInterfaceAudioSubsystem::SetFallen(bool bActive) {
    if (bActive != bFallen) bNamedHeartbeat = false;
    bFallen = bActive;
    UpdateMix();
}

double UMythicInterfaceAudioSubsystem::PlayHeartbeat(float ElapsedFraction) {
    if (!Kit || !Kit->Audio.Heartbeat || !bFallen) return TNumericLimits<double>::Max();
    const auto &Audio = Kit->Audio;
    const auto *Settings = UMythicUserSettings::Get();
    const auto *Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(GetLocalPlayer());
    if (Settings && Settings->UseRescueHeartbeat(Draft)) {
        if (!bNamedHeartbeat && Settings->SubtitleStyle().bSounds) {
            bNamedHeartbeat = true;
            OnCaption.Broadcast(NSLOCTEXT("MythicReading", "Heartbeat", "[Heartbeat]"), nullptr);
        }
        const float Volume = InterfaceLevel(GetLocalPlayer());
        if (Volume > 0.f) UGameplayStatics::PlaySound2D(GetWorld(), Audio.Heartbeat, Volume);
    }
    return FMath::Max(double(Audio.Heartbeat->GetDuration()), FMath::Lerp(Audio.PulseInterval.X, Audio.PulseInterval.Y, ElapsedFraction));
}

void UMythicInterfaceAudioSubsystem::PlaySignal(const FMythicPartyPing &Ping) {
    const auto *Art = Kit ? Kit->Signals.Find(Ping.Intent) : nullptr;
    if (!Art || !Art->Sound || !GetWorld()) return;
    const auto *Settings = UMythicUserSettings::Get();
    if (!Ping.bOwn && Settings && Settings->SubtitleStyle().bSounds) {
        const auto Icon = FMythicSignalPalette::PartyMark(Ping.Intent, Art->Symbol);
        const auto Command = Ping.Intent == EMythicPingIntent::Acknowledge
            ? NSLOCTEXT("Mythic", "SignalAcknowledged", "Acknowledged") : Art->Command;
        OnCaption.Broadcast(FText::Format(NSLOCTEXT("MythicReading", "PartyCue", "[Party signal] {0}"), Command), &Icon);
    }
    const float Level = InterfaceLevel(GetLocalPlayer());
    if (Level <= 0.f) return;
    if (Ping.bOwn) UGameplayStatics::PlaySound2D(GetWorld(), Art->Sound, Level);
    else UGameplayStatics::PlaySoundAtLocation(GetWorld(), Art->Sound, Ping.Location, Level, 1.f, 0.f, Kit->Audio.SignalDirection);
}

void UMythicInterfaceAudioSubsystem::UpdateMix() {
    if (!Kit || !Kit->Audio.ReadingMix) return;
    UWorld *Next = bReading || bFallen ? GetWorld() : nullptr;
    if (ReadingWorld.Get() == Next) return;
    if (ReadingWorld.IsValid()) UGameplayStatics::PopSoundMixModifier(ReadingWorld.Get(), Kit->Audio.ReadingMix);
    ReadingWorld = Next;
    if (Next) UGameplayStatics::PushSoundMixModifier(Next, Kit->Audio.ReadingMix);
}

void UMythicInterfaceAudioSubsystem::Respond(const UWidget *Source, EGesture Gesture) {
    if (ULocalPlayer *Player = Source ? Source->GetOwningLocalPlayer() : nullptr) {
        if (auto *Audio = Player->GetSubsystem<UMythicInterfaceAudioSubsystem>()) {
            Audio->Play(Gesture);
        }
    }
}

void UMythicInterfaceAudioSubsystem::Play(EGesture Gesture) {
    if (!Kit || TravelStarted || Gesture == EGesture::Silent || !GetWorld()) return;
    if (FSlateApplication::IsInitialized()) {
        const double Interaction = FSlateApplication::Get().GetLastUserInteractionTime();
        // A new page can focus its first row several frames after its opening sound.
        if (Gesture == EGesture::Focus && Interaction <= LastInteraction) return;
        LastInteraction = Interaction;
    }
    if (IsMovement(Gesture) && FPlatformTime::Seconds() < NextMovementTime) return;
    if (Gesture == EGesture::Quill && FPlatformTime::Seconds() < NextQuillTime) return;

    Queue(Gesture);
}

void UMythicInterfaceAudioSubsystem::PlayTravelFocus() {
    if (TravelStarted && Loader.IsValid() && Loader->CanCancelConnection() && GetLocalPlayer()->IsPrimaryPlayer()) {
        Queue(EGesture::Focus);
    }
}

void UMythicInterfaceAudioSubsystem::Queue(EGesture Gesture) {
    // A click, a stack change and its first focused child often arrive in the same frame.
    // A receipt takes precedence over the press and focus events from the same gesture.
    const auto Priority = [](EGesture Sound) {
        switch (Sound) {
            case EGesture::Quill:
                return EGesture::Page;
            case EGesture::Adjust:
            case EGesture::Fasten:
            case EGesture::Release:
            case EGesture::SecondWind:
                return EGesture::Change;
            default:
                return Sound;
        }
    };
    if (Priority(Gesture) > Priority(Pending)) Pending = Gesture;
    if (!PendingPlayback.IsValid()) {
        PendingPlayback = FCoreDelegates::OnEndFrame.AddUObject(this, &ThisClass::PlayPending);
    }
}

void UMythicInterfaceAudioSubsystem::PlayPending() {
    FCoreDelegates::OnEndFrame.Remove(PendingPlayback);
    PendingPlayback.Reset();
    EGesture Gesture = Pending;
    Pending = EGesture::Silent;
    if (!Kit || !GetWorld() || Gesture == EGesture::Silent) return;
    if (TravelStarted && (!Loader.IsValid() || !Loader->CanCancelConnection())) return;

    const FMythicInterfaceAudio &Audio = Kit->Audio;
    const double Now = FPlatformTime::Seconds();
    if (IsMovement(Gesture) && Now < NextMovementTime) return;
    if (Gesture == EGesture::Denied) {
        if (Now < NextDenialTime) return;
        NextDenialTime = Now + Audio.RestoreInterval;
    }
    NextMovementTime = Now + (IsMovement(Gesture) ? Audio.MovementInterval : Audio.RestoreInterval);
    if (Gesture == EGesture::Focus) {
        static constexpr EGesture Variants[] = {EGesture::Focus, EGesture::FocusSoft, EGesture::FocusLow};
        Gesture = Variants[MovementIndex];
        MovementIndex = (MovementIndex + 1) % UE_ARRAY_COUNT(Variants);
    }

    const float Volume = InterfaceLevel(GetLocalPlayer());
    if (USoundBase *Sound = Audio.Cues.FindRef(Gesture); Sound && Volume > 0.f) {
        // A single harvest can advance several tasks. Let the nib lift before writing again.
        if (Gesture == EGesture::Quill || Gesture == EGesture::QuillLift)
            NextQuillTime = Now + Sound->GetDuration() + Audio.RestoreInterval;
        UGameplayStatics::PlaySound2D(GetWorld(), Sound, Volume);
    }
}

void UMythicInterfaceAudioSubsystem::SetProgress(const UWidget &Source, float Progress, float FillDurationSeconds) {
    if (!Kit || (ActiveSource.IsValid() && ActiveSource != &Source)) return;
    if (Progress <= 0.f || Progress >= 1.f) {
        if (UAudioComponent *Audio = Voice.Get(); Audio && Progress <= 0.f) {
            Audio->FadeOut(Kit->Audio.Release, 0.f, EAudioFaderCurve::SCurve);
        }
        // Completed actions keep the natural finish. A reset on the next frame must not cut it off.
        ActiveSource.Reset();
        Voice.Reset();
        return;
    }

    if (UAudioComponent *Audio = Voice.Get()) {
        Audio->SetVolumeMultiplier(InterfaceLevel(GetLocalPlayer()));
    } else if (!ActiveSource.IsValid()) {
        StartPlayback(Source, Progress, FillDurationSeconds);
    }
}

void UMythicInterfaceAudioSubsystem::StartPlayback(const UWidget &Source, float Progress, float FillSeconds) {
    const FMythicInterfaceAudio &Audio = Kit->Audio;
    USoundBase *Normal = Audio.Cues.FindRef(EGesture::Hold);
    if (FillSeconds <= 0.f || !FMath::IsFinite(FillSeconds)) {
        if (!Normal || Normal->GetDuration() <= Audio.Tail) return;
        FillSeconds = Normal->GetDuration() - Audio.Tail;
    }

    USoundBase *Sound = nullptr;
    float BestDifference = MAX_flt;
    float Rise = 0.f;
    for (EGesture Gesture : {EGesture::HoldBrief, EGesture::Hold, EGesture::HoldLong}) {
        USoundBase *Candidate = Audio.Cues.FindRef(Gesture);
        if (!Candidate || Candidate->GetDuration() <= Audio.Tail) continue;
        const float Length = Candidate->GetDuration() - Audio.Tail;
        const float Difference = FMath::Abs(FMath::Log2(Length / FillSeconds));
        if (Difference < BestDifference) {
            Sound = Candidate;
            BestDifference = Difference;
            Rise = Length;
        }
    }
    if (!Sound) return;

    const float Rate = FMath::Clamp(Rise / FillSeconds, float(Audio.RateRange.X), float(Audio.RateRange.Y));
    const float Start = Rise - FillSeconds * (1.f - Progress) * Rate;
    if (Start < 0.f) return;
    ActiveSource = &Source;
    const float Volume = InterfaceLevel(GetLocalPlayer());
    if (Volume <= 0.f) return;
    if (UAudioComponent *Component = UGameplayStatics::CreateSound2D(Source.GetWorld(), Sound, Volume, Rate)) {
        Voice = Component;
        Component->FadeIn(Audio.Attack, 1.f, Start, EAudioFaderCurve::SCurve);
    }
}

void UMythicInterfaceAudioSubsystem::StopPlayback() {
    FCoreDelegates::OnEndFrame.Remove(PendingPlayback);
    PendingPlayback.Reset();
    Pending = EGesture::Silent;
    if (UAudioComponent *Audio = Voice.Get()) Audio->Stop();
    ActiveSource.Reset();
    Voice.Reset();
}
