#include "MythicUIManagerSubsystem.h"

#include "CommonLocalPlayer.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "GAS/MythicStatSummary.h"
#include "System/MythicAssetManager.h"
#include "UI/ViewModels/MythicStatDisplay.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicButtonFeedback.h"
#include "UI/Settings/MythicUserSettings.h"
#include "TimerManager.h"
#include "GameFramework/PlayerController.h"
#include "GameUIPolicy.h"
#include "PrimaryGameLayout.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicUIManagerSubsystem)

namespace {
constexpr int32 MaxModalWatchAttempts = 40;
constexpr float ModalWatchRetrySeconds = 0.25f;
}

class FSubsystemCollectionBase;

UMythicUIManagerSubsystem::UMythicUIManagerSubsystem() {}

void UMythicUIManagerSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    if (!GetGameInstance()->IsDedicatedServerInstance()) {
        UMythicAssetManager::LoadAsync(this, FMythicUIStyle::Get().SubjectMaterial,
            [this](UMaterialInterface *Material) {
                PortraitMaterial = Material;
#if WITH_EDITOR
                // The editor defers some shaders until a first draw that our readiness check prevents.
                if (Material && !Material->IsComplete()) Material->CacheShaders(EMaterialShaderPrecompileMode::Background);
#endif
            });
        UMythicAssetManager::LoadAsync(this, GetDefault<UMythicStatDisplaySettings>()->SummaryLibrary,
            [this](UMythicStatSummaryLibrary *Library) { StatSummaries = Library; });
    }

    bModalLayerAffectsOtherLayers = true;
    ModalLayer = FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu"));
    OtherLayers.Reset();
    OtherLayers.AddTag(FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Game")));
    OtherLayersVisibility = ESlateVisibility::Collapsed;
}

void UMythicUIManagerSubsystem::Deinitialize() {
    for (ULocalPlayer *LocalPlayer : GetGameInstance()->GetLocalPlayers()) {
        if (UCommonLocalPlayer *Player = Cast<UCommonLocalPlayer>(LocalPlayer)) {
            Player->OnPlayerControllerSet.RemoveAll(this);
            ClearModalLayerWatch(Player);
        }
    }
    FTSTicker::RemoveTicker(TransitionTick);
    Transitions.Reset();
    Presses.Reset();
    Refusals.Reset();
    Super::Deinitialize();
}

namespace {
UMythicUIManagerSubsystem *ManagerFor(const UWidget *Widget) {
    const UWorld *World = Widget ? Widget->GetWorld() : nullptr;
    const UGameInstance *Game = World ? World->GetGameInstance() : nullptr;
    return Game ? Game->GetSubsystem<UMythicUIManagerSubsystem>() : nullptr;
}
}

void UMythicUIManagerSubsystem::CancelTransition(UWidget *Widget) {
    if (auto *Manager = ManagerFor(Widget)) Manager->Transitions.Remove(Widget);
}

void UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate Task) {
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Task = MoveTemp(Task)](float) {
        Task.ExecuteIfBound();
        return false;
    }));
}

void UMythicUIManagerSubsystem::FTransition::Time(float FullDuration, float Delay, bool bReduced) {
    const auto &Style = FMythicUIStyle::Get();
    Elapsed = -Delay;
    Duration = (bReduced ? Style.ReducedFadeSeconds : FullDuration) * FMath::Abs(End - Start);
    StepLimit = FullDuration / FMath::Max(1, Style.MinimumFadeSteps);
}

void UMythicUIManagerSubsystem::FTransition::Advance(float DeltaSeconds) {
    // A wait consumes wall time. A long frame can advance only one visible step past it.
    const float Wait = FMath::Max(0.f, -Elapsed);
    Elapsed += FMath::Min(DeltaSeconds, Wait + StepLimit);
}

void UMythicUIManagerSubsystem::Transition(UWidget *Widget, ESlateVisibility Target, FSimpleDelegate Settled,
                                             float ShownOpacity, float RevealDelay) {
    if (!Widget) return;
    auto *Manager = ManagerFor(Widget);
    const bool bReveal = Target != ESlateVisibility::Collapsed && Target != ESlateVisibility::Hidden;
    const float Start = Widget->IsVisible() ? Widget->GetRenderOpacity() : 0.f;
    const float End = bReveal ? FMath::Clamp(ShownOpacity, 0.f, 1.f) : 0.f;
    if (Manager) {
        if (auto *Existing = Manager->Transitions.Find(Widget);
            Existing && Existing->Target == Target && FMath::IsNearlyEqual(Existing->End, End)) {
            if (Settled.IsBound()) Existing->Settled = MoveTemp(Settled);
            return;
        }
        Manager->Transitions.Remove(Widget);
    }

    const auto &Style = FMythicUIStyle::Get();
    const auto *Preferences = UMythicUserSettings::Get();
    const float FullDuration = bReveal ? Style.RevealSeconds : Style.RetireSeconds;
    const bool bReduced = Preferences && Preferences->GetReducedInterfaceMotion();
    // Suppress brief operations, even when the player has turned motion off. Never delay a reversal.
    const float Wait = bReveal && Start == 0.f ? FMath::Max(0.f, RevealDelay) : 0.f;
    if (!Manager || FullDuration <= 0.f || FMath::IsNearlyEqual(Start, End)) {
        Widget->SetRenderOpacity(End);
        Widget->SetVisibility(Target);
        Settled.ExecuteIfBound();
        return;
    }

    auto &Fade = Manager->Transitions.Add(Widget);
    Fade.Start = Start;
    Fade.End = End;
    Fade.Time(FullDuration, Wait, bReduced);
    Fade.Target = Target;
    Fade.Settled = MoveTemp(Settled);
    Manager->StartTransitions();
    Widget->SetRenderOpacity(Start);
    Widget->SetVisibility(bReveal ? Target : ESlateVisibility::HitTestInvisible);
}

void UMythicUIManagerSubsystem::StartTransitions() {
    // The same real-time clock runs through pause and while the title is open.
    if (!TransitionTick.IsValid()) {
        TransitionTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::AdvanceTransitions));
    }
}

void UMythicUIManagerSubsystem::AnimatePress(UMythicButtonFeedback &Feedback) {
    auto *Manager = ManagerFor(&Feedback);
    if (!Manager || FMythicUIStyle::Get().PressSeconds <= 0.f) {
        Feedback.AdvancePress(1.f);
        return;
    }
    Manager->Presses.AddUnique(&Feedback);
    Manager->StartTransitions();
}

FMythicRefusalFrame FMythicRefusalFrame::At(float Elapsed, bool bExplain) {
    const auto &Style = FMythicUIStyle::Get();
    const float Span = Style.RefusalPulseSeconds;
    const float FadeOut = Span + Style.RefusalSeconds;
    if (Span <= 0.f || Elapsed >= (bExplain ? FadeOut + Span : Span)) return {};

    FMythicRefusalFrame Frame;
    Frame.bFinished = false;
    const float Ease = FMath::SmoothStep(0.f, Span, Elapsed);
    Frame.Pulse = 4.f * Ease * (1.f - Ease);
    if (bExplain) {
        Frame.Text = Ease * (1.f - FMath::SmoothStep(FadeOut, FadeOut + Span, Elapsed));
        Frame.Rise = Style.SpaceXS * (1.f - Ease);
    } else if (Elapsed < Span) {
        Frame.Nudge = Style.SpaceXS * (1.f - Ease) * FMath::Sin(UE_TWO_PI * Elapsed / Span);
    }
    return Frame;
}

bool UMythicUIManagerSubsystem::BeginRefusal(UWidget &Owner, bool bExplain, FMythicRefusalResponse Update) {
    auto *Manager = ManagerFor(&Owner);
    if (!Manager || !Update.IsBound()) return false;
    Manager->Refusals.Add(&Owner, FRefusal{MoveTemp(Update), bExplain});
    Manager->StartTransitions();
    return true;
}

void UMythicUIManagerSubsystem::CancelRefusal(UWidget &Owner) {
    if (auto *Manager = ManagerFor(&Owner)) Manager->Refusals.Remove(&Owner);
}

void UMythicUIManagerSubsystem::AdvanceRefusals(float DeltaSeconds) {
    if (Refusals.IsEmpty()) return;
    const float Interval = 1.f / FMath::Max(1, FMythicUIStyle::Get().RefusalFramesPerSecond);
    TArray<TWeakObjectPtr<UWidget>, TInlineAllocator<4>> Active;
    Refusals.GenerateKeyArray(Active);
    for (const auto &Key : Active) {
        FRefusal *Entry = Refusals.Find(Key);
        if (!Entry) continue;
        auto *Owner = Key.Get();
        if (!Owner) {
            Refusals.Remove(Key);
            continue;
        }
        Entry->Elapsed += DeltaSeconds;
        const auto Frame = Owner->IsVisible() ? FMythicRefusalFrame::At(Entry->Elapsed, Entry->bExplain) : FMythicRefusalFrame{};
        if (Frame.bFinished) {
            FRefusal Done = Refusals.FindAndRemoveChecked(Key);
            Done.Update.ExecuteIfBound(Frame);
        } else if (Entry->Elapsed >= Entry->NextSample) {
            Entry->NextSample = Entry->Elapsed + Interval;
            Entry->Update.ExecuteIfBound(Frame);
        }
    }
}

bool UMythicUIManagerSubsystem::AdvanceTransitions(float DeltaSeconds) {
    return StepTransitions(DeltaSeconds, GFrameCounter);
}

bool UMythicUIManagerSubsystem::StepTransitions(float DeltaSeconds, uint64 Frame) {
    AdvanceRefusals(DeltaSeconds);
    const float PressSeconds = FMythicUIStyle::Get().PressSeconds;
    const float Step = PressSeconds > 0.f ? DeltaSeconds / PressSeconds : 1.f;
    Presses.RemoveAllSwap([Step](const auto &Weak) {
        auto *Feedback = Weak.Get();
        return !Feedback || !Feedback->AdvancePress(Step);
    }, EAllowShrinking::No);

    // Completion may immediately recycle a widget or start a new transition.
    TArray<TWeakObjectPtr<UWidget>, TInlineAllocator<8>> Active;
    Transitions.GenerateKeyArray(Active);
    for (const auto &Key : Active) {
        UWidget *Widget = Key.Get();
        if (!Widget) {
            Transitions.Remove(Key);
            continue;
        }
        auto *Fade = Transitions.Find(Key);
        if (!Fade || Fade->StartFrame == Frame) continue;
        Fade->Advance(DeltaSeconds);
        if (Fade->Elapsed < 0.f) continue;
        if (Fade->Elapsed < Fade->Duration) {
            const float T = FMath::SmoothStep(0.f, Fade->Duration, Fade->Elapsed);
            Widget->SetRenderOpacity(FMath::Lerp(Fade->Start, Fade->End, T));
            continue;
        }
        FTransition Done = Transitions.FindAndRemoveChecked(Key);
        Widget->SetRenderOpacity(Done.End);
        Widget->SetVisibility(Done.Target);
        Done.Settled.ExecuteIfBound();
    }
    if (!Transitions.IsEmpty() || !Presses.IsEmpty() || !Refusals.IsEmpty()) return true;
    TransitionTick.Reset();
    return false;
}

void UMythicUIManagerSubsystem::NotifyPlayerAdded(UCommonLocalPlayer *Player) {
    Super::NotifyPlayerAdded(Player);
    Player->OnPlayerControllerSet.RemoveAll(this);
    Player->OnPlayerControllerSet.AddUObject(this, &ThisClass::OnControllerChanged);
    BindModalLayerWatch(Player);
}

void UMythicUIManagerSubsystem::OnControllerChanged(UCommonLocalPlayer *Player, APlayerController *Controller) {
    ClearModalLayerWatch(Player);
    if (Controller) {
        // CommonGame may still be replacing the layout in another listener.
        ModalWatches.FindOrAdd(Player).Retry = GetGameInstance()->GetTimerManager().SetTimerForNextTick(
            FTimerDelegate::CreateUObject(this, &ThisClass::BindModalLayerWatch, TWeakObjectPtr<UCommonLocalPlayer>(Player)));
    }
}

void UMythicUIManagerSubsystem::BindModalLayerWatch(TWeakObjectPtr<UCommonLocalPlayer> Player) {
    if (!Player.IsValid() || !bModalLayerAffectsOtherLayers || !ModalLayer.IsValid()) {
        return;
    }
    FPlayerModalWatch &Watch = ModalWatches.FindOrAdd(Player);
    if (Watch.Modal.IsValid()) {
        return;
    }
    const UGameUIPolicy *Policy = GetCurrentUIPolicy();
    UPrimaryGameLayout *Layout = Policy ? Policy->GetRootLayout(Player.Get()) : nullptr;
    UCommonActivatableWidgetContainerBase *Modal = Layout ? Layout->GetLayerWidget(ModalLayer) : nullptr;
    if (!Modal) {
        if (++Watch.Attempts <= MaxModalWatchAttempts) {
            GetGameInstance()->GetTimerManager().SetTimer(Watch.Retry,
                FTimerDelegate::CreateUObject(this, &ThisClass::BindModalLayerWatch, Player), ModalWatchRetrySeconds, false);
        }
        return;
    }
    Watch.Modal = Modal;
    Modal->OnDisplayedWidgetChanged().AddUObject(this, &ThisClass::ApplyModalLayerEffect, Player);
    for (FGameplayTag LayerTag : OtherLayers) {
        if (auto *Layer = Layout->GetLayerWidget(LayerTag); Layer && Layer != Modal) {
            Watch.Layers.Add(Layer);
            Layer->OnDisplayedWidgetChanged().AddUObject(this, &ThisClass::ApplyModalLayerEffect, Player);
        }
    }
    ApplyModalLayerEffect(Modal->GetActiveWidget(), Player);
}

void UMythicUIManagerSubsystem::RestoreVisibility(FPlayerModalWatch &Watch) {
    for (const auto &Entry : Watch.PreviousVisibility) {
        if (UWidget *Widget = Entry.Key.Get()) {
            Transition(Widget, Entry.Value);
        }
    }
    Watch.PreviousVisibility.Reset();
}

void UMythicUIManagerSubsystem::ApplyModalLayerEffect(UCommonActivatableWidget *, TWeakObjectPtr<UCommonLocalPlayer> Player) {
    FPlayerModalWatch *Watch = ModalWatches.Find(Player);
    if (!Watch) {
        return;
    }
    if (!Watch->Modal.IsValid() || !Watch->Modal->GetActiveWidget()) {
        RestoreVisibility(*Watch);
        return;
    }
    auto Hide = [this, Watch](UWidget *Widget) {
        if (Widget) {
            Watch->PreviousVisibility.FindOrAdd(Widget, Widget->GetVisibility());
            Transition(Widget, OtherLayersVisibility);
        }
    };
    for (const auto &Entry : Watch->Layers) {
        if (auto *Layer = Entry.Get()) {
            // CommonUI reads the active widget's own visibility when resolving input focus.
            Hide(Layer->GetActiveWidget());
            Hide(Layer);
        }
    }
}

void UMythicUIManagerSubsystem::ClearModalLayerWatch(UCommonLocalPlayer *Player) {
    FPlayerModalWatch Watch;
    if (!ModalWatches.RemoveAndCopyValue(Player, Watch)) {
        return;
    }
    GetGameInstance()->GetTimerManager().ClearTimer(Watch.Retry);
    if (auto *Modal = Watch.Modal.Get()) {
        Modal->OnDisplayedWidgetChanged().RemoveAll(this);
    }
    for (const auto &Entry : Watch.Layers) {
        if (auto *Layer = Entry.Get()) {
            Layer->OnDisplayedWidgetChanged().RemoveAll(this);
        }
    }
    RestoreVisibility(Watch);
}

void UMythicUIManagerSubsystem::NotifyPlayerRemoved(UCommonLocalPlayer *Player) {
    Player->OnPlayerControllerSet.RemoveAll(this);
    ClearModalLayerWatch(Player);
    Super::NotifyPlayerRemoved(Player);
}

void UMythicUIManagerSubsystem::NotifyPlayerDestroyed(UCommonLocalPlayer *Player) {
    Player->OnPlayerControllerSet.RemoveAll(this);
    ClearModalLayerWatch(Player);
    Super::NotifyPlayerDestroyed(Player);
}

void UMythicUIManagerSubsystem::SetModalAffectsOtherLayers(bool bInModalAffectsOtherLayers, FGameplayTag InModalLayer, FGameplayTagContainer InOtherLayers,
                                                           ESlateVisibility InOtherLayersVisibility) {
    this->bModalLayerAffectsOtherLayers = bInModalAffectsOtherLayers;
    this->ModalLayer = InModalLayer;
    this->OtherLayers = InOtherLayers;
    this->OtherLayersVisibility = InOtherLayersVisibility;
    for (ULocalPlayer *LocalPlayer : GetGameInstance()->GetLocalPlayers()) {
        if (UCommonLocalPlayer *Player = Cast<UCommonLocalPlayer>(LocalPlayer)) {
            ClearModalLayerWatch(Player);
            BindModalLayerWatch(Player);
        }
    }
}

void UMythicUIManagerSubsystem::AddWidgetInstanceToLayer(FGameplayTag LayerName, const APlayerController *Controller, UCommonActivatableWidget *Widget) {
    TWeakObjectPtr<UCommonActivatableWidgetContainerBase> Layer;
    TryAddWidgetInstanceToPlayerLayer(LayerName, Controller, Widget, Layer);
}

bool UMythicUIManagerSubsystem::TryAddWidgetInstanceToPlayerLayer(FGameplayTag LayerName,
    const APlayerController* Controller,UCommonActivatableWidget* Widget,
    TWeakObjectPtr<UCommonActivatableWidgetContainerBase>& AttachedLayer) {
    AttachedLayer.Reset();
    const auto* LP=IsValid(Controller) ? Cast<UCommonLocalPlayer>(Controller->GetLocalPlayer()):nullptr;
    const auto* Policy=GetCurrentUIPolicy();
    if (!LP || !Controller->IsLocalController() || Controller->GetGameInstance()!=GetGameInstance()
        || !IsValid(Widget) || Widget->GetOwningPlayer()!=Controller || Widget->GetOwningLocalPlayer()!=LP
        || Widget->GetWorld()!=Controller->GetWorld() || !Policy) return false;
    auto* Layout=Policy->GetRootLayout(LP);
    auto* Layer=Layout ? Layout->GetLayerWidget(LayerName):nullptr;
    if (!Layer || Layer->GetWidgetList().Contains(Widget)) return false;
    // The wheel may cancel synchronously during AddWidgetInstance. Retain the real layer before that callback.
    AttachedLayer=Layer;
    Layer->AddWidgetInstance(*Widget);
    return IsValid(Controller) && IsValid(Widget) && IsValid(Layer)
        && Widget->GetOwningPlayer()==Controller && Widget->GetOwningLocalPlayer()==LP
        && Layer->GetWidgetList().Contains(Widget);
}

void UMythicUIManagerSubsystem::RemoveWidgetInstanceFromLayer(FGameplayTag LayerName, const APlayerController *Controller, UCommonActivatableWidget *Widget) {
    if (!IsValid(Controller) || !Controller->GetLocalPlayer() || !IsValid(Widget) || Widget->GetOwningPlayer() != Controller
        || Controller->GetGameInstance() != GetGameInstance()) {
        return;
    }
    const UGameUIPolicy *Policy = GetCurrentUIPolicy();
    const UCommonLocalPlayer *Player = Cast<UCommonLocalPlayer>(Controller->GetLocalPlayer());
    UPrimaryGameLayout *Layout = Policy && Player ? Policy->GetRootLayout(Player) : nullptr;
    if (auto *Layer = Layout ? Layout->GetLayerWidget(LayerName) : nullptr; Layer && Layer->GetWidgetList().Contains(Widget)) {
        Layer->RemoveWidget(*Widget);
    }
}
