

#include "MythicHUDLayout.h"
#include "UI/HUD/MythicHudBannerWidget.h"

#include "Blueprint/WidgetTree.h"
#include "CommonUIExtensions.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "PrimaryGameLayout.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "Components/NamedSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "UI/Widgets/MythicCombatUtilityOverlay.h"
#include "UI/Widgets/MythicContainerMenuWidget.h"
#include "Components/PanelWidget.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "NativeGameplayTags.h"
#include "UI/MythicTags_UI.h"
#include "UI/Menu/MythicMenuShell.h"
#include "UI/Dialogue/MythicSpeakerPage.h"
#include "GAS/MythicCombatComponent.h"
#include "GameFramework/PlayerController.h"
#include "UObject/UObjectIterator.h"
#include "GameFramework/PlayerState.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicTagComponent.h"
#include "TimerManager.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Controls/MythicGameplayWheel.h"
#include "UI/MythicUIKit.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Nameplate/MythicNameplateLayer.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicAbilityIntentComponent.h"

namespace {
const FNativeGameplayTag *const HudCombatStates[] = {&GAS_STATE_INCOMBAT, &GAS_STATE_DOWNED, &GAS_STATE_DEAD};
}

UMythicHUDLayout::UMythicHUDLayout(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer) {}

void UMythicHUDLayout::NativeOnInitialized() {
    // SystemMenu belongs to the local controls router. The gameplay HUD must not
    // register CommonUI's default Back handler ahead of that physical-key route.
    bIsBackHandler=false;
    // Gameplay's HUD must never restore the borrowed inventory after it returns to a collapsed slot.
    // CommonUI owns the local viewport fallback and its modal / PIE focus guards.
    SetIsFocusable(false); bAutoRestoreFocus=false; bSupportsActivationFocus=true;
    Super::NativeOnInitialized();

    if (WorldOverlaySlot && WidgetTree && !WorldOverlayStack) {
        UWidget *Existing = WorldOverlaySlot->GetContent();
        if (Existing) Existing->RemoveFromParent();
        WorldOverlayStack = WidgetTree->ConstructWidget<UOverlay>();
        WorldOverlayStack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        WorldOverlaySlot->AddChild(WorldOverlayStack);
        const auto AddWorldLayer = [this](UWidget *Widget) {
            if (!Widget) return;
            auto *Layer = WorldOverlayStack->AddChildToOverlay(Widget);
            Layer->SetHorizontalAlignment(HAlign_Fill);
            Layer->SetVerticalAlignment(VAlign_Fill);
        };
        AddWorldLayer(Existing);
        NameplateLayer = Cast<UMythicNameplateLayer>(Existing);
        if (!NameplateLayer && NameplateLayerClass) {
            NameplateLayer = WorldLayers.GetOrCreateInstance<UMythicNameplateLayer>(NameplateLayerClass);
            AddWorldLayer(NameplateLayer);
        }
        if (PartySignalsClass) {
            CombatUtilityOverlay = WorldLayers.GetOrCreateInstance<UMythicCombatUtilityOverlay>(PartySignalsClass);
            AddWorldLayer(CombatUtilityOverlay);
        }
        if (const auto *Kit = UMythicUIKit::Get(); Kit && Kit->GameplayWheelClass) {
            GameplayWheel = WorldLayers.GetOrCreateInstance<UMythicGameplayWheel>(Kit->GameplayWheelClass);
            if (GameplayWheel) {
                // The director keeps its current target while the wheel owns the verbs.
                GameplayWheel->OnActivated().AddWeakLambda(this, [this] {
                    if (NameplateLayer) UMythicUIManagerSubsystem::Transition(NameplateLayer, ESlateVisibility::Collapsed);
                    SetSalienceTicking(true);
                });
                GameplayWheel->OnDeactivated().AddWeakLambda(this, [this] {
                    if (NameplateLayer) UMythicUIManagerSubsystem::Transition(NameplateLayer, ESlateVisibility::SelfHitTestInvisible);
                    SetSalienceTicking(true);
                });
            }
        }
    }

    if (ULocalPlayer *LocalPlayer = GetOwningLocalPlayer()) {
        if (auto* Router = LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>()) {
            BoundInputRouter = Router;
            InputConfigHandle = Router->OnActiveInputConfigChanged().AddUObject(this, &ThisClass::HandleGameplayInputConfig);
        }
    }

    BindContextualElements();
    BindCombatState();

    if (UMythicUserSettings *Settings = UMythicUserSettings::Get()) {
        AccessibilityHandle = Settings->OnAccessibilityChanged.AddUObject(this, &UMythicHUDLayout::HandleAccessibilityChanged);
    }
}

TOptional<FUIInputConfig> UMythicHUDLayout::GetDesiredInputConfig() const {
    const auto* PC=GetOwningPlayer<AMythicPlayerController>();
    const bool bWorldCursor=PC && PC->AbilityIntentComponent
        && PC->AbilityIntentComponent->GetSelectedCameraMode().AbilityAimPolicy==EMythicAbilityAimPolicy::WorldCursor;
    return FUIInputConfig(ECommonInputMode::Game,bWorldCursor ? EMouseCaptureMode::CaptureDuringMouseDown : EMouseCaptureMode::CapturePermanently,!bWorldCursor);
}

void UMythicHUDLayout::HandleAccessibilityChanged() {
    SetSalienceTicking(true);
    OnHUDRevealChanged.Broadcast(IsHUDRevealed());
}

void UMythicHUDLayout::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    WorldLayers.ReleaseAllSlateResources();
}

void UMythicHUDLayout::NativeDestruct() {
    if (auto* Router = BoundInputRouter.Get()) Router->OnActiveInputConfigChanged().Remove(InputConfigHandle);
    InputConfigHandle.Reset();
    BoundInputRouter.Reset();
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(SalienceTimer);
        World->GetTimerManager().ClearTimer(CombatBindTimer);
    }
    if (UMythicUserSettings *Settings = UMythicUserSettings::Get(); Settings && AccessibilityHandle.IsValid()) {
        Settings->OnAccessibilityChanged.Remove(AccessibilityHandle);
        AccessibilityHandle.Reset();
    }
    if (const APlayerController *PC = GetOwningPlayer()) {
        if (APlayerState *PS = PC->PlayerState) {
            if (UMythicCombatComponent *ASC = UMythicCombatComponent::Find(PS)) {
                for (const auto *State : HudCombatStates) {
                    UMythicTagComponent::OnHeld(*ASC, *State).RemoveAll(this);
                }
                ASC->OnHealthSampleChanged.RemoveAll(this);
            }
        }
    }
    // The stack remains part of the HUD tree across a Slate reconstruction.
    // Child NativeDestruct unbinds; NativeConstruct reattaches exact-owner events.
    Super::NativeDestruct();
}

void UMythicHUDLayout::HandleGameplayInputConfig(FUIInputConfig Config) {
    auto* Router = BoundInputRouter.Get();
    auto* LocalPlayer = GetOwningLocalPlayer();
    if (!IsActivated() || !Router || Router->GetLeafmostActivatableWidget() != this
        || Config.GetInputMode() != ECommonInputMode::Game || Router->GetActiveInputMode() != ECommonInputMode::Game
        || !InventorySlot || InventorySlot->GetVisibility() != ESlateVisibility::Collapsed
        || !LocalPlayer || !LocalPlayer->ViewportClient || !FSlateApplication::IsInitialized()) return;

    auto& Slate = FSlateApplication::Get();
    if (Slate.GetActiveModalWindow()) return;
    const auto User = LocalPlayer->GetSlateUser();
    const auto Viewport = LocalPlayer->ViewportClient->GetGameViewportWidget();
    const auto Inventory = InventorySlot->GetCachedWidget();
    if (!User || !Viewport || !Inventory) return;

    FWidgetPath CurrentPath;
    if (const auto Focus = User->GetFocusedWidget()) Slate.GeneratePathToWidgetUnchecked(Focus.ToSharedRef(), CurrentPath, EVisibility::All);
    // Preserve CommonUI's exact local viewport guard, including when several PIE windows exist.
    if (!CurrentPath.ContainsWidget(Viewport.Get())) return;
    FWidgetPath PendingPath;
    if (const auto Pending = LocalPlayer->GetSlateOperations().GetUserFocusRecepient()) Slate.GeneratePathToWidgetUnchecked(Pending.ToSharedRef(), PendingPath, EVisibility::All);
    if (CurrentPath.ContainsWidget(Inventory.Get()) || PendingPath.ContainsWidget(Inventory.Get())) {
        // CommonUI otherwise considers the returned inventory an acceptable HUD descendant even while collapsed.
        // Set the pending target before its leaf-focus pass; do not clear focus or borrow another player's viewport.
        LocalPlayer->GetSlateOperations().SetUserFocus(Viewport.ToSharedRef(), EFocusCause::SetDirectly, false);
    }
}

void UMythicHUDLayout::BindContextualElements() {
    for (const FMythicHUDElementBinding &Binding : ContextualElements) {
        if (Binding.WidgetName.IsNone()) {
            continue;
        }
        UWidget *Widget = FindNamedWidgetDeep(Binding.WidgetName);
        if (!Widget) {
            UE_LOG(LogTemp, Warning, TEXT("MythicHUDLayout: contextual element '%s' not found in %s"),
                   *Binding.WidgetName.ToString(), *GetName());
            continue;
        }
        RegisterHUDElement(Widget, Binding.Rule.Resting, Binding.Rule.Group);
        if (FMythicHUDElementState *State = FindElementState(Widget)) {
            State->bHasRule = true;
            State->Rule = Binding.Rule;
        }
    }
    ApplyRules();
    SetSalienceTicking(true);
}

void UMythicHUDLayout::BindCombatState() {
    constexpr int32 MaxCombatBindAttempts = 20;

    const APlayerController *PC = GetOwningPlayer();
    UMythicCombatComponent *ASC = nullptr;
    if (PC && PC->PlayerState) {
        ASC = UMythicCombatComponent::Find(PC->PlayerState);
    }

    if (!ASC) {
        if (UWorld *World = GetWorld(); World && ++CombatBindAttempts <= MaxCombatBindAttempts) {
            World->GetTimerManager().SetTimer(CombatBindTimer, FTimerDelegate::CreateWeakLambda(this, [this]() {
                BindCombatState();
            }), 0.25f, false);
        }
        return;
    }

    ASC->OnHealthSampleChanged.AddWeakLambda(this, [this](float Before, float After) {
        // Removing gear may lower maximum health while the player is safe.
        if (After < Before && (bInCombat || After <= 0.f)) InterruptReading();
    });
    bInCombat = UMythicTagComponent::Has(ASC, GAS_STATE_INCOMBAT);
    bDowned = UMythicTagComponent::Has(ASC, GAS_STATE_DOWNED);
    bDead = UMythicTagComponent::Has(ASC, GAS_STATE_DEAD);
    if (HudBanner) HudBanner->SetInDanger(bInCombat || bDowned || bDead);
    for (const auto *State : HudCombatStates) {
        UMythicTagComponent::OnHeld(*ASC, *State).AddUObject(this, &UMythicHUDLayout::HandleCombatTagChanged);
    }
    SetSalienceTicking(true);
}

void UMythicHUDLayout::HandleCombatTagChanged(const FGameplayTag Tag, int32 NewCount) {
    const bool bHeld = NewCount > 0;
    if (Tag == GAS_STATE_DOWNED) bDowned = bHeld;
    else if (Tag == GAS_STATE_DEAD) bDead = bHeld;
    else bInCombat = bHeld;
    if (HudBanner) HudBanner->SetInDanger(bInCombat || bDowned || bDead);
    if (bHeld) InterruptReading();
    SetSalienceTicking(true);
}

void UMythicHUDLayout::InterruptReading() {
    auto *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(GetOwningPlayer());
    auto *Modal = Layout ? Layout->GetLayerWidget(UI_LAYER_MODAL) : nullptr;
    if (auto *Speaker = Modal ? Cast<UMythicSpeakerPage>(Modal->GetActiveWidget()) : nullptr) Speaker->DeactivateWidget();
    auto *Menu = Layout ? Layout->GetLayerWidget(UI_LAYER_MENU) : nullptr;
    auto *Active = Menu ? Menu->GetActiveWidget() : nullptr;
    if (Active && (Active->IsA<UMythicMenuShell>() || Active->IsA<UMythicContainerMenuWidget>())) {
        Active->DeactivateWidget();
    }
}

bool UMythicHUDLayout::ApplyRules() {
    const UWorld *World = GetWorld();
    const double Now = World ? World->GetTimeSeconds() : 0.0;
    bool bAnyActive = false;

    for (FMythicHUDElementState &State : HUDElements) {
        if (!State.bHasRule || !State.Widget.IsValid()) {
            continue;
        }
        EMythicHUDSalience Want;
        if (Now < State.ActivityUntil) {
            Want = EMythicHUDSalience::Lit;
            bAnyActive = true;
        }
        else {
            Want = bInCombat ? State.Rule.InCombat : State.Rule.Resting;
        }
        const bool bResponding = State.Rule.Group == EMythicHUDGroup::Skills && Now < State.ActivityUntil;
        if (State.Want != Want || State.bEssential != bResponding) {
            State.bEssential = bResponding;
            State.Want = Want;
            SetSalienceTicking(true);
        }
    }
    return bAnyActive;
}

void UMythicHUDLayout::PokeElement(UWidget *Element) {
    FMythicHUDElementState *State = FindElementState(Element);
    if (!State || !State->bHasRule || State->Rule.ActivityHoldSeconds <= 0.0f) {
        return;
    }
    const UWorld *World = GetWorld();
    State->ActivityUntil = (World ? World->GetTimeSeconds() : 0.0) + State->Rule.ActivityHoldSeconds;
    ApplyRules();
    SetSalienceTicking(true);
}

void UMythicHUDLayout::PokeElementByName(FName WidgetName) {
    for (const auto &State : HUDElements) {
        if (auto *Widget = State.Widget.Get(); Widget && Widget->GetFName() == WidgetName) {
            PokeElement(Widget);
            return;
        }
    }
}

UWidget *UMythicHUDLayout::FindNamedWidgetDeep(FName WidgetName) const {
    if (WidgetName.IsNone()) {
        return nullptr;
    }
    if (UWidget *Direct = const_cast<UMythicHUDLayout *>(this)->GetWidgetFromName(WidgetName)) {
        return Direct;
    }
    // Elements the HUD fades by name usually live inside a child user widget (RuneRow inside WBP_PlayerStatus),
    // and GetWidgetFromName only searches this Blueprint's own tree.
    UWidget *Found = nullptr;
    TArray<const UUserWidget *> Pending;
    Pending.Add(this);
    while (Pending.Num() > 0 && !Found) {
        const UUserWidget *Owner = Pending.Pop(EAllowShrinking::No);
        if (!Owner || !Owner->WidgetTree) {
            continue;
        }
        Owner->WidgetTree->ForEachWidget([&](UWidget *Child) {
            if (Found || !Child) {
                return;
            }
            if (UUserWidget *Nested = Cast<UUserWidget>(Child)) {
                if (Nested->WidgetTree) {
                    if (UWidget *Hit = Nested->WidgetTree->FindWidget(WidgetName)) {
                        Found = Hit;
                        return;
                    }
                }
                Pending.Add(Nested);
            }
        });
    }
    return Found;
}

UMythicHUDLayout::FMythicHUDElementState *UMythicHUDLayout::FindElementState(const UWidget *Element) {
    if (!Element) {
        return nullptr;
    }
    for (FMythicHUDElementState &State : HUDElements) {
        if (State.Widget.Get() == Element) {
            return &State;
        }
    }
    return nullptr;
}


namespace {
    float SalienceTargetAlpha(EMythicHUDSalience Want, bool bRevealAll) {
        return (!bRevealAll && Want == EMythicHUDSalience::Hidden) ? 0.0f : 1.0f;
    }

    float SalienceTargetTint(EMythicHUDSalience Want, bool bRevealAll, float DimTint) {
        return (bRevealAll || Want == EMythicHUDSalience::Lit) ? 1.0f : FMath::Clamp(DimTint, 0.0f, 1.0f);
    }

    float GetWidgetTint(const UWidget *Widget) {
        const UUserWidget *AsUser = Cast<UUserWidget>(Widget);
        return AsUser ? AsUser->GetColorAndOpacity().R : 1.0f;
    }

    bool SetWidgetTint(UWidget *Widget, float Tint) {
        if (UUserWidget *AsUser = Cast<UUserWidget>(Widget)) {
            AsUser->SetColorAndOpacity(FLinearColor(Tint, Tint, Tint, 1.0f));
            return true;
        }
        return false;
    }
}

bool UMythicHUDLayout::ShouldRevealEverything() const {
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    return bHUDRevealed || (Settings && Settings->GetAlwaysShowHUD());
}

float UMythicHUDLayout::AccessibilityHUDOpacity() {
    const UMythicUserSettings *UserSettings = UMythicUserSettings::Get();
    return UserSettings ? UserSettings->GetHUDOpacity() : 1.0f;
}

FMythicHUDReading UMythicHUDLayout::ResolveSalience(const FMythicHUDElementState &State) const {
    const auto *Settings = UMythicUserSettings::Get();
    const auto Mode = Settings ? Settings->HUDMode(State.Rule.Group) : EMythicHUDMode::Contextual;
    return State.Rule.Resolve(State.Want, Mode, bHUDRevealed, State.bEssential);
}

void UMythicHUDLayout::RegisterHUDElement(UWidget *Element, EMythicHUDSalience InitialSalience, EMythicHUDGroup Group) {
    if (!Element) return;
    if (auto *Existing = FindElementState(Element)) {
        Existing->Want = InitialSalience;
        if (!Existing->bHasRule) Existing->Rule.Group = Group;
        SetSalienceTicking(true);
        return;
    }
    auto &State = HUDElements.AddDefaulted_GetRef();
    State.Widget = Element;
    State.Rule.Group = Group;
    State.Want = InitialSalience;
    const auto Start = ResolveSalience(State);
    const float StartAlpha = SalienceTargetAlpha(Start.Want, Start.bReveal) * AccessibilityHUDOpacity();
    Element->SetRenderOpacity(StartAlpha);
    SetWidgetTint(Element, SalienceTargetTint(Start.Want, Start.bReveal, DimOpacity));
    Element->SetVisibility(StartAlpha > 0.f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicHUDLayout::UnregisterHUDElement(UWidget *Element) {
    HUDElements.RemoveAll([Element](const FMythicHUDElementState &State) {
        return !State.Widget.IsValid() || State.Widget.Get() == Element;
    });
    if (HUDElements.Num() == 0) {
        SetSalienceTicking(false);
    }
}

void UMythicHUDLayout::SetElementSalience(UWidget *Element, EMythicHUDSalience Salience, bool bEssential) {
    if (!Element) return;
    auto *State = FindElementState(Element);
    if (!State) {
        RegisterHUDElement(Element, Salience);
        State = FindElementState(Element);
    }
    if (State && (State->Want != Salience || State->bEssential != bEssential)) {
        State->Want = Salience;
        State->bEssential = bEssential;
        SetSalienceTicking(true);
    }
}

void UMythicHUDLayout::SetElementDimTint(UWidget *Element, float DimTint) {
    for (FMythicHUDElementState &State : HUDElements) {
        if (State.Widget.Get() == Element) {
            State.DimTintOverride = FMath::Clamp(DimTint, 0.0f, 1.0f);
            SetWidgetTint(Element, SalienceTargetTint(ResolveSalience(State).Salience(), false, State.DimTintOverride));
            return;
        }
    }
}

bool UMythicHUDLayout::YieldContextualElements() const {
    // Activity timers keep running. Vitals and rescue prompts remain independent.
    return bDowned || bDead || (GameplayWheel && GameplayWheel->IsActivated());
}

EMythicHUDSalience UMythicHUDLayout::GetElementSalience(const UWidget *Element) const {
    for (const FMythicHUDElementState &State : HUDElements) {
        if (State.Widget.Get() == Element) {
            if (State.bHasRule && YieldContextualElements()) return EMythicHUDSalience::Hidden;
            return ResolveSalience(State).Salience();
        }
    }
    return EMythicHUDSalience::Hidden;
}

void UMythicHUDLayout::HandleRevealHUD() {
    bHUDRevealed = !bHUDRevealed;
    SetSalienceTicking(true);
    OnHUDRevealChanged.Broadcast(IsHUDRevealed());
}

void UMythicHUDLayout::SetSalienceTicking(bool bEnabled) {
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    constexpr float Interval = 1.0f / 30.0f;
    if (bEnabled) {
        if (!World->GetTimerManager().IsTimerActive(SalienceTimer)) {
            World->GetTimerManager().SetTimer(SalienceTimer, FTimerDelegate::CreateWeakLambda(this, [this]() {
                TickSalience(1.0f / 30.0f);
            }), Interval, true);
        }
    }
    else {
        World->GetTimerManager().ClearTimer(SalienceTimer);
    }
}

void UMythicHUDLayout::TickSalience(float DeltaSeconds) {
    // Expiry can change a target on the very tick that would otherwise stop the timer.
    const bool bWindowOpen = ApplyRules();
    const bool bSuppressContext = YieldContextualElements();
    bool bAnyMoving = false;

    for (int32 Index = HUDElements.Num() - 1; Index >= 0; --Index) {
        UWidget *Widget = HUDElements[Index].Widget.Get();
        if (!Widget) {
            HUDElements.RemoveAtSwap(Index);
            continue;
        }

        const auto [Want, bReveal] = ResolveSalience(HUDElements[Index]);
        const bool bYield = bSuppressContext && HUDElements[Index].bHasRule;
        const float TargetAlpha = bYield ? 0.f : SalienceTargetAlpha(Want, bReveal) * AccessibilityHUDOpacity();
        const float DimTint = HUDElements[Index].DimTintOverride >= 0.0f ? HUDElements[Index].DimTintOverride : DimOpacity;
        const float TargetTint = SalienceTargetTint(Want, bReveal, DimTint);

        const float CurrentAlpha = Widget->GetRenderOpacity();
        const float CurrentTint = GetWidgetTint(Widget);
        const bool bTintable = Cast<UUserWidget>(Widget) != nullptr;

        const bool bAlphaSettled = FMath::IsNearlyEqual(CurrentAlpha, TargetAlpha, 0.004f);
        const bool bTintSettled = !bTintable || FMath::IsNearlyEqual(CurrentTint, TargetTint, 0.004f);

        const auto TargetVisibility = bAlphaSettled && TargetAlpha <= 0.f
            ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible;
        if (Widget->GetVisibility() != TargetVisibility) Widget->SetVisibility(TargetVisibility);
        if (bAlphaSettled && bTintSettled) {
            if (CurrentAlpha != TargetAlpha) {
                Widget->SetRenderOpacity(TargetAlpha);
            }
            if (bTintable && CurrentTint != TargetTint) {
                SetWidgetTint(Widget, TargetTint);
            }
            continue;
        }

        if (!bAlphaSettled) {
            const float Speed = TargetAlpha > CurrentAlpha ? SalienceFadeInSpeed : SalienceFadeOutSpeed;
            Widget->SetRenderOpacity(FMath::FInterpConstantTo(CurrentAlpha, TargetAlpha, DeltaSeconds, Speed));
        }
        if (!bTintSettled) {
            const float Speed = TargetTint > CurrentTint ? SalienceFadeInSpeed : SalienceFadeOutSpeed;
            SetWidgetTint(Widget, FMath::FInterpConstantTo(CurrentTint, TargetTint, DeltaSeconds, Speed));
        }
        bAnyMoving = true;
    }


    if (!bAnyMoving && !bWindowOpen) {
        SetSalienceTicking(false);
    }
}

void UMythicHUDLayout::PresentInteractionMenu(UMythicActivatableWidget *Menu) {
    APlayerController *PC = Menu ? Menu->GetOwningPlayer() : nullptr;
    UPrimaryGameLayout *Layout = PC ? UPrimaryGameLayout::GetPrimaryGameLayout(PC) : nullptr;
    if (UCommonActivatableWidgetContainerBase *Layer = Layout ? Layout->GetLayerWidget(UI_LAYER_MENU) : nullptr) {
        Menu->ConfigureMenuDismissAction();
        Layer->AddWidgetInstance(*Menu);
    }
}

void UMythicHUDLayout::OpenContainerMenu(const FMythicContainerVisit &Visit) {
    TSubclassOf<UMythicContainerMenuWidget> MenuClass = StorageMenuClass;
    if (Visit.Container->IsA<UMythicVendorInventory>()) MenuClass = Visit.bMovesGoods ? OwnStallMenuClass : VendorMenuClass;
    if (Visit.Container->IsA<UMythicStationInventory>()) MenuClass = StationMenuClass;
    if (UPrimaryGameLayout *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(GetOwningPlayer())) {
        Layout->PushWidgetToLayerStack<UMythicContainerMenuWidget>(UI_LAYER_MENU, MenuClass,
            [](UMythicContainerMenuWidget &Menu) { Menu.ConfigureMenuDismissAction(); });
    }
}

void UMythicHUDLayout::HandleMenuAction() {
    if (UMythicMenuShell *Existing = ActiveMenuShell.Get(); Existing && Existing->IsActivated()) {
        Existing->DeactivateWidget();
        return;
    }

    OpenMenuOnPage(NAME_None);
}


void UMythicHUDLayout::OpenMenuOnPage(FName PageId) {
    if (!MenuShellClass) {
        return;
    }

    if (UMythicMenuShell *Existing = ActiveMenuShell.Get()) {
        if (Existing->IsActivated()) {
            Existing->OpenPage(PageId);
            return;
        }
    }

    if (auto *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(GetOwningPlayer())) {
        ActiveMenuShell = Layout->PushWidgetToLayerStack<UMythicMenuShell>(UI_LAYER_MENU, MenuShellClass,
            [PageId](UMythicMenuShell &Menu) { Menu.SetOpeningPage(PageId); });
    }
}

UWidget *UMythicHUDLayout::BorrowInventoryWidget() {
    if (!InventorySlot || InventorySlot->GetChildrenCount() == 0) {
        return nullptr;
    }

    UWidget *Inventory = InventorySlot->GetChildAt(0);
    if (!Inventory) {
        return nullptr;
    }

    InventorySlot->RemoveChild(Inventory);
    InventorySlot->SetVisibility(ESlateVisibility::Collapsed);
    return Inventory;
}

void UMythicHUDLayout::ReturnInventoryWidget(UWidget *Widget) {
    if (!Widget || !InventorySlot) {
        return;
    }
    if (Widget->GetParent() == InventorySlot) {
        return;
    }
    if (UPanelWidget *Current = Widget->GetParent()) {
        Current->RemoveChild(Widget);
    }
    InventorySlot->AddChild(Widget);
    InventorySlot->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicHUDLayout::HandleEscapeAction() {
    if (APlayerController *PC = GetOwningPlayer()) {
        if (UPrimaryGameLayout *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(PC)) {
            if (UCommonActivatableWidgetContainerBase *MenuLayer = Layout->GetLayerWidget(UI_LAYER_MENU)) {
                if (UCommonActivatableWidget *Top = MenuLayer->GetActiveWidget()) {
                    Top->DeactivateWidget();
                    return;
                }
            }
        }
    }

    if (ensure(!EscapeMenuClass.IsNull())) {
        UCommonUIExtensions::PushStreamedContentToLayer_ForPlayer(GetOwningLocalPlayer(), UI_LAYER_MENU, EscapeMenuClass);
    }
}

static void MythicOpenMenu(const TArray<FString> &Args, UWorld *World) {
    if (!World) {
        UE_LOG(LogTemp, Warning, TEXT("Mythic.OpenMenu: no world"));
        return;
    }

    const APlayerController *PC = World->GetFirstPlayerController();
    if (!PC) {
        UE_LOG(LogTemp, Warning, TEXT("Mythic.OpenMenu: no player controller - is PIE running?"));
        return;
    }

    for (TObjectIterator<UMythicHUDLayout> It; It; ++It) {
        UMythicHUDLayout *Layout = *It;
        if (!IsValid(Layout) || Layout->HasAnyFlags(RF_ClassDefaultObject) || Layout->GetOwningPlayer() != PC) {
            continue;
        }
        const FString Arg = Args.Num() > 0 ? Args[0] : FString(TEXT("Character"));
        if (Arg.Equals(TEXT("Escape"), ESearchCase::IgnoreCase)) {
            UE_LOG(LogTemp, Log, TEXT("Mythic.OpenMenu: opening the escape menu"));
            Layout->HandleEscapeAction();
            return;
        }
        UE_LOG(LogTemp, Log, TEXT("Mythic.OpenMenu: opening page '%s'"), *Arg);
        Layout->OpenMenuOnPage(FName(*Arg));
        return;
    }

    UE_LOG(LogTemp, Warning, TEXT("Mythic.OpenMenu: no HUD layout for the local player"));
}

static FAutoConsoleCommandWithWorldAndArgs GMythicOpenMenuCmd(
    TEXT("Mythic.OpenMenu"),
    TEXT("Open the menu shell on a page id (default Character). The menu is a widget, so no aiming or key "
         "injection is involved - this is how a UI change gets verified in one step."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&MythicOpenMenu));
