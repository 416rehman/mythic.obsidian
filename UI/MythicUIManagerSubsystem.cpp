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
#include "UI/Settings/MythicUserSettings.h"
#include "TimerManager.h"
#include "GameFramework/PlayerController.h"
#include "GameUIPolicy.h"
#include "PrimaryGameLayout.h"
#include "Styling/StarshipCoreStyle.h"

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

void UMythicUIManagerSubsystem::Transition(UWidget *Widget, ESlateVisibility Target, FSimpleDelegate Settled,
                                             float ShownOpacity) {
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
    const float Duration = Preferences && Preferences->GetReducedInterfaceMotion()
        ? Style.ReducedFadeSeconds : FullDuration;
    if (!Manager || Duration <= 0.f || FMath::IsNearlyEqual(Start, End)) {
        Widget->SetRenderOpacity(End);
        Widget->SetVisibility(Target);
        Settled.ExecuteIfBound();
        return;
    }

    auto &Fade = Manager->Transitions.Add(Widget);
    Fade.Start = Start;
    Fade.End = End;
    Fade.Duration = Duration * FMath::Abs(End - Start);
    Fade.Target = Target;
    Fade.Settled = MoveTemp(Settled);
    // Use one real-time clock for all active transitions, including when solo play is paused.
    if (!Manager->TransitionTick.IsValid()) {
        Manager->TransitionTick = FTSTicker::GetCoreTicker().AddTicker(
            FTickerDelegate::CreateUObject(Manager, &ThisClass::AdvanceTransitions));
    }
    Widget->SetRenderOpacity(Start);
    Widget->SetVisibility(bReveal ? Target : ESlateVisibility::HitTestInvisible);
}

bool UMythicUIManagerSubsystem::AdvanceTransitions(float DeltaSeconds) {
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
        if (!Fade) continue;
        Fade->Elapsed += DeltaSeconds;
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
    if (!Transitions.IsEmpty()) return true;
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

void UMythicUIManagerSubsystem::SetFocusBrush(FSlateBrush InBrush) {
    OverridenFocusBrush = InBrush;
    FStarshipCoreStyle::SetFocusBrush(&OverridenFocusBrush);
}

void UMythicUIManagerSubsystem::SetColorOverride(ESlateColorOverride InColorOverride, FLinearColor InColor) {
    switch (InColorOverride) {
    case Selector:
        FStarshipCoreStyle::SetSelectorColor(InColor);
        break;
    case Selection:
        FStarshipCoreStyle::SetSelectionColor(InColor);
        break;
    case InactiveSelection:
        FStarshipCoreStyle::SetInactiveSelectionColor(InColor);
        break;
    case PressedSelection:
        FStarshipCoreStyle::SetPressedSelectionColor(InColor);
        break;
    }
}
