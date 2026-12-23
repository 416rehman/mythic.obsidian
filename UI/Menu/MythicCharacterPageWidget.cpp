// Copyright Stellar Games. All Rights Reserved.

#include "MythicCharacterPageWidget.h"


#include "AbilitySystemComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/HorizontalBox.h"
#include "UI/MythicUIKit.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/Menu/MythicAbilityPickerWidget.h"
#include "UI/Menu/MythicAppearanceWidget.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "UI/ViewModels/MythicRuneDescriber.h"
#include "UI/Inventory/MythicSocketRowWidget.h"
#include "UI/Widgets/MythicSectionHeader.h"
#include "UI/MythicUIStyle.h"
#include "Components/RichTextBlock.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Mythic/Mythic.h"
#include "Progression/MythicAchievementSet.h"
#include "Progression/MythicUnlockRuleSet.h"
#include "Settings/MythicValuesSettings.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "CommonButtonBase.h"
#include "CommonInputSubsystem.h"
#include "Components/VerticalBox.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "TimerManager.h"
#include "CommonActivatableWidget.h"
#include "CommonTextBlock.h"
#include "INotifyFieldValueChanged.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TileView.h"
#include "Components/TreeView.h"
#include "Components/PanelWidget.h"
#include "Components/VerticalBoxSlot.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/MythicTags_Inventory.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Engine/GameViewportClient.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Engine/LocalPlayer.h"
#include "MVVMSubsystem.h"
#include "View/MVVMView.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "UObject/UObjectIterator.h"
#include "UI/MythicHUDLayout.h"
#include "UI/Inventory/MythicInventoryInteractionCoordinator.h"
#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "UI/Widgets/MythicBoundActionButton.h"

namespace {
const FName Char_Percent(TEXT("Percent"));
const FName Char_ChipPercent(TEXT("ChipPercent"));
const FName Char_FillStart(TEXT("FillColorStart"));
const FName Char_FillEnd(TEXT("FillColorEnd"));
constexpr float InventoryModalWidth = 460.0f;
constexpr float DropPanelWidth = 300.0f;

bool CanDropOrMarkJunk(const UItemSlotVM *SlotVM, const UMythicInventoryComponent *Inventory) {
    const UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    const UItemDefinition *Definition = Item ? Item->GetItemDefinition() : nullptr;
    return Inventory && Definition && !SlotVM->GetIsEquipped()
        && !Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)
        && Inventory->CanPlayerTakeFromSlot(SlotVM->GetAbsoluteIndex());
}

/** The words of a rich-text line with every <Style> and </> dropped, for a block that cannot draw markup. */
FText CharacterPage_PlainText(const FText &Rich) {
    const FString Source = Rich.ToString();
    FString Plain;
    Plain.Reserve(Source.Len());
    bool bInTag = false;
    for (const TCHAR Char : Source) {
        if (Char == TEXT('<')) {
            bInTag = true;
        }
        else if (Char == TEXT('>') && bInTag) {
            bInTag = false;
        }
        else if (!bInTag) {
            Plain.AppendChar(Char);
        }
    }
    return FText::FromString(Plain);
}
}

void UMythicInventoryActionClickProxy::HandleClicked() {
    if (UMythicCharacterPageWidget *CharacterPage = Page.Get()) {
        CharacterPage->ExecuteInventoryUICommand(Command);
    }
}

void UMythicCharacterPageWidget::NativeConstruct() {
    // Pool before Super: activation can fire inside it, and a refresh must find these already built.
    BuildBagChrome();
    if (!AbilityPicker && AbilityPickerClass && GetOwningLocalPlayer()) AbilityPicker=CreateWidget<UMythicAbilityPickerWidget>(GetOwningPlayer(),AbilityPickerClass);
    BuildAbilitySockets();
    if (!RunePicker && RunePickerClass && GetOwningLocalPlayer()) {
        RunePicker = CreateWidget<UMythicRunePickerWidget>(GetOwningPlayer(), RunePickerClass);
    }

    Super::NativeConstruct();
    BuildInventoryInteractionChrome();

    if (BagCard) {
        FSlateBrush NoDraw;
        NoDraw.DrawAs = ESlateBrushDrawType::NoDrawType;
        BagCard->SetBrush(NoDraw);
        BagCard->SetPadding(FMargin(0.0f));
    }

    // The character's name heads this column, so the shared panel's own "STATS" eyebrow is redundant here.
    if (WidgetTree) {
        if (UUserWidget *Panel = Cast<UUserWidget>(WidgetTree->FindWidget(TEXT("StatPanel")))) {
            if (Panel->WidgetTree) {
                if (UWidget *PanelTitle = Panel->WidgetTree->FindWidget(TEXT("TitleText"))) {
                    PanelTitle->SetVisibility(ESlateVisibility::Collapsed);
                }
            }
        }
    }

    if (Img_XpBar && XpBarMaterial) {
        FSlateBrush Brush;
        Brush.SetResourceObject(XpBarMaterial);
        Brush.ImageSize = FVector2D(320.0f, 3.0f);
        Img_XpBar->SetBrush(Brush);
        XpBarMID = Img_XpBar->GetDynamicMaterial();
        if (XpBarMID) {
            XpBarMID->SetVectorParameterValue(Char_FillStart, XpFillStart);
            XpBarMID->SetVectorParameterValue(Char_FillEnd, XpFillEnd);
        }
    }
}

void UMythicCharacterPageWidget::BindProgression() {
    if (bProgressionBound) {
        return;
    }
    const APlayerController *PC = GetOwningPlayer();
    if (!PC) {
        return;
    }
    UAbilitySystemComponent *ASC = nullptr;
    if (APlayerState *PS = PC->PlayerState) {
        ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(PS);
    }
    if (!ASC) {
        return;
    }

    ProgressionEventHandle = ASC->AddGameplayEventTagContainerDelegate(
        FGameplayTagContainer(GAS_EVENT_PROFICIENCY_GAINED),
        FGameplayEventTagMulticastDelegate::FDelegate::CreateUObject(this, &UMythicCharacterPageWidget::HandleProficiencyEvent));
    bProgressionBound = true;
}

void UMythicCharacterPageWidget::UnbindProgression() {
    if (!bProgressionBound) {
        return;
    }
    if (const APlayerController *PC = GetOwningPlayer()) {
        if (APlayerState *PS = PC->PlayerState) {
            if (UAbilitySystemComponent *ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(PS)) {
                ASC->RemoveGameplayEventTagContainerDelegate(FGameplayTagContainer(GAS_EVENT_PROFICIENCY_GAINED),
                                                             ProgressionEventHandle);
            }
        }
    }
    ProgressionEventHandle.Reset();
    bProgressionBound = false;
}

void UMythicCharacterPageWidget::HandleProficiencyEvent(FGameplayTag Tag, const FGameplayEventData *Payload) {
    RefreshHeader();
}

void UMythicCharacterPageWidget::RefreshHeader() {
    const AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!PC) {
        return;
    }

    if (Txt_CharacterName) {
        const APlayerState *PS = PC->PlayerState;
        FString PlayerName = PS ? PS->GetPlayerName() : FString();

        // A default PlayerState name leaks the OS identity - either the machine name or the login user.
        const FString MachineName = FPlatformProcess::ComputerName();
        const FString OsUserName = FPlatformProcess::UserName();
        const bool bLeakedOsName =
            (!MachineName.IsEmpty() && PlayerName.StartsWith(MachineName)) ||
            (!OsUserName.IsEmpty() && PlayerName.StartsWith(OsUserName));
        if (PlayerName.IsEmpty() || bLeakedOsName) {
            Txt_CharacterName->SetText(NSLOCTEXT("Mythic", "UnnamedCharacter", "Unnamed"));
        }
        else {
            Txt_CharacterName->SetText(FText::FromString(PlayerName));
        }
    }

    const int32 Level = PC->GetPlayerLevel();
    if (Txt_Level && Level != LastShownLevel) {
        LastShownLevel = Level;
        Txt_Level->SetText(FText::Format(NSLOCTEXT("Mythic", "CharLevel", "Level {0}"), FText::AsNumber(Level)));
    }

    float Current = 0.0f;
    float Max = 0.0f;
    if (const APlayerState *PS = PC->PlayerState) {
        if (const UAbilitySystemComponent *ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(
                const_cast<APlayerState *>(PS))) {
            Current = UMythicStatComponent::Read(ASC, UMythicAttributeSet_Proficiencies::GetOverallXpAttribute());
            Max = UMythicStatComponent::Read(ASC, UMythicAttributeSet_Proficiencies::GetOverallXpMaxAttribute());
        }
    }

    const bool bProgressionLive = Max > 0.0f;
    const float Fraction = bProgressionLive ? FMath::Clamp(PC->GetPlayerLevelProgress(), 0.0f, 1.0f) : 0.0f;

    if (Img_XpBar) {
        Img_XpBar->SetVisibility(bProgressionLive ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (XpBarMID && bProgressionLive) {
        XpBarMID->SetScalarParameterValue(Char_Percent, Fraction);
        XpBarMID->SetScalarParameterValue(Char_ChipPercent, Fraction);
    }

    if (Txt_XpValue) {
        if (bProgressionLive) {
            // Progress through THIS level, not lifetime totals - "45 / 127929" tells a player nothing.
            int32 WindowLevel = 1;
            float IntoLevel = 0.0f;
            float LevelSpan = 0.0f;
            UMythicAttributeSet_Proficiencies::GetLevelXpWindow(Current, Max, WindowLevel, IntoLevel, LevelSpan);
            Txt_XpValue->SetVisibility(ESlateVisibility::HitTestInvisible);
            Txt_XpValue->SetText(FText::Format(NSLOCTEXT("Mythic", "CharXp", "{0} / {1}"),
                                               FText::AsNumber(FMath::FloorToInt(LevelSpan > 0.0f ? IntoLevel : Current)),
                                               FText::AsNumber(FMath::CeilToInt(LevelSpan > 0.0f ? LevelSpan : Max))));
        }
        else {
            Txt_XpValue->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UMythicCharacterPageWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    BuildDetailsCard();
    BorrowInventory();
    BindSlotSelection();
    // Observe the owning Slate user while the HUD inventory is borrowed by this page.
    if (FSlateApplication::IsInitialized() && !DetailsFocusHandle.IsValid()) {
        DetailsFocusHandle = FSlateApplication::Get().OnFocusChanging().AddUObject(
            this, &ThisClass::HandleOwnerFocusChanging);
    }
    BindInventoryEvents();
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->SetCharacterInventoryPageActive(true);
    }
    BindInventoryInputs();
    BindProgression();
    BindRunes();
    BuildAbilitySockets();
    RefreshAbilitySockets();
    RefreshHeader();
    BuildSockets();
    // Whatever changed while the page was away is state to record, not a landing to replay on entry.
    bSocketsDrawn = false;
    RefreshSockets();
    RestoreSelectionByGuid(true);
    RefreshInventoryActionBar();

    // Focus one tick late: at activation the borrowed strips are not yet in a visible Slate path, and
    // SetFocus on a widget without one fails silently.
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimerForNextTick(
            FTimerDelegate::CreateUObject(this, &UMythicCharacterPageWidget::FocusInitialSlot));
    }
}

UWidget *UMythicCharacterPageWidget::NativeGetDesiredFocusTarget() const {
    if (AbilitySockets.IsValidIndex(LastOpenedAbilitySocket)) if (auto* Hit=AbilitySockets[LastOpenedAbilitySocket]->GetFocusWidget()) return Hit;
    // The picker hands focus back to the socket it was opened from, not to whatever the bag last selected.
    if (UMythicRuneSocketWidget *Socket = GetSocketWidget(LastOpenedSocket)) {
        if (UWidget *Hit = Socket->GetFocusWidget()) {
            return Hit;
        }
    }
    if (const UItemSlotVM *Selected = GetSelectedSlot()) {
        for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
            if (UListView *List = Cast<UListView>(WeakList.Get())) {
                if (UUserWidget *Entry = List->GetEntryWidgetFromItem(const_cast<UItemSlotVM *>(Selected))) {
                    return Entry;
                }
            }
        }
    }
    if (UListView *Strip = WeaponStrip.Get()) {
        return Strip;
    }
    return Super::NativeGetDesiredFocusTarget();
}

void UMythicCharacterPageWidget::FocusInitialSlot() {
    if (!IsActivated() || !GetOwningLocalPlayer()) {
        return;
    }
    // The borrowed inventory's nested MVVM SetListItems bindings may publish one frame after activation.
    // Rebind against the now-populated lists and derive the authoritative VM from the first physical slot.
    BindSlotSelection();
    BindBagViewModel();
    // A client's PlayerState can arrive after activation; a second bind is a no-op on the host.
    BindRunes();
    RefreshSockets();
    if (BoundInventoryVM.IsValid()) {
        RestoreSelectionByGuid(true);
    }
    else {
        SelectFirstOccupiedSlot();
    }
    BindInventoryEvents();
    const auto* Router = GetOwningLocalPlayer()->GetSubsystem<UCommonUIActionRouterBase>();
    if (!Router || !Router->IsWidgetInActiveRoot(this)
        || (AbilityPicker && AbilityPicker->IsOnLayer()) || (RunePicker && RunePicker->IsActivated())
        || InventoryPageState != EInventoryPageState::Browsing || !GetOwningPlayer()
        || !FSlateApplication::IsInitialized() || FSlateApplication::Get().GetActiveModalWindow()) return;
    const auto* LocalPlayer = GetOwningLocalPlayer();
    const auto User = LocalPlayer->GetSlateUser();
    const auto Viewport = LocalPlayer->ViewportClient ? LocalPlayer->ViewportClient->GetGameViewportWidget() : nullptr;
    if (!User || !Viewport || !User->GetFocusedWidget()) return;
    FWidgetPath FocusPath;
    FSlateApplication::Get().GeneratePathToWidgetUnchecked(User->GetFocusedWidget().ToSharedRef(), FocusPath);
    if (!FocusPath.ContainsWidget(Viewport.Get())) return;
    // Preserve selection while honoring the socket focus chosen by the page and its pickers.
    if (UWidget* Target = NativeGetDesiredFocusTarget()) Target->SetUserFocus(GetOwningPlayer());
}

bool UMythicCharacterPageWidget::TryHandleNestedBackAction() {
    if (AppearanceEditor && AppearanceEditor->IsOnLayer()) { AppearanceEditor->Close(); return true; }
    if (AbilityPicker && AbilityPicker->IsOnLayer()) { AbilityPicker->Close(); return true; }
    if (InventoryPageState != EInventoryPageState::Browsing) {
        CloseInventoryModal(true);
        return true;
    }
    return false;
}

FReply UMythicCharacterPageWidget::NativeOnAnalogValueChanged(
    const FGeometry &InGeometry,
    const FAnalogInputEvent &InAnalogEvent) {
    if (InAnalogEvent.GetKey() == EKeys::Gamepad_RightY
        && FMath::Abs(InAnalogEvent.GetAnalogValue()) >= 0.18f
        && DetailsCard
        && DetailsCard->ScrollDetailsBy(-InAnalogEvent.GetAnalogValue() * 56.0f)) {
        return FReply::Handled();
    }
    return Super::NativeOnAnalogValueChanged(InGeometry, InAnalogEvent);
}

FReply UMythicCharacterPageWidget::NativeOnPreviewMouseButtonDown(
    const FGeometry &InGeometry,
    const FPointerEvent &InMouseEvent) {
    if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton
        && IsActivated() && InventoryPageState == EInventoryPageState::MoveTarget) {
        if (const FWidgetPath *HitPath = InMouseEvent.GetEventPath()) {
            for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
                UListViewBase *List = WeakList.Get();
                if (!List) {
                    continue;
                }
                for (UUserWidget *Entry : List->GetDisplayedEntryWidgets()) {
                    if (!Entry || !HitPath->ContainsWidget(Entry->GetCachedWidget().Get())) {
                        continue;
                    }
                    UItemSlotVM *ClickedSlot = Cast<UItemSlotVM>(UUserObjectListEntryLibrary::GetListItemObject(Entry));
                    if (ClickedSlot) {
                        HandleSlotClicked(ClickedSlot);
                        return FReply::Handled();
                    }
                }
            }
        }
    }
    // WBP_InventoryItemSlot legitimately captures the left press to begin drag detection. Pin the hovered item
    // during the tunnel phase so that drag handling cannot prevent an ordinary click from opening its details.
    if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton
        && InventoryPageState == EInventoryPageState::Browsing
        && HoveredItemGuid.IsValid()) {
        UItemSlotVM *HoveredSlot = DisplayedDetailsSlot.Get();
        UMythicItemInstance *HoveredItem = HoveredSlot ? HoveredSlot->TryGetItemInstance() : nullptr;
        if (HoveredItem && HoveredItem->GetItemInstanceGuid() == HoveredItemGuid) {
            SetSelectedSlot(HoveredSlot, FindListContaining(HoveredSlot));
        }
    }
    return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
}

void UMythicCharacterPageWidget::BuildInventoryInteractionChrome() {
    if (!WidgetTree) {
        return;
    }

    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    UPanelWidget *PageStack = Cast<UPanelWidget>(WidgetTree->FindWidget(TEXT("PageStack")));
    if (!InventoryFeedback && PageStack) {
        InventoryFeedback = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
        InventoryFeedback->SetVisibility(ESlateVisibility::Collapsed);
        PageStack->AddChild(InventoryFeedback);
    }
    if (!InventoryActionBar && PageStack) {
        InventoryActionBar = WidgetTree->ConstructWidget<UHorizontalBox>(
            UHorizontalBox::StaticClass(), TEXT("InventoryActionBar_Runtime"));
        PageStack->AddChild(InventoryActionBar);
    }
    BuildInventoryActionBar();

    if (InventoryModalLayer) {
        return;
    }
    UOverlay *PageOverlay = Cast<UOverlay>(WidgetTree->FindWidget(TEXT("PageOverlay")));
    if (!PageOverlay) {
        return;
    }

    InventoryModalLayer = WidgetTree->ConstructWidget<UBorder>(
        UBorder::StaticClass(), TEXT("InventoryModalLayer_Runtime"));
    InventoryModalLayer->SetBrushColor(
        FLinearColor(Style.Surface.R, Style.Surface.G, Style.Surface.B, 0.97f));
    InventoryModalLayer->SetPadding(FMargin(Style.SpaceL));
    InventoryModalLayer->SetVisibility(ESlateVisibility::Collapsed);

    USizeBox *ModalWidth = WidgetTree->ConstructWidget<USizeBox>();
    ModalWidth->SetWidthOverride(InventoryModalWidth);
    InventoryModalLayer->AddChild(ModalWidth);

    UVerticalBox *Column = WidgetTree->ConstructWidget<UVerticalBox>();
    ModalWidth->AddChild(Column);

    InventoryModalTitle = FMythicUIStyle::MakeText(this, EMythicTextRole::Heading);
    Column->AddChild(InventoryModalTitle);
    InventoryModalBody = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
    if (UVerticalBoxSlot *BodySlot = Cast<UVerticalBoxSlot>(Column->AddChild(InventoryModalBody))) {
        BodySlot->SetPadding(FMargin(0.0f, Style.SpaceS, 0.0f, Style.SpaceM));
    }
    InventoryModalOptions = WidgetTree->ConstructWidget<UVerticalBox>();
    Column->AddChild(InventoryModalOptions);

    if (UOverlaySlot *ModalSlot = Cast<UOverlaySlot>(PageOverlay->AddChildToOverlay(InventoryModalLayer))) {
        ModalSlot->SetHorizontalAlignment(HAlign_Right);
        ModalSlot->SetVerticalAlignment(VAlign_Center);
        ModalSlot->SetPadding(FMargin(Style.SpaceL));
    }
}

UMythicBoundActionButton *UMythicCharacterPageWidget::CreateInventoryActionButton(
    TSubclassOf<UCommonButtonStyle> StyleClass) {
    if (!InventoryActionBar || !WidgetTree) {
        return nullptr;
    }
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    UClass *ButtonClass = Style.ActionButtonClass.IsNull()
        ? nullptr
        : Style.ActionButtonClass.LoadSynchronous();
    if (!ButtonClass || !ButtonClass->IsChildOf(UMythicBoundActionButton::StaticClass())) {
        UE_LOG(Myth, Error, TEXT("Character inventory requires an interactive Mythic action-button class."));
        return nullptr;
    }

    UMythicBoundActionButton *Button = WidgetTree->ConstructWidget<UMythicBoundActionButton>(ButtonClass);
    if (StyleClass) {
        Button->SetStyle(StyleClass);
    }
    Button->SetMinDimensions(FMath::RoundToInt(Style.ActionButtonMinWidth),
                             FMath::RoundToInt(Style.ActionButtonMinHeight));
    Button->SetIsSelectable(true);
    Button->SetIsInteractableWhenSelected(true);
    Button->SetShouldSelectUponReceivingFocus(true);
    Button->bNavigateToNextWidgetOnDisable = true;
    if (UHorizontalBoxSlot *ButtonSlot = Cast<UHorizontalBoxSlot>(InventoryActionBar->AddChild(Button))) {
        ButtonSlot->SetVerticalAlignment(VAlign_Center);
        ButtonSlot->SetPadding(FMargin(InventoryActionBar->GetChildrenCount() > 1 ? Style.ActionButtonGap : 0.0f,
                                       0.0f, 0.0f, 0.0f));
    }
    Button->SetActionBarPromptOnly(false);
    return Button;
}

void UMythicCharacterPageWidget::BuildInventoryActionBar() {
    if (!InventoryActionBar || PrimaryActionButton) {
        return;
    }
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    PrimaryActionButton = CreateInventoryActionButton(Style.PrimaryActionButtonStyle.LoadSynchronous());
    MoveActionButton = CreateInventoryActionButton(Style.SecondaryActionButtonStyle.LoadSynchronous());
    JunkActionButton = CreateInventoryActionButton(Style.SecondaryActionButtonStyle.LoadSynchronous());
    DropActionButton = CreateInventoryActionButton(Style.SecondaryActionButtonStyle.LoadSynchronous());
    TargetActionButton = CreateInventoryActionButton(Style.SecondaryActionButtonStyle.LoadSynchronous());
    SortActionButton = CreateInventoryActionButton(Style.QuietActionButtonStyle.LoadSynchronous());
    CustomizeButton = CreateInventoryActionButton(Style.QuietActionButtonStyle.LoadSynchronous());
    if (CustomizeButton) {
        CustomizeButton->SetActionBarPromptOnly(false);
        CustomizeButton->SetLabelOverride(NSLOCTEXT("Appearance","Customize","Customize"));
        CustomizeButton->OnClicked().AddUObject(this,&ThisClass::OpenAppearance);
    }

    if (DropActionButton) {
        DropActionButton->SetLabelOverride(NSLOCTEXT("MythicInventory", "Drop", "Drop"));
    }
}

void UMythicCharacterPageWidget::BindInventoryInputs() {
    ReleaseInventoryInputs();

    const auto Bind = [this](const TSoftObjectPtr<UInputAction> &ActionPtr, FName FunctionName,
                       FInputActionBindingHandle &OutHandle, UMythicBoundActionButton *Button = nullptr) {
        UInputAction *Action = ActionPtr.LoadSynchronous();
        if (!Action) {
            return;
        }
        FInputActionExecutedDelegate Callback;
        Callback.BindUFunction(this, FunctionName);
        RegisterInputActionBinding(Action, IE_Pressed, Callback, false, OutHandle);
        if (Button && OutHandle.Handle.IsValid()) {
            Button->SetRepresentedAction(OutHandle.Handle);
            Button->SetGlyphEnhancedAction(Action);
        }
    };
    Bind(InventoryPrimaryInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandlePrimaryInventoryAction), PrimaryBinding, PrimaryActionButton);
    Bind(InventoryActionsInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleUnequipFocusedRuneSocket), RuneUnequipBinding);
    Bind(InventoryJunkInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleToggleInventoryJunk), JunkBinding, JunkActionButton);
    Bind(InventoryMoveInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleMoveInventoryAction), MoveBinding, MoveActionButton);
    Bind(InventoryDropInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleDropInventoryAction), DropBinding, DropActionButton);
    Bind(InventoryCompareInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleCycleInventoryTarget), CompareBinding, TargetActionButton);
    Bind(InventoryPreviousCategoryInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandlePreviousInventoryCategory), PreviousCategoryBinding);
    Bind(InventoryNextCategoryInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleNextInventoryCategory), NextCategoryBinding);
    Bind(InventorySortInputAction,
         GET_FUNCTION_NAME_CHECKED(UMythicCharacterPageWidget, HandleSortInventoryAction), SortBinding, SortActionButton);
}

void UMythicCharacterPageWidget::ReleaseInventoryInputs() {
    FInputActionBindingHandle *const Handles[] = {
        &PrimaryBinding, &RuneUnequipBinding, &JunkBinding, &MoveBinding, &DropBinding,
        &CompareBinding, &PreviousCategoryBinding, &NextCategoryBinding, &SortBinding
    };
    for (FInputActionBindingHandle *Handle : Handles) {
        if (Handle->Handle.IsValid()) {
            UnregisterInputBinding(*Handle);
        }
        *Handle = FInputActionBindingHandle();
    }
}

void UMythicCharacterPageWidget::BindInventoryEvents() {
    if (UMythicInventoryComponent *Inventory = GetInventoryComponent()) {
        Inventory->OnSlotUpdated.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleInventorySlotUpdated);
    }
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->OnFeedback.AddUniqueDynamic(
            this, &ThisClass::HandleInventoryInteractionFeedback);
        Coordinator->OnCompleted.AddUniqueDynamic(
            this, &ThisClass::HandleInventoryActionReceipt);
        Coordinator->OnPendingChanged.AddUniqueDynamic(
            this, &ThisClass::HandleInventoryPendingChanged);
    }
}

void UMythicCharacterPageWidget::ReleaseInventoryEvents() {
    if (UMythicInventoryComponent *Inventory = GetInventoryComponent()) {
        Inventory->OnSlotUpdated.RemoveDynamic(this, &UMythicCharacterPageWidget::HandleInventorySlotUpdated);
    }
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->OnFeedback.RemoveDynamic(
            this, &ThisClass::HandleInventoryInteractionFeedback);
        Coordinator->OnCompleted.RemoveDynamic(
            this, &ThisClass::HandleInventoryActionReceipt);
        Coordinator->OnPendingChanged.RemoveDynamic(
            this, &ThisClass::HandleInventoryPendingChanged);
    }
}

void UMythicCharacterPageWidget::HandlePreviousInventoryCategory() {
    if (InventoryPageState == EInventoryPageState::Quantity && QuantityMaximum > 1) {
        ExecuteInventoryUICommand(EMythicInventoryUICommand::QuantityDecreaseLarge);
    }
    else if (InventoryPageState == EInventoryPageState::Browsing) {
        CycleBagCategoryBack();
    }
}

void UMythicCharacterPageWidget::HandleNextInventoryCategory() {
    if (InventoryPageState == EInventoryPageState::Quantity && QuantityMaximum > 1) {
        ExecuteInventoryUICommand(EMythicInventoryUICommand::QuantityIncreaseLarge);
    }
    else if (InventoryPageState == EInventoryPageState::Browsing) {
        CycleBagCategoryForward();
    }
}

void UMythicCharacterPageWidget::NativeOnDeactivated() {
    if (FSlateApplication::IsInitialized()) FSlateApplication::Get().OnFocusChanging().Remove(DetailsFocusHandle);
    DetailsFocusHandle.Reset();
    if (AppearanceEditor) AppearanceEditor->ForceClose();
    UnbindSkills();
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->SetCharacterInventoryPageActive(false);
    }
    CloseInventoryModal(false);
    ResetInventoryInteractionState();
    ReleaseInventoryInputs();
    ReleaseInventoryEvents();
    UnbindSlotSelection();
    ReturnInventory();
    UnbindProgression();
    UnbindRunes();
    Super::NativeOnDeactivated();
}

void UMythicCharacterPageWidget::NativeDestruct() {
    if (FSlateApplication::IsInitialized()) FSlateApplication::Get().OnFocusChanging().Remove(DetailsFocusHandle);
    DetailsFocusHandle.Reset();
    if (AppearanceEditor) AppearanceEditor->ForceClose();
    UnbindSkills();
    if (UMythicInventoryInteractionCoordinator *Coordinator = GetInventoryInteractionCoordinator()) {
        Coordinator->SetCharacterInventoryPageActive(false);
    }
    CloseInventoryModal(false);
    ResetInventoryInteractionState();
    ReleaseInventoryInputs();
    ReleaseInventoryEvents();
    UnbindSlotSelection();
    ReturnInventory();
    UnbindProgression();
    UnbindRunes();
    Super::NativeDestruct();
}

void UMythicCharacterPageWidget::ResetInventoryInteractionState() {
    InventoryPageState = EInventoryPageState::Browsing;
    QuantityValue = 1;
    QuantityMaximum = 1;
    ActiveTargetSlotIndex = INDEX_NONE;
    bSelectionRestoreScheduled = false;
    bSelectionRestoreFocus = false;
    HoveredItemGuid.Invalidate();
    DisplayedDetailsSlot.Reset();
    HoveredDetailsSlot.Reset(); NavigatedDetailsSlot.Reset(); bDetailsFromNavigation = false;
    ++DetailsPositionSerial;
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
}

void UMythicCharacterPageWidget::CollectSlotLists(UUserWidget *Root, TArray<UListViewBase *> &Out) {
    if (!Root || !Root->WidgetTree) {
        return;
    }

    Root->WidgetTree->ForEachWidget([&Out](UWidget *Widget) {
        if (UListViewBase *List = Cast<UListViewBase>(Widget)) {
            Out.AddUnique(List);
        }
        else if (UUserWidget *Nested = Cast<UUserWidget>(Widget)) {
            CollectSlotLists(Nested, Out);
        }
    });
}

void UMythicCharacterPageWidget::BindSlotSelection() {
    if (!DetailsCard) {
        return;
    }

    UUserWidget *Inventory = Cast<UUserWidget>(BorrowedInventory.Get());
    if (!Inventory) {
        return;
    }

    TArray<UListViewBase *> Lists;
    CollectSlotLists(Inventory, Lists);

    for (UListViewBase *List : Lists) {
        if (!List || BoundSlotLists.Contains(List)) {
            continue;
        }
        // Bind before MVVM's delayed SetListItems runs. Category-list events are harmless because every handler
        // is type-gated to UItemSlotVM, and ClearOtherListSelections preserves non-item selections.
        if (ITypedUMGListView<UObject *> *Typed = AsTypedList(List)) {
            Typed->OnItemSelectionChanged().AddUObject(this, &UMythicCharacterPageWidget::HandleSlotSelectionChanged);
            Typed->OnItemClicked().AddUObject(this, &UMythicCharacterPageWidget::HandleSlotClicked);
            Typed->OnItemIsHoveredChanged().AddUObject(this, &UMythicCharacterPageWidget::HandleSlotHoverChanged);
            BoundSlotLists.Add(List);
        }
    }
}

void UMythicCharacterPageWidget::SelectFirstOccupiedSlot() {
    /**
     * Open on something rather than on a hole.
     *
     * The page used to activate with no selection, so the detail column - the widest thing on screen - was
     * an empty rectangle around one line of italic hint text every single time the page was opened. The
     * placeholder is for a genuinely empty bag, not for the normal case.
     */
    for (const TWeakObjectPtr<UListViewBase> &Weak : BoundSlotLists) {
        // UTileView derives from UListView, so one cast covers both kinds of grid on this page.
        UListView *List = Cast<UListView>(Weak.Get());
        if (!List) {
            continue;
        }
        for (UObject *Item : List->GetListItems()) {
            const UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
            if (SlotVM && SlotVM->TryGetItemInstance()) {
                List->SetSelectedItem(Item);
                return;
            }
        }
    }

    ShowDetailsFor(nullptr);
}

ITypedUMGListView<UObject *> *UMythicCharacterPageWidget::AsTypedList(UListViewBase *List) {
    if (UListView *LV = Cast<UListView>(List)) {
        return LV;
    }
    if (UTileView *TV = Cast<UTileView>(List)) {
        return TV;
    }
    if (UTreeView *TrV = Cast<UTreeView>(List)) {
        return TrV;
    }
    return nullptr;
}

void UMythicCharacterPageWidget::UnbindSlotSelection() {
    for (const TWeakObjectPtr<UListViewBase> &Weak : BoundSlotLists) {
        if (ITypedUMGListView<UObject *> *Typed = AsTypedList(Weak.Get())) {
            Typed->OnItemSelectionChanged().RemoveAll(this);
            Typed->OnItemClicked().RemoveAll(this);
            Typed->OnItemIsHoveredChanged().RemoveAll(this);
        }
    }
    BoundSlotLists.Reset();
    SelectedList.Reset();
    HoveredItemGuid.Invalidate();
    DisplayedDetailsSlot.Reset();
    HoveredDetailsSlot.Reset(); NavigatedDetailsSlot.Reset(); bDetailsFromNavigation = false;
    ++DetailsPositionSerial;
    ShowDetailsFor(nullptr);
}

void UMythicCharacterPageWidget::HandleSlotSelectionChanged(UObject *Item) {
    UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
    if (bSynchronizingSelection) {
        return;
    }
    if (!SlotVM) { if (bDetailsFromNavigation) ShowDetailsFor(nullptr); return; }
    LastOpenedSocket = INDEX_NONE;

    UListViewBase *SourceList = FindListSelecting(Item);
    if (!SourceList) {
        SourceList = FindListContaining(Item);
    }
    // Quantity and sort are modal transactions over the item or group captured when they opened.
    // Ignore focus leakage into the borrowed inventory so mouse and controller navigation cannot silently
    // retarget a destructive command while its original labels and confirmation affordance remain visible.
    if (InventoryPageState == EInventoryPageState::Quantity
        || InventoryPageState == EInventoryPageState::Sort) {
        return;
    }
    if (InventoryPageState == EInventoryPageState::MoveTarget) {
        FText RejectionReason;
        if (!CanMoveSelectionToSlot(SlotVM->GetAbsoluteIndex(), &RejectionReason)) {
            ActiveTargetSlotIndex = INDEX_NONE;
            SetFeedback(RejectionReason, true);
        }
        else {
            ActiveTargetSlotIndex = SlotVM->GetAbsoluteIndex();
            SetFeedback(FText::Format(
                NSLOCTEXT("MythicInventory", "MoveTargetSelected", "Move to {0} — press Move Here to confirm"),
                GetSlotDisplayName(ActiveTargetSlotIndex)));
        }
        RefreshInventoryActionBar();
        return;
    }

    if (UMythicItemInstance *ItemInstance = SlotVM->TryGetItemInstance()) {
        SetSelectedSlot(SlotVM, SourceList);
    } else if (bDetailsFromNavigation) ShowDetailsFor(nullptr);
}

void UMythicCharacterPageWidget::HandleSlotClicked(UObject *Item) {
    UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
    if (!SlotVM || bSynchronizingSelection) {
        return;
    }

    if (InventoryPageState == EInventoryPageState::MoveTarget) {
        HandleSlotSelectionChanged(Item);
        return;
    }
    UMythicItemInstance *ItemInstance = SlotVM->TryGetItemInstance();
    if (InventoryPageState != EInventoryPageState::Browsing || !ItemInstance) {
        return;
    }

    // Clicking pins the exact physical item even when a particular list's selection mode is disabled or the
    // item was already selected. Hover remains a preview only; all inventory actions continue to use this pin.
    HoveredDetailsSlot = SlotVM;
    HoveredItemGuid = ItemInstance->GetItemInstanceGuid();
    SetSelectedSlot(SlotVM, FindListContaining(Item));
}

void UMythicCharacterPageWidget::HandleSlotHoverChanged(UObject *Item, const bool bIsHovered) {
    // CommonUI moves its virtual cursor with gamepad focus; those hover events do not own previews.
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad) return;
    UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item);
    if (!SlotVM) {
        return;
    }
    // A leave still belongs to the row when its physical item has been removed or replaced.
    if (!bIsHovered) {
        if (HoveredDetailsSlot.Get() != SlotVM) return;
        HoveredDetailsSlot.Reset();
        HoveredItemGuid.Invalidate();
        if (UWorld *World = GetWorld()) {
            // Allow the same pointer event to enter the card's socket controls before dismissing it.
            World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
                [this]() { RefreshPointerDetails(); }));
        } else RefreshPointerDetails();
        return;
    }
    if (InventoryPageState != EInventoryPageState::Browsing) return;
    bDetailsFromNavigation = false;
    NavigatedDetailsSlot.Reset();
    HoveredDetailsSlot = SlotVM;
    UMythicItemInstance *ItemInstance = SlotVM->TryGetItemInstance();
    HoveredItemGuid = ItemInstance ? ItemInstance->GetItemInstanceGuid() : FGuid();
    if (HoveredItemGuid.IsValid()) {
        SetSelectedSlot(SlotVM, FindListContaining(Item));
    } else ShowDetailsFor(nullptr);
}

bool UMythicCharacterPageWidget::IsPointerOverDetails() const {
    return DetailsSurface && DetailsSurface->IsVisible() && FSlateApplication::IsInitialized()
        && DetailsSurface->GetCachedGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

void UMythicCharacterPageWidget::RefreshPointerDetails() {
    if (InventoryPageState != EInventoryPageState::Browsing || bDetailsFromNavigation) return;
    if (!HoveredDetailsSlot.IsValid() && !IsPointerOverDetails()) ShowDetailsFor(nullptr);
}

FReply UMythicCharacterPageWidget::NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) {
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if ((!Input || Input->GetCurrentInputType() != ECommonInputType::Gamepad) && !Event.GetCursorDelta().IsNearlyZero()) {
        bDetailsFromNavigation = false;
        NavigatedDetailsSlot.Reset();
        RefreshPointerDetails();
    }
    return Super::NativeOnMouseMove(Geometry, Event);
}

void UMythicCharacterPageWidget::NativeOnMouseLeave(const FPointerEvent &Event) {
    Super::NativeOnMouseLeave(Event);
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad) return;
    HoveredDetailsSlot.Reset(); HoveredItemGuid.Invalidate(); bDetailsFromNavigation = false;
    NavigatedDetailsSlot.Reset();
    RefreshPointerDetails();
}

void UMythicCharacterPageWidget::HandleOwnerFocusChanging(const FFocusEvent &Event,
    const FWeakWidgetPath &PreviousPath, const TSharedPtr<SWidget> &PreviousWidget,
    const FWidgetPath &NewPath, const TSharedPtr<SWidget> &NewWidget) {
    const bool bMoving = InventoryPageState == EInventoryPageState::MoveTarget;
    if (!IsActivated() || bSynchronizingSelection
        || (!bMoving && InventoryPageState != EInventoryPageState::Browsing)) return;
    const auto* LocalPlayer = GetOwningLocalPlayer();
    const auto User = LocalPlayer ? LocalPlayer->GetSlateUser() : nullptr;
    if (!User || User->GetUserIndex() != Event.GetUser()) return;
    const auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    const bool bNavigation = Event.GetCause() == EFocusCause::Navigation
        || (Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad);
    for (const auto& WeakList : BoundSlotLists) if (auto* List = Cast<UListView>(WeakList.Get())) {
        for (auto* Entry : List->GetDisplayedEntryWidgets()) {
            // Authored Blueprint entries implement the interface without a native interface pointer.
            auto* FocusedSlotVM = Entry ? Cast<UItemSlotVM>(UUserObjectListEntryLibrary::GetListItemObject(Entry)) : nullptr;
            const auto Slate = Entry ? Entry->GetCachedWidget() : nullptr;
            if (!FocusedSlotVM || !Slate || (Slate != NewWidget && !NewPath.ContainsWidget(Slate.Get()))) continue;
            if (bMoving) {
                if (bNavigation) {
                    HandleSlotSelectionChanged(FocusedSlotVM);
                }
                return;
            }
            if (bNavigation) {
                HoveredDetailsSlot.Reset(); HoveredItemGuid.Invalidate(); bDetailsFromNavigation = true;
                NavigatedDetailsSlot = FocusedSlotVM;
                if (FocusedSlotVM->TryGetItemInstance()) {
                    SetSelectedSlot(FocusedSlotVM, List);
                } else {
                    ShowDetailsFor(nullptr);
                    RefreshInventoryActionBar();
                }
            }
            return;
        }
    }
    if (bMoving) return;
    const auto Card = DetailsSurface ? DetailsSurface->GetCachedWidget() : nullptr;
    if (Card && NewPath.ContainsWidget(Card.Get())) return;
    bDetailsFromNavigation = false;
    NavigatedDetailsSlot.Reset();
    RefreshPointerDetails();
}

UListViewBase *UMythicCharacterPageWidget::FindListSelecting(UObject *Item) const {
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        if (UListView *List = Cast<UListView>(WeakList.Get())) {
            if (List->GetSelectedItem() == Item) {
                return List;
            }
        }
    }
    return nullptr;
}

UListViewBase *UMythicCharacterPageWidget::FindListContaining(UObject *Item) const {
    if (!Item) {
        return nullptr;
    }
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        if (UListView *List = Cast<UListView>(WeakList.Get());
            List && List->GetListItems().Contains(Item)) {
            return List;
        }
    }
    return nullptr;
}

UUserWidget *UMythicCharacterPageWidget::FindEntryWidgetForItem(UObject *Item) const {
    if (!Item) {
        return nullptr;
    }
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        if (UListView *List = Cast<UListView>(WeakList.Get()); List) {
            if (UUserWidget *Entry = List->GetEntryWidgetFromItem(Item)) {
                return Entry;
            }
        }
    }
    return nullptr;
}

void UMythicCharacterPageWidget::ClearOtherListSelections(UListViewBase *Except) {
    TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        UListView *List = Cast<UListView>(WeakList.Get());
        if (List && List != Except && Cast<UItemSlotVM>(List->GetSelectedItem())) {
            List->ClearSelection();
        }
    }
}

void UMythicCharacterPageWidget::SetSelectedSlot(UItemSlotVM *SlotVM, UListViewBase *SourceList) {
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Item || !Item->GetItemInstanceGuid().IsValid()) {
        return;
    }
    BindBagViewModel(SlotVM->GetParentInventoryVM());
    BindInventoryEvents();
    ClearOtherListSelections(SourceList);
    if (UListView *List = Cast<UListView>(SourceList);
        List && List->GetSelectedItem() != SlotVM) {
        TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
        List->SetSelectedItem(SlotVM);
    }
    SelectedList = SourceList;
    SelectedItemGuid = Item->GetItemInstanceGuid();
    LastSelectedSlotIndex = SlotVM->GetAbsoluteIndex();
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    ActiveTargetSlotIndex = INDEX_NONE;
    ResolveActiveEquipmentTarget();
    ShowDetailsFor(SlotVM);
    if (UInventoryVM *VM = BoundInventoryVM.Get()) {
        if (VM->SelectionVM) {
            VM->SelectionVM->SetSelectedSlotVM(SlotVM);
        }
    }
    SetFeedback(FText::GetEmpty());
    RefreshInventoryActionBar();
}

UItemSlotVM *UMythicCharacterPageWidget::GetSelectedSlot() const {
    UInventoryVM *VM = BoundInventoryVM.Get();
    if (!VM) {
        return nullptr;
    }
    const FGuid Guid = ActionSourceGuid.IsValid() ? ActionSourceGuid : SelectedItemGuid;
    return VM->FindSlotByItemGuid(Guid);
}

UItemSlotVM *UMythicCharacterPageWidget::GetBrowsingActionSlot() const {
    return bDetailsFromNavigation ? NavigatedDetailsSlot.Get() : GetSelectedSlot();
}

UItemSlotVM *UMythicCharacterPageWidget::SelectInventoryShortcutSlot() {
    if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing || IsMutationPending()
        || (AbilityPicker && AbilityPicker->IsOnLayer()) || (RunePicker && RunePicker->IsActivated())
        || (AppearanceEditor && AppearanceEditor->IsOnLayer())) {
        return nullptr;
    }
    UItemSlotVM *SlotVM = GetBrowsingActionSlot();
    if (!SlotVM || !SlotVM->TryGetItemInstance()) {
        return nullptr;
    }
    if (SlotVM != GetSelectedSlot()) {
        SetSelectedSlot(SlotVM, FindListContaining(SlotVM));
    }
    return SlotVM;
}

UMythicInventoryComponent *UMythicCharacterPageWidget::GetInventoryComponent() const {
    return BoundInventoryVM.IsValid() ? BoundInventoryVM->GetOwningInventoryComponent() : nullptr;
}

void UMythicCharacterPageWidget::ScheduleRestoreSelection(bool bRestoreFocus) {
    bSelectionRestoreFocus |= bRestoreFocus;
    if (bSelectionRestoreScheduled || !GetWorld()) {
        return;
    }
    bSelectionRestoreScheduled = true;
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]() {
        bSelectionRestoreScheduled = false;
        const bool bFocus = bSelectionRestoreFocus;
        bSelectionRestoreFocus = false;
        RestoreSelectionByGuid(bFocus);
    }));
}

void UMythicCharacterPageWidget::RestoreSelectionByGuid(bool bRestoreFocus) {
    // A modal owns focus until it closes. Its close path schedules the canonical source restoration.
    if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing) {
        return;
    }
    UInventoryVM *VM = BoundInventoryVM.Get();
    if (!VM) {
        return;
    }

    UItemSlotVM *SlotToSelect = VM->FindSlotByItemGuid(SelectedItemGuid);
    if (!SlotToSelect) {
        int32 BestDistance = MAX_int32;
        for (UItemSlotVM *Candidate : VM->AbsoluteIndexToSlotVM) {
            if (!Candidate || !Candidate->TryGetItemInstance()) {
                continue;
            }
            const int32 Distance = LastSelectedSlotIndex == INDEX_NONE
                ? Candidate->GetAbsoluteIndex()
                : FMath::Abs(Candidate->GetAbsoluteIndex() - LastSelectedSlotIndex);
            if (Distance < BestDistance) {
                BestDistance = Distance;
                SlotToSelect = Candidate;
            }
        }
    }
    if (!SlotToSelect) {
        SelectedItemGuid.Invalidate();
        LastSelectedSlotIndex = INDEX_NONE;
        ShowDetailsFor(nullptr);
        RefreshInventoryActionBar();
        return;
    }

    for (const TWeakObjectPtr<UListViewBase> &WeakList : BoundSlotLists) {
        UListView *List = Cast<UListView>(WeakList.Get());
        if (List && List->GetListItems().Contains(SlotToSelect)) {
            TGuardValue<bool> SelectionGuard(bSynchronizingSelection, true);
            ClearOtherListSelections(List);
            List->SetSelectedItem(SlotToSelect);
            if (bRestoreFocus) if (ITypedUMGListView<UObject *> *Typed = AsTypedList(List)) {
                Typed->RequestNavigateToItem(SlotToSelect);
            }
            SelectedList = List;
            SelectedItemGuid = SlotToSelect->TryGetItemInstance()->GetItemInstanceGuid();
            LastSelectedSlotIndex = SlotToSelect->GetAbsoluteIndex();
            ResolveActiveEquipmentTarget();
            ShowDetailsFor(SlotToSelect);
            RefreshInventoryActionBar();
            if (UWorld *World = GetWorld(); World && bRestoreFocus) {
                TWeakObjectPtr<UListView> WeakResolvedList = List;
                TWeakObjectPtr<UItemSlotVM> WeakSlot = SlotToSelect;
                World->GetTimerManager().SetTimerForNextTick(
                    FTimerDelegate::CreateWeakLambda(this, [this, WeakResolvedList, WeakSlot]() {
                        if (!IsActivated() || InventoryPageState != EInventoryPageState::Browsing) return;
                        if (UListView *ResolvedList = WeakResolvedList.Get()) {
                            if (UUserWidget *Entry = ResolvedList->GetEntryWidgetFromItem(WeakSlot.Get())) {
                                Entry->SetFocus();
                            }
                        }
                    }));
            }
            return;
        }
    }
}

bool UMythicCharacterPageWidget::BuildSourceLocator(FMythicInventorySourceLocator &OutSource) const {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Inventory || !Item || !Item->GetItemInstanceGuid().IsValid() || Item->GetStacks() < 1) {
        return false;
    }
    OutSource.Inventory = Inventory;
    OutSource.SlotIndex = SlotVM->GetAbsoluteIndex();
    OutSource.ExpectedItemGuid = Item->GetItemInstanceGuid();
    OutSource.ExpectedQuantity = Item->GetStacks();
    return OutSource.IsStructurallyValid();
}

bool UMythicCharacterPageWidget::BuildTargetLocator(
    int32 SlotIndex, FMythicInventoryTargetLocator &OutTarget) const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!Inventory) {
        return false;
    }
    FMythicInventorySlotEntry Entry;
    if (!Inventory->GetSlotEntry(SlotIndex, Entry)) {
        return false;
    }
    OutTarget.Inventory = Inventory;
    OutTarget.SlotIndex = SlotIndex;
    OutTarget.bExpectEmpty = Entry.SlottedItemInstance == nullptr;
    if (Entry.SlottedItemInstance) {
        OutTarget.ExpectedOccupantGuid = Entry.SlottedItemInstance->GetItemInstanceGuid();
        OutTarget.ExpectedOccupantQuantity = Entry.SlottedItemInstance->GetStacks();
    }
    else {
        OutTarget.ExpectedOccupantGuid.Invalidate();
        OutTarget.ExpectedOccupantQuantity = 0;
    }
    return OutTarget.IsStructurallyValid();
}

bool UMythicCharacterPageWidget::CanMoveSelectionToSlot(
    const int32 TargetSlotIndex,
    FText *OutReason) const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    FMythicInventorySourceLocator Source;
    FMythicInventoryTargetLocator Target;
    EMythicInventoryActionResult Result = EMythicInventoryActionResult::InvalidRequest;
    if (Inventory && BuildSourceLocator(Source) && BuildTargetLocator(TargetSlotIndex, Target)) {
        Result = Inventory->ValidatePlayerMoveItem(Source, Target);
    }
    if (Result == EMythicInventoryActionResult::Succeeded) {
        return true;
    }
    if (OutReason) {
        *OutReason = UMythicInventoryInteractionCoordinator::DescribeResult(Result);
    }
    return false;
}

FText UMythicCharacterPageWidget::GetSlotDisplayName(int32 SlotIndex) const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!Inventory) {
        return NSLOCTEXT("MythicInventory", "UnknownSlot", "Unknown Slot");
    }
    FMythicInventorySlotEntry Entry;
    if (!Inventory->GetSlotEntry(SlotIndex, Entry) || !Entry.SlotDefinition) {
        return FText::Format(NSLOCTEXT("MythicInventory", "SlotNumber", "Slot {0}"),
                             FText::AsNumber(SlotIndex + 1));
    }

    int32 TotalMatching = 0;
    int32 Ordinal = 0;
    for (int32 Index = 0; Index < Inventory->GetAllSlots().Num(); ++Index) {
        const FMythicInventorySlotEntry &Candidate = Inventory->GetAllSlots()[Index];
        if (Candidate.SlotDefinition == Entry.SlotDefinition) {
            ++TotalMatching;
            if (Index <= SlotIndex) {
                ++Ordinal;
            }
        }
    }
    const FText BaseName = Entry.SlotDefinition->DisplayName.IsEmpty()
        ? FText::FromString(Entry.GroupTag.ToString())
        : Entry.SlotDefinition->DisplayName;
    return TotalMatching > 1
        ? FText::Format(NSLOCTEXT("MythicInventory", "RepeatedSlotName", "{0} {1}"),
                        BaseName, FText::AsNumber(Ordinal))
        : BaseName;
}

TArray<UMythicCharacterPageWidget::FEquipmentTarget>
UMythicCharacterPageWidget::BuildEquipmentTargets(UItemSlotVM *SourceSlotOverride) const {
    TArray<FEquipmentTarget> Targets;
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UItemSlotVM *SourceSlot = SourceSlotOverride ? SourceSlotOverride : GetSelectedSlot();
    UMythicItemInstance *Item = SourceSlot ? SourceSlot->TryGetItemInstance() : nullptr;
    if (!Inventory || !Item || !Item->GetItemDefinition()
        || !Inventory->GetAllSlots().IsValidIndex(SourceSlot->GetAbsoluteIndex())
        || !Item->GetItemDefinition()->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT)) {
        return Targets;
    }
    const FGameplayTag ItemFamily = Item->GetItemDefinition()->ItemType;
    const FEquipmentTargetKey *StickyKey = StickyEquipmentTargetKeys.Find(ItemFamily);
    const FMythicInventorySlotEntry &SourceEntry =
        Inventory->GetAllSlots()[SourceSlot->GetAbsoluteIndex()];
    if (!SourceEntry.bCanPlayerTake) {
        return Targets;
    }

    for (int32 Index = 0; Index < Inventory->GetAllSlots().Num(); ++Index) {
        const FMythicInventorySlotEntry &Entry = Inventory->GetAllSlots()[Index];
        if (!Entry.IsGearSlot() || Index == SourceSlot->GetAbsoluteIndex()
            || !Entry.bCanPlayerPut
            || !Inventory->CanSlotAcceptItem(Index, Item, true, Item)) {
            continue;
        }

        // Occupied targets are valid only when the exact incumbent can be returned to the source slot.
        // This mirrors the transactional server swap check, preventing a comparison/equip promise that authority
        // must later reject because a helmet cannot be swapped into a weapon slot (or into protected storage).
        if (Entry.SlottedItemInstance
            && (!Entry.bCanPlayerTake
                || !SourceEntry.bCanPlayerPut
                || !Inventory->CanSlotAcceptItem(
                    SourceSlot->GetAbsoluteIndex(), Entry.SlottedItemInstance, true,
                    Entry.SlottedItemInstance))) {
            continue;
        }
        FEquipmentTarget Target;
        Target.Key = BuildEquipmentTargetKey(Index);
        Target.SlotIndex = Index;
        if (Inventory->InventoryProfile) {
            if (const FInventorySlotGroup *Group =
                    Inventory->InventoryProfile->SlotGroups.Find(Entry.GroupTag)) {
                Target.GroupDisplayOrder = Group->DisplayOrder;
            }
        }
        Target.DisplayName = GetSlotDisplayName(Index);
        Target.bExpectEmpty = Entry.SlottedItemInstance == nullptr;
        if (Entry.SlottedItemInstance) {
            Target.OccupantGuid = Entry.SlottedItemInstance->GetItemInstanceGuid();
            Target.OccupantQuantity = Entry.SlottedItemInstance->GetStacks();
        }
        Targets.Add(MoveTemp(Target));
    }
    Targets.Sort([StickyKey](const FEquipmentTarget &A, const FEquipmentTarget &B) {
        const bool bASticky = StickyKey && A.Key == *StickyKey;
        const bool bBSticky = StickyKey && B.Key == *StickyKey;
        if (bASticky != bBSticky) {
            return bASticky;
        }
        if (A.bExpectEmpty != B.bExpectEmpty) {
            return A.bExpectEmpty;
        }
        if (A.GroupDisplayOrder != B.GroupDisplayOrder) {
            return A.GroupDisplayOrder < B.GroupDisplayOrder;
        }
        const FString AGroup = A.Key.GroupTag.ToString();
        const FString BGroup = B.Key.GroupTag.ToString();
        if (AGroup != BGroup) {
            return AGroup < BGroup;
        }
        if (A.Key.EntryIndex != B.Key.EntryIndex) {
            return A.Key.EntryIndex < B.Key.EntryIndex;
        }
        const FString ADefinition = A.Key.SlotDefinitionId.ToString();
        const FString BDefinition = B.Key.SlotDefinitionId.ToString();
        if (ADefinition != BDefinition) {
            return ADefinition < BDefinition;
        }
        if (A.Key.RepetitionOrdinal != B.Key.RepetitionOrdinal) {
            return A.Key.RepetitionOrdinal < B.Key.RepetitionOrdinal;
        }
        return A.SlotIndex < B.SlotIndex;
    });
    return Targets;
}

UMythicCharacterPageWidget::FEquipmentTargetKey
UMythicCharacterPageWidget::BuildEquipmentTargetKey(const int32 SlotIndex) const {
    FEquipmentTargetKey Key;
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!Inventory || !Inventory->GetAllSlots().IsValidIndex(SlotIndex)) {
        return Key;
    }

    const FMythicInventorySlotEntry &Entry = Inventory->GetAllSlots()[SlotIndex];
    Key.GroupTag = Entry.GroupTag;
    Key.EntryIndex = Entry.EntryIndex;
    if (Entry.SlotDefinition) {
        Key.SlotDefinitionId = Entry.SlotDefinition->GetPrimaryAssetId();
    }
    for (int32 Index = 0; Index < SlotIndex; ++Index) {
        const FMythicInventorySlotEntry &Candidate = Inventory->GetAllSlots()[Index];
        if (Candidate.GroupTag == Entry.GroupTag
            && Candidate.EntryIndex == Entry.EntryIndex
            && Candidate.SlotDefinition == Entry.SlotDefinition) {
            ++Key.RepetitionOrdinal;
        }
    }
    return Key;
}

void UMythicCharacterPageWidget::ResolveActiveEquipmentTarget() {
    ActiveTargetSlotIndex = INDEX_NONE;
    UItemSlotVM *SlotVM = GetSelectedSlot();
    if (!SlotVM || SlotVM->GetIsEquipped()) {
        return;
    }
    const TArray<FEquipmentTarget> Targets = BuildEquipmentTargets();
    if (Targets.Num() > 0) {
        ActiveTargetSlotIndex = Targets[0].SlotIndex;
    }
}

void UMythicCharacterPageWidget::CycleActiveEquipmentTarget() {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Item || !Item->GetItemDefinition()) {
        return;
    }

    TArray<FEquipmentTarget> Targets = BuildEquipmentTargets();
    if (Targets.Num() < 2) {
        return;
    }
    // Cycle in canonical authored order, independent of the sticky-first presentation sort.
    Targets.Sort([](const FEquipmentTarget &A, const FEquipmentTarget &B) {
        if (A.bExpectEmpty != B.bExpectEmpty) {
            return A.bExpectEmpty;
        }
        if (A.GroupDisplayOrder != B.GroupDisplayOrder) {
            return A.GroupDisplayOrder < B.GroupDisplayOrder;
        }
        if (A.Key.GroupTag != B.Key.GroupTag) {
            return A.Key.GroupTag.ToString() < B.Key.GroupTag.ToString();
        }
        if (A.Key.EntryIndex != B.Key.EntryIndex) {
            return A.Key.EntryIndex < B.Key.EntryIndex;
        }
        const FString ADefinition = A.Key.SlotDefinitionId.ToString();
        const FString BDefinition = B.Key.SlotDefinitionId.ToString();
        if (ADefinition != BDefinition) {
            return ADefinition < BDefinition;
        }
        if (A.Key.RepetitionOrdinal != B.Key.RepetitionOrdinal) {
            return A.Key.RepetitionOrdinal < B.Key.RepetitionOrdinal;
        }
        return A.SlotIndex < B.SlotIndex;
    });
    int32 CurrentIndex = Targets.IndexOfByPredicate([this](const FEquipmentTarget &Target) {
        return Target.SlotIndex == ActiveTargetSlotIndex;
    });
    CurrentIndex = CurrentIndex == INDEX_NONE ? 0 : (CurrentIndex + 1) % Targets.Num();
    const FEquipmentTarget &Next = Targets[CurrentIndex];
    ActiveTargetSlotIndex = Next.SlotIndex;
    StickyEquipmentTargetKeys.Add(Item->GetItemDefinition()->ItemType, Next.Key);
    RefreshDetailsForSelection();
    RefreshInventoryActionBar();
}

int32 UMythicCharacterPageWidget::FindUnequipDestination() const {
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UItemSlotVM *SourceSlot = GetSelectedSlot();
    UMythicItemInstance *Item = SourceSlot ? SourceSlot->TryGetItemInstance() : nullptr;
    if (!Inventory || !SourceSlot || !Item
        || !Inventory->GetAllSlots().IsValidIndex(SourceSlot->GetAbsoluteIndex())) {
        return INDEX_NONE;
    }
    const FMythicInventorySlotEntry &SourceEntry =
        Inventory->GetAllSlots()[SourceSlot->GetAbsoluteIndex()];
    if (!SourceEntry.IsGearSlot() || !SourceEntry.bCanPlayerTake) {
        return INDEX_NONE;
    }

    TArray<int32> Candidates;
    for (int32 Index = 0; Index < Inventory->GetAllSlots().Num(); ++Index) {
        const FMythicInventorySlotEntry &Entry = Inventory->GetAllSlots()[Index];
        if (!Entry.IsGearSlot() && !Entry.SlottedItemInstance && Entry.bCanPlayerPut
            && Inventory->CanSlotAcceptItem(Index, Item, true, Item)) {
            Candidates.Add(Index);
        }
    }
    Candidates.Sort([Inventory](const int32 A, const int32 B) {
        const FMythicInventorySlotEntry &Left = Inventory->GetAllSlots()[A];
        const FMythicInventorySlotEntry &Right = Inventory->GetAllSlots()[B];
        const FInventorySlotGroup *LeftGroup = Inventory->InventoryProfile
            ? Inventory->InventoryProfile->SlotGroups.Find(Left.GroupTag) : nullptr;
        const FInventorySlotGroup *RightGroup = Inventory->InventoryProfile
            ? Inventory->InventoryProfile->SlotGroups.Find(Right.GroupTag) : nullptr;
        const int32 LeftOrder = LeftGroup ? LeftGroup->DisplayOrder : 0;
        const int32 RightOrder = RightGroup ? RightGroup->DisplayOrder : 0;
        if (LeftOrder != RightOrder) {
            return LeftOrder < RightOrder;
        }
        if (Left.GroupTag != Right.GroupTag) {
            return Left.GroupTag.ToString() < Right.GroupTag.ToString();
        }
        if (Left.EntryIndex != Right.EntryIndex) {
            return Left.EntryIndex < Right.EntryIndex;
        }
        return A < B;
    });
    return Candidates.IsEmpty() ? INDEX_NONE : Candidates[0];
}

UMythicInventoryInteractionCoordinator *
UMythicCharacterPageWidget::GetInventoryInteractionCoordinator() const {
    return GetOwningLocalPlayer()
        ? GetOwningLocalPlayer()->GetSubsystem<UMythicInventoryInteractionCoordinator>()
        : nullptr;
}

bool UMythicCharacterPageWidget::IsMutationPending() const {
    const UMythicInventoryInteractionCoordinator *Coordinator =
        GetInventoryInteractionCoordinator();
    return Coordinator && Coordinator->IsMutationPending();
}

void UMythicCharacterPageWidget::RefreshInventoryActionBar() {
    const bool bBrowsing = InventoryPageState == EInventoryPageState::Browsing;
    UItemSlotVM *SlotVM = bBrowsing ? GetBrowsingActionSlot() : GetSelectedSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    const bool bHasItem = Item && Item->GetItemInstanceGuid().IsValid();
    const bool bMoveTarget = InventoryPageState == EInventoryPageState::MoveTarget;
    const bool bPending = IsMutationPending();
    const bool bCanMove = bBrowsing && bHasItem && Inventory && Inventory->CanPlayerTakeFromSlot(SlotVM->GetAbsoluteIndex());
    const bool bCanDropOrJunk = bBrowsing && CanDropOrMarkJunk(SlotVM, Inventory);
    const TArray<FEquipmentTarget> EquipmentTargets =
        bHasItem && !SlotVM->GetIsEquipped() ? BuildEquipmentTargets() : TArray<FEquipmentTarget>();

    if (PrimaryActionButton) {
        FText Label;
        bool bRelevant = false;
        bool bEnabled = false;
        if (bMoveTarget) {
            Label = NSLOCTEXT("MythicInventory", "MoveHereAction", "Move Here");
            bRelevant = true;
            bEnabled = ActiveTargetSlotIndex != INDEX_NONE
                && CanMoveSelectionToSlot(ActiveTargetSlotIndex) && !bPending;
        }
        else if (bBrowsing && bHasItem) {
            if (SlotVM->GetIsEquipped()) {
                Label = NSLOCTEXT("MythicInventory", "UnequipAction", "Unequip");
                bRelevant = true;
                bEnabled = FindUnequipDestination() != INDEX_NONE && !bPending;
            }
            else if (EquipmentTargets.Num() > 0) {
                Label = NSLOCTEXT("MythicInventory", "EquipAction", "Equip");
                bRelevant = true;
                bEnabled = ActiveTargetSlotIndex != INDEX_NONE && !bPending;
            }
            else if (Item->GetFragment<UPlaceableFragment>()) {
                Label = NSLOCTEXT("MythicInventory", "PlaceAction", "Place");
                bRelevant = true;
                bEnabled = bCanMove && !bPending;
            }
            else if (Inventory && Inventory->CanUseItemInSlot(SlotVM->GetAbsoluteIndex())) {
                Label = NSLOCTEXT("MythicInventory", "UseAction", "Use");
                bRelevant = true;
                bEnabled = !bPending;
            }
        }
        PrimaryActionButton->SetVisibility(
            bRelevant ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        PrimaryActionButton->SetLabelOverride(Label);
        PrimaryActionButton->SetIsEnabled(bEnabled);
    }
    if (JunkActionButton) {
        JunkActionButton->SetVisibility(bCanDropOrJunk ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        JunkActionButton->SetIsEnabled(bCanDropOrJunk && !bPending);
        JunkActionButton->SetLabelOverride(bHasItem && SlotVM->GetIsManuallyMarkedJunk()
            ? NSLOCTEXT("MythicInventory", "UnmarkJunk", "Unmark Junk")
            : NSLOCTEXT("MythicInventory", "MarkJunk", "Mark as Junk"));
    }
    if (MoveActionButton) {
        const bool bShowMove = bCanMove || bMoveTarget;
        MoveActionButton->SetVisibility(bShowMove ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        MoveActionButton->SetIsEnabled(bShowMove && !bPending);
        MoveActionButton->SetLabelOverride(
            bMoveTarget ? NSLOCTEXT("MythicInventory", "CancelMoveAction", "Cancel Move")
                        : NSLOCTEXT("MythicInventory", "MoveAction", "Move"));
    }
    if (DropActionButton) {
        DropActionButton->SetVisibility(bCanDropOrJunk ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        DropActionButton->SetIsEnabled(bCanDropOrJunk && !bPending);
    }
    if (TargetActionButton) {
        const bool bCanCycle = bBrowsing && bHasItem && !SlotVM->GetIsEquipped()
            && EquipmentTargets.Num() > 1;
        TargetActionButton->SetLabelOverride(NSLOCTEXT("MythicInventory", "TargetAction", "Target"));
        TargetActionButton->SetVisibility(
            bCanCycle ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        TargetActionButton->SetIsEnabled(bCanCycle);
    }
    if (SortActionButton) {
        SortActionButton->SetLabelOverride(NSLOCTEXT("MythicInventory", "SortAction", "Sort"));
        bool bCanSort = false;
        if (bBrowsing && Inventory && SlotVM) {
            FMythicInventorySlotEntry Entry;
            bCanSort = Inventory->GetSlotEntry(SlotVM->GetAbsoluteIndex(), Entry) && !Entry.IsGearSlot();
        }
        SortActionButton->SetIsEnabled(bCanSort && !bPending);
    }
}

void UMythicCharacterPageWidget::HandlePrimaryInventoryAction() {
    if (!IsActivated() || (AbilityPicker && AbilityPicker->IsOnLayer())
        || (RunePicker && RunePicker->IsActivated()) || (AppearanceEditor && AppearanceEditor->IsOnLayer())) {
        return;
    }
    if (InventoryPageState == EInventoryPageState::MoveTarget) {
        ConfirmMoveTarget();
        return;
    }
    if (InventoryPageState != EInventoryPageState::Browsing) {
        return;
    }
    const auto HasOwnFocus = [this](const UWidget* Widget) {
        return Widget && GetOwningPlayer() && (Widget->HasUserFocus(GetOwningPlayer()) || Widget->HasUserFocusedDescendants(GetOwningPlayer()));
    };
    // Confirm belongs to the focused region, not the previously selected inventory item.
    for (int32 Index=0; Index<AbilitySockets.Num(); ++Index) {
        if (HasOwnFocus(AbilitySockets[Index])) { OpenAbilityPicker(Index); return; }
    }
    for (const auto& Socket : Sockets) {
        if (HasOwnFocus(Socket.Widget)) { HandleSocketPressed(Socket.SlotIndex); return; }
    }
    if (IsMutationPending()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "RequestAlreadyPending", "Finish syncing the current inventory change first."));
        return;
    }

    UItemSlotVM *SlotVM = GetBrowsingActionSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Item || !Item->GetItemDefinition() || !Inventory) {
        return;
    }
    if (SlotVM != GetSelectedSlot()) {
        SetSelectedSlot(SlotVM, FindListContaining(SlotVM));
    }
    if (SlotVM->GetIsEquipped()) {
        const int32 Destination = FindUnequipDestination();
        if (Destination == INDEX_NONE) {
            SetFeedback(NSLOCTEXT("MythicInventory", "NoUnequipSpace", "No compatible carried slot is available."), true);
            return;
        }
        SubmitMoveToSlot(Destination);
        return;
    }

    const TArray<FEquipmentTarget> Targets = BuildEquipmentTargets();
    if (Targets.Num() > 0) {
        ResolveActiveEquipmentTarget();
        const FEquipmentTarget *Target = Targets.FindByPredicate([this](const FEquipmentTarget &Candidate) {
            return Candidate.SlotIndex == ActiveTargetSlotIndex;
        });
        Target = Target ? Target : &Targets[0];
        StickyEquipmentTargetKeys.Add(Item->GetItemDefinition()->ItemType, Target->Key);
        SubmitMoveToSlot(Target->SlotIndex);
        return;
    }
    if (Item->GetFragment<UPlaceableFragment>()) {
        auto* Player = Cast<AMythicPlayerController>(GetOwningPlayer());
        if (!Player || !Player->ControlsComponent->BeginPlacement(*Inventory, SlotVM->GetAbsoluteIndex())) {
            SetFeedback(NSLOCTEXT("MythicInventory", "CannotPlace", "You cannot place this item here."), true);
        }
        return;
    }
    if (Inventory->CanUseItemInSlot(SlotVM->GetAbsoluteIndex())) {
        SubmitUse();
        return;
    }
}

void UMythicCharacterPageWidget::HandleUnequipFocusedRuneSocket() {
    if (!IsActivated() || (AbilityPicker && AbilityPicker->IsOnLayer())
        || (RunePicker && RunePicker->IsActivated()) || (AppearanceEditor && AppearanceEditor->IsOnLayer())) {
        return;
    }
    if (InventoryPageState == EInventoryPageState::Browsing && FocusedSocket != INDEX_NONE) {
        HandleSocketAltPressed(FocusedSocket);
    }
}

void UMythicCharacterPageWidget::HandleToggleInventoryJunk() {
    const UItemSlotVM *SlotVM = SelectInventoryShortcutSlot();
    if (CanDropOrMarkJunk(SlotVM, GetInventoryComponent())) {
        SubmitSetJunk();
    }
}

void UMythicCharacterPageWidget::HandleMoveInventoryAction() {
    if (IsActivated() && InventoryPageState == EInventoryPageState::MoveTarget) {
        CloseInventoryModal(true);
        return;
    }
    if (const UItemSlotVM *SlotVM = SelectInventoryShortcutSlot()) {
        if (UMythicInventoryComponent *Inventory = GetInventoryComponent();
            Inventory && Inventory->CanPlayerTakeFromSlot(SlotVM->GetAbsoluteIndex())) {
            BeginMoveTargetSelection();
        }
    }
}

void UMythicCharacterPageWidget::HandleDropInventoryAction() {
    const UItemSlotVM *SlotVM = SelectInventoryShortcutSlot();
    if (!CanDropOrMarkJunk(SlotVM, GetInventoryComponent())) {
        return;
    }
    if (SlotVM->TryGetItemInstance()->GetStacks() > 1) {
        OpenDropQuantityPanel();
        return;
    }
    SubmitDrop(1);
}

void UMythicCharacterPageWidget::HandleCycleInventoryTarget() {
    if (InventoryPageState != EInventoryPageState::Browsing || !GetSelectedSlot()
        || GetSelectedSlot()->GetIsEquipped()) {
        return;
    }
    CycleActiveEquipmentTarget();
}

void UMythicCharacterPageWidget::HandleSortInventoryAction() {
    if (InventoryPageState == EInventoryPageState::Browsing
        && GetSelectedSlot() && !IsMutationPending()) {
        OpenSortMenu();
    }
}

void UMythicCharacterPageWidget::ClearModalOptions() {
    InventoryClickProxies.Reset();
    if (InventoryModalOptions) {
        InventoryModalOptions->ClearChildren();
    }
}

UWidget *UMythicCharacterPageWidget::AddModalCommand(
    const FText &Label, EMythicInventoryUICommand Command) {
    if (!InventoryModalOptions) {
        return nullptr;
    }
    UCommonTextBlock *LabelWidget = nullptr;
    UWidget *Button = FMythicUIStyle::MakeButton(this, EMythicTextRole::Body, LabelWidget);
    if (!Button) {
        return nullptr;
    }
    if (LabelWidget) {
        LabelWidget->SetText(Label);
    }
    if (UCommonButtonBase *CommonButton = Cast<UCommonButtonBase>(Button)) {
        CommonButton->SetRequiresHold(false);
    }

    UMythicInventoryActionClickProxy *Proxy = NewObject<UMythicInventoryActionClickProxy>(this);
    Proxy->Page = this;
    Proxy->Command = Command;
    InventoryClickProxies.Add(Proxy);
    FMythicUIStyle::BindButtonClicked(
        Button, Proxy, GET_FUNCTION_NAME_CHECKED(UMythicInventoryActionClickProxy, HandleClicked));

    if (UVerticalBoxSlot *OptionSlot = Cast<UVerticalBoxSlot>(InventoryModalOptions->AddChild(Button))) {
        OptionSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, FMythicUIStyle::Get().SpaceS));
    }
    return Button;
}

void UMythicCharacterPageWidget::OpenSortMenu() {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    if (!SlotVM || !Inventory || !InventoryModalLayer || IsMutationPending()) {
        return;
    }
    FMythicInventorySlotEntry Entry;
    if (!Inventory->GetSlotEntry(SlotVM->GetAbsoluteIndex(), Entry) || Entry.IsGearSlot()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "SortEquipmentDenied", "Equipment slots keep their authored order."), true);
        return;
    }
    if (UMythicItemInstance *Item = SlotVM->TryGetItemInstance()) {
        ActionSourceGuid = Item->GetItemInstanceGuid();
        ActionSourceSlotIndex = SlotVM->GetAbsoluteIndex();
    }
    InventoryPageState = EInventoryPageState::Sort;
    ClearModalOptions();
    InventoryModalTitle->SetText(NSLOCTEXT("MythicInventory", "SortTitle", "Sort Category"));
    InventoryModalBody->SetText(NSLOCTEXT("MythicInventory", "SortHint", "Choose how this carried-item group is ordered."));
    InventoryModalBody->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    AddModalCommand(NSLOCTEXT("MythicInventory", "SortRarity", "Rarity"), EMythicInventoryUICommand::SortByRarity);
    AddModalCommand(NSLOCTEXT("MythicInventory", "SortType", "Type"), EMythicInventoryUICommand::SortByType);
    AddModalCommand(NSLOCTEXT("MythicInventory", "SortName", "Name"), EMythicInventoryUICommand::SortByName);
    AddModalCommand(NSLOCTEXT("MythicInventory", "SortValue", "Value"), EMythicInventoryUICommand::SortByValue);
    AddModalCommand(NSLOCTEXT("MythicInventory", "SortWeight", "Weight"), EMythicInventoryUICommand::SortByWeight);
    InventoryModalLayer->SetVisibility(ESlateVisibility::Visible);
    PositionInventoryModal(nullptr);
    InventoryModalOptions->GetChildAt(0)->SetFocus();
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::OpenDropQuantityPanel() {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
    if (!Item || !Item->GetItemInstanceGuid().IsValid() || Item->GetStacks() <= 1
        || !InventoryModalLayer || IsMutationPending()) {
        return;
    }
    ActionSourceGuid = Item->GetItemInstanceGuid();
    ActionSourceSlotIndex = SlotVM->GetAbsoluteIndex();
    QuantityMaximum = Item->GetStacks();
    QuantityValue = QuantityMaximum;
    InventoryPageState = EInventoryPageState::Quantity;
    ClearModalOptions();
    InventoryModalBody->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    AddModalCommand(NSLOCTEXT("MythicInventory", "CancelDrop", "Cancel"), EMythicInventoryUICommand::Cancel);
    InventoryModalTitle->SetText(NSLOCTEXT("MythicInventory", "DropQuantityTitle", "Drop Quantity"));
    InventoryModalBody->SetText(FText::Format(
        NSLOCTEXT("MythicInventory", "QuantityReadout", "Quantity: {0} / {1}"),
        FText::AsNumber(QuantityValue), FText::AsNumber(QuantityMaximum)));
    AddModalCommand(NSLOCTEXT("MythicInventory", "QuantityDecrease", "−  Decrease"),
                    EMythicInventoryUICommand::QuantityDecrease);
    AddModalCommand(NSLOCTEXT("MythicInventory", "QuantityIncrease", "+  Increase"),
                    EMythicInventoryUICommand::QuantityIncrease);
    AddModalCommand(NSLOCTEXT("MythicInventory", "Drop", "Drop"),
                    EMythicInventoryUICommand::ConfirmQuantity);
    InventoryModalLayer->SetVisibility(ESlateVisibility::Visible);
    PositionInventoryModal(SlotVM);
    if (UWidget *First = InventoryModalOptions->GetChildAt(0)) {
        First->SetUserFocus(GetOwningPlayer());
    }
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::PositionInventoryModal(UItemSlotVM *AnchorSlot) {
    if (USizeBox *Width = Cast<USizeBox>(InventoryModalLayer->GetContent())) {
        Width->SetWidthOverride(AnchorSlot ? DropPanelWidth : InventoryModalWidth);
    }
    if (UOverlaySlot *OverlaySlot = Cast<UOverlaySlot>(InventoryModalLayer->Slot)) {
        OverlaySlot->SetHorizontalAlignment(HAlign_Right);
        OverlaySlot->SetVerticalAlignment(VAlign_Center);
        OverlaySlot->SetPadding(FMargin(FMythicUIStyle::Get().SpaceL));
    }
    if (AnchorSlot) {
        InventoryModalLayer->ForceLayoutPrepass();
        PositionBesideSlot(InventoryModalLayer, AnchorSlot, FVector2D(DropPanelWidth, 240.0f),
            FMythicUIStyle::Get().SpaceS);
    }
}

void UMythicCharacterPageWidget::CloseInventoryModal(bool bRestoreSourceSelection) {
    if (InventoryModalLayer) {
        InventoryModalLayer->SetVisibility(ESlateVisibility::Collapsed);
    }
    ClearModalOptions();
    ActiveTargetSlotIndex = INDEX_NONE;
    InventoryPageState = EInventoryPageState::Browsing;
    if (bRestoreSourceSelection && ActionSourceGuid.IsValid()) {
        SelectedItemGuid = ActionSourceGuid;
        ScheduleRestoreSelection(true);
    }
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    ResolveActiveEquipmentTarget();
    RefreshDetailsForSelection();
    SetFeedback(FText::GetEmpty());
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::SetFeedback(const FText &Message, bool bIsError) {
    if (!InventoryFeedback) {
        return;
    }
    InventoryFeedback->SetText(Message);
    InventoryFeedback->SetColorAndOpacity(FSlateColor(
        bIsError ? FMythicUIStyle::Get().Negative : FMythicUIStyle::Get().InkSubtle));
    InventoryFeedback->SetVisibility(Message.IsEmpty()
        ? ESlateVisibility::Collapsed
        : ESlateVisibility::HitTestInvisible);
}

void UMythicCharacterPageWidget::BeginMoveTargetSelection() {
    if (IsMutationPending()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "RequestAlreadyPending", "Finish syncing the current inventory change first."));
        return;
    }
    FMythicInventorySourceLocator Source;
    if (!BuildSourceLocator(Source)) {
        SetFeedback(NSLOCTEXT("MythicInventory", "InvalidMoveSource", "That item is no longer available."), true);
        return;
    }
    ActionSourceGuid = Source.ExpectedItemGuid;
    ActionSourceSlotIndex = Source.SlotIndex;
    ActiveTargetSlotIndex = INDEX_NONE;
    InventoryPageState = EInventoryPageState::MoveTarget;
    if (InventoryModalLayer) {
        InventoryModalLayer->SetVisibility(ESlateVisibility::Collapsed);
    }
    SetFeedback(NSLOCTEXT(
        "MythicInventory", "ChooseMoveTarget",
        "Choose a destination slot, then press Move Here. Back cancels without dropping the item."));
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::ConfirmMoveTarget() {
    if (InventoryPageState == EInventoryPageState::MoveTarget && ActiveTargetSlotIndex != INDEX_NONE) {
        SubmitMoveToSlot(ActiveTargetSlotIndex);
    }
}

void UMythicCharacterPageWidget::ExecuteInventoryUICommand(EMythicInventoryUICommand Command) {
    switch (Command) {
    case EMythicInventoryUICommand::SortByRarity:
        SubmitSort(static_cast<int32>(ESortMode::ByRarity));
        break;
    case EMythicInventoryUICommand::SortByType:
        SubmitSort(static_cast<int32>(ESortMode::ByType));
        break;
    case EMythicInventoryUICommand::SortByName:
        SubmitSort(static_cast<int32>(ESortMode::ByName));
        break;
    case EMythicInventoryUICommand::SortByValue:
        SubmitSort(static_cast<int32>(ESortMode::ByValue));
        break;
    case EMythicInventoryUICommand::SortByWeight:
        SubmitSort(static_cast<int32>(ESortMode::ByWeight));
        break;
    case EMythicInventoryUICommand::QuantityDecrease:
        QuantityValue = FMath::Clamp(QuantityValue - 1, 1, QuantityMaximum);
        if (InventoryModalBody) {
            InventoryModalBody->SetText(FText::Format(
                NSLOCTEXT("MythicInventory", "QuantityReadout", "Quantity: {0} / {1}"),
                FText::AsNumber(QuantityValue), FText::AsNumber(QuantityMaximum)));
        }
        break;
    case EMythicInventoryUICommand::QuantityIncrease:
        QuantityValue = FMath::Clamp(QuantityValue + 1, 1, QuantityMaximum);
        if (InventoryModalBody) {
            InventoryModalBody->SetText(FText::Format(
                NSLOCTEXT("MythicInventory", "QuantityReadout", "Quantity: {0} / {1}"),
                FText::AsNumber(QuantityValue), FText::AsNumber(QuantityMaximum)));
        }
        break;
    case EMythicInventoryUICommand::QuantityDecreaseLarge:
        QuantityValue = FMath::Clamp(QuantityValue - 10, 1, QuantityMaximum);
        if (InventoryModalBody) {
            InventoryModalBody->SetText(FText::Format(
                NSLOCTEXT("MythicInventory", "QuantityReadout", "Quantity: {0} / {1}"),
                FText::AsNumber(QuantityValue), FText::AsNumber(QuantityMaximum)));
        }
        break;
    case EMythicInventoryUICommand::QuantityIncreaseLarge:
        QuantityValue = FMath::Clamp(QuantityValue + 10, 1, QuantityMaximum);
        if (InventoryModalBody) {
            InventoryModalBody->SetText(FText::Format(
                NSLOCTEXT("MythicInventory", "QuantityReadout", "Quantity: {0} / {1}"),
                FText::AsNumber(QuantityValue), FText::AsNumber(QuantityMaximum)));
        }
        break;
    case EMythicInventoryUICommand::ConfirmQuantity:
        SubmitDrop(QuantityValue);
        break;
    case EMythicInventoryUICommand::Cancel:
        CloseInventoryModal(true);
        break;
    }
}

void UMythicCharacterPageWidget::SubmitMoveToSlot(int32 TargetSlotIndex) {
    FText RejectionReason;
    if (!CanMoveSelectionToSlot(TargetSlotIndex, &RejectionReason)) {
        SetFeedback(RejectionReason, true);
        return;
    }
    FMythicInventorySourceLocator Source;
    FMythicInventoryTargetLocator Target;
    if (!BuildSourceLocator(Source) || !BuildTargetLocator(TargetSlotIndex, Target)
        || Source.SlotIndex == Target.SlotIndex) {
        SetFeedback(NSLOCTEXT("MythicInventory", "MoveTargetChanged", "The source or destination changed. Choose again."), true);
        return;
    }
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    HandleSubmittedRequest(PC ? PC->SubmitInventoryMove(Source, Target) : 0);
}

void UMythicCharacterPageWidget::SubmitUse() {
    FMythicInventorySourceLocator Source;
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!BuildSourceLocator(Source) || !PC) {
        SetFeedback(NSLOCTEXT("MythicInventory", "UseSourceChanged", "That item is no longer available."), true);
        return;
    }
    HandleSubmittedRequest(PC->SubmitInventoryUse(Source));
}

void UMythicCharacterPageWidget::SubmitDrop(int32 Quantity) {
    FMythicInventorySourceLocator Source;
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!BuildSourceLocator(Source) || !PC || Quantity < 1 || Quantity > Source.ExpectedQuantity) {
        SetFeedback(NSLOCTEXT("MythicInventory", "DropSourceChanged", "The item changed. Try dropping it again."), true);
        return;
    }
    HandleSubmittedRequest(PC->SubmitInventoryDropQuantity(Source, Quantity));
}

void UMythicCharacterPageWidget::SubmitSetJunk() {
    FMythicInventorySourceLocator Source;
    UItemSlotVM *SlotVM = GetSelectedSlot();
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    if (!BuildSourceLocator(Source) || !SlotVM || !PC) {
        SetFeedback(NSLOCTEXT("MythicInventory", "JunkSourceChanged", "That item is no longer available."), true);
        return;
    }
    HandleSubmittedRequest(PC->SubmitInventorySetJunk(
        Source, !SlotVM->GetIsManuallyMarkedJunk()));
}

void UMythicCharacterPageWidget::SubmitSort(int32 SortModeValue) {
    UItemSlotVM *SlotVM = GetSelectedSlot();
    UMythicInventoryComponent *Inventory = GetInventoryComponent();
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    FMythicInventorySlotEntry Entry;
    if (!SlotVM || !Inventory || !PC
        || !Inventory->GetSlotEntry(SlotVM->GetAbsoluteIndex(), Entry) || Entry.IsGearSlot()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "SortSourceChanged", "That category cannot be sorted."), true);
        return;
    }
    const ESortMode Mode = static_cast<ESortMode>(SortModeValue);
    HandleSubmittedRequest(PC->SubmitInventorySort(Inventory, Entry.GroupTag, Mode));
}

void UMythicCharacterPageWidget::HandleSubmittedRequest(const int64 RequestId) {
    if (RequestId <= 0) {
        SetFeedback(
            IsMutationPending()
                ? NSLOCTEXT("MythicInventory", "RequestAlreadyPending", "Finish syncing the current inventory change first.")
                : NSLOCTEXT("MythicInventory", "RequestNotSent", "The inventory request could not be sent."),
            true);
        RefreshInventoryActionBar();
        return;
    }

    InventoryPageState = EInventoryPageState::Browsing;
    if (InventoryModalLayer) {
        InventoryModalLayer->SetVisibility(ESlateVisibility::Collapsed);
    }
    ClearModalOptions();
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    if (IsMutationPending()) {
        SetFeedback(NSLOCTEXT("MythicInventory", "RequestPending", "Updating inventory..."));
    }
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::HandleInventorySlotUpdated(const int32 SlotIndex) {
    (void)SlotIndex;
    ScheduleRestoreSelection();
}

void UMythicCharacterPageWidget::HandleInventoryInteractionFeedback(
    const FText &Message,
    const bool bIsError) {
    SetFeedback(Message, bIsError);
}

void UMythicCharacterPageWidget::HandleInventoryPendingChanged(
    const bool bPending,
    const FMythicInventoryActionSubmission &Submission) {
    (void)bPending;
    (void)Submission;
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::HandleInventoryActionReceipt(
    const FMythicInventoryActionReceipt &Receipt) {
    (void)Receipt;
    InventoryPageState = EInventoryPageState::Browsing;
    ActionSourceGuid.Invalidate();
    ActionSourceSlotIndex = INDEX_NONE;
    ScheduleRestoreSelection(true);
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::BuildDetailsCard() {
    if (DetailsCard || !DetailsHost || !ItemDetailsClass) {
        return;
    }

    if (!GetOwningLocalPlayer()) {
        return;
    }

    DetailsCard = CreateWidget<UMythicItemDetailsWidget>(GetOwningPlayer(), ItemDetailsClass);
    if (!DetailsCard) {
        return;
    }

    DetailsHost->AddChild(DetailsCard);
    DetailsCard->SetVisibility(ESlateVisibility::Collapsed);
    DetailsSurface = DetailsHost->GetParent();
    if (!DetailsSurface) {
        DetailsSurface = DetailsHost.Get();
    }
    DetailsSurface->SetVisibility(ESlateVisibility::Collapsed);
    // The socket row takes an item instance, which no view model hands it. Found by class rather than by
    // name so renaming the widget on the card cannot quietly stop the row updating.
    if (DetailsCard->WidgetTree) {
        TArray<UWidget *> Children;
        DetailsCard->WidgetTree->GetAllWidgets(Children);
        for (UWidget *Child : Children) {
            if (UMythicSocketRowWidget *Row = Cast<UMythicSocketRowWidget>(Child)) {
                SocketRow = Row;
                break;
            }
        }
    }
}

void UMythicCharacterPageWidget::ShowDetailsFor(UObject *SlotVM) {
    UItemSlotVM *SelectedSlot = Cast<UItemSlotVM>(SlotVM);
    // Focus can move to an empty row while action selection still names the last occupied row.
    // Later inventory refreshes must follow the actual navigation owner, just like pointer previews.
    if (SelectedSlot && InventoryPageState == EInventoryPageState::Browsing && bDetailsFromNavigation
        && NavigatedDetailsSlot.Get() != SelectedSlot) SelectedSlot = nullptr;
    // Inventory actions retain their selected GUID after a pointer preview is dismissed. A receipt or
    // deferred selection restore must not reopen the card merely because that action selection still exists.
    if (SelectedSlot && InventoryPageState == EInventoryPageState::Browsing && !bDetailsFromNavigation
        && HoveredDetailsSlot.Get() != SelectedSlot
        && !(DisplayedDetailsSlot.Get() == SelectedSlot && IsPointerOverDetails())) SelectedSlot = nullptr;
    UMythicItemInstance *SelectedItem = SelectedSlot
        ? SelectedSlot->TryGetItemInstance() : nullptr;
    const bool bHasItem = SelectedItem != nullptr && DetailsCard != nullptr;

    if (DetailsCard) {
        if (UMVVMView *View = UMVVMSubsystem::GetViewFromUserWidget(DetailsCard); View && View->GetViewClass()) {
            static const FName SlotSource(TEXT("ItemSlotVM"));
            UItemSlotVM *PresentedSlot = bHasItem ? SelectedSlot : nullptr;
            if (View->GetViewModel(SlotSource).GetObject() != PresentedSlot) {
                View->SetViewModel(SlotSource, TScriptInterface<INotifyFieldValueChanged>(PresentedSlot));
            }
        }
        if (bHasItem) {
            FMythicItemDetailsComparisonContext Context;
            if (!SelectedSlot->GetIsEquipped()) {
                const TArray<FEquipmentTarget> Targets = BuildEquipmentTargets(SelectedSlot);
                const bool bPinnedSelection = SelectedItemGuid == SelectedItem->GetItemInstanceGuid();
                const int32 PreferredTarget = bPinnedSelection ? ActiveTargetSlotIndex : INDEX_NONE;
                const FEquipmentTarget *Target = Targets.FindByPredicate([PreferredTarget](const FEquipmentTarget &Candidate) {
                    return Candidate.SlotIndex == PreferredTarget;
                });
                if (!Target && Targets.Num() > 0) {
                    Target = &Targets[0];
                    if (bPinnedSelection) {
                        ActiveTargetSlotIndex = Target->SlotIndex;
                    }
                }
                if (Target) {
                    Context.bComparisonActive = true;
                    Context.bTargetEmpty = Target->bExpectEmpty;
                    Context.TargetSlotIndex = Target->SlotIndex;
                    Context.bCanCycleTarget = Targets.Num() > 1;
                    Context.TargetLabel = Target->DisplayName;
                    if (Target->bExpectEmpty) {
                        Context.BaselineItem = nullptr;
                    }
                    else {
                        FMythicInventorySlotEntry Entry;
                        if (UMythicInventoryComponent *Inventory = GetInventoryComponent();
                            Inventory && Inventory->GetSlotEntry(Target->SlotIndex, Entry)
                            && Entry.SlottedItemInstance) {
                            Context.BaselineItem = Entry.SlottedItemInstance;
                            Context.ExpectedBaselineGuid =
                                Entry.SlottedItemInstance->GetItemInstanceGuid();
                        }
                    }
                }
            }
            DetailsCard->PresentItemStatSections(SelectedItem, Context);
            DisplayedDetailsSlot = SelectedSlot;
            ScheduleDetailsPosition(SelectedSlot);
        }
        else {
            DetailsCard->ClearPresentedItem();
            DisplayedDetailsSlot.Reset();
            ++DetailsPositionSerial;
        }
        DetailsCard->SetVisibility(bHasItem ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    }

    if (DetailsSurface) {
        DetailsSurface->SetVisibility(
            bHasItem ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    }

    if (SocketRow) {
        SocketRow->SetItem(bHasItem ? SelectedItem : nullptr);
    }

    if (DetailsPlaceholder) {
        DetailsPlaceholder->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicCharacterPageWidget::RefreshDetailsForSelection() {
    ShowDetailsFor(GetSelectedSlot());
}

void UMythicCharacterPageWidget::ScheduleDetailsPosition(UItemSlotVM *SlotVM) {
    if (!SlotVM || !DetailsSurface) {
        return;
    }

    const uint32 PositionSerial = ++DetailsPositionSerial;
    PositionDetailsBeside(SlotVM);
    if (UWorld *World = GetWorld()) {
        const TWeakObjectPtr<UMythicCharacterPageWidget> WeakThis(this);
        const TWeakObjectPtr<UItemSlotVM> WeakSlot(SlotVM);
        World->GetTimerManager().SetTimerForNextTick(
            FTimerDelegate::CreateLambda([WeakThis, WeakSlot, PositionSerial]() {
                UMythicCharacterPageWidget *Page = WeakThis.Get();
                UItemSlotVM *ResolvedSlot = WeakSlot.Get();
                if (Page && ResolvedSlot && Page->DetailsPositionSerial == PositionSerial
                    && Page->DisplayedDetailsSlot.Get() == ResolvedSlot) {
                    Page->PositionDetailsBeside(ResolvedSlot);
                }
            }));
    }
}

void UMythicCharacterPageWidget::PositionDetailsBeside(UItemSlotVM *SlotVM) {
    // Keep the interactive socket card reachable during a slow pointer transfer.
    PositionBesideSlot(DetailsSurface, SlotVM, FVector2D(380.0f, 520.0f), 0.0f);
}

void UMythicCharacterPageWidget::PositionBesideSlot(UWidget *Surface, UItemSlotVM *SlotVM,
    const FVector2D FallbackSize, const float Gap) const {
    UUserWidget *EntryWidget = FindEntryWidgetForItem(SlotVM);
    UOverlaySlot *SurfaceSlot = Surface ? Cast<UOverlaySlot>(Surface->Slot) : nullptr;
    const UPanelWidget *Overlay = Surface ? Surface->GetParent() : nullptr;
    if (!EntryWidget || !SurfaceSlot || !Overlay) {
        return;
    }

    const FGeometry PageGeometry = Overlay->GetCachedGeometry();
    const FGeometry EntryGeometry = EntryWidget->GetCachedGeometry();
    const FVector2D PageSize = PageGeometry.GetLocalSize();
    if (PageSize.X <= 1.0f || PageSize.Y <= 1.0f) {
        return;
    }

    const FVector2D EntryTopLeft = PageGeometry.AbsoluteToLocal(EntryGeometry.GetAbsolutePosition());
    const FVector2D EntryBottomRight = PageGeometry.AbsoluteToLocal(
        EntryGeometry.LocalToAbsolute(EntryGeometry.GetLocalSize()));
    FVector2D CardSize = Surface->GetDesiredSize();
    if (CardSize.X <= 1.0f) {
        CardSize.X = FallbackSize.X;
    }
    if (CardSize.Y <= 1.0f) {
        CardSize.Y = FallbackSize.Y;
    }

    constexpr float EdgePadding = 16.0f;
    const float RightX = EntryBottomRight.X + Gap;
    const float LeftX = EntryTopLeft.X - CardSize.X - Gap;
    const bool bFitsRight = RightX + CardSize.X <= PageSize.X - EdgePadding;
    const bool bFitsLeft = LeftX >= EdgePadding;
    float X = RightX;
    if (!bFitsRight && bFitsLeft) {
        X = LeftX;
    }
    else if (!bFitsRight && !bFitsLeft) {
        const float SpaceRight = PageSize.X - EntryBottomRight.X;
        const float SpaceLeft = EntryTopLeft.X;
        X = SpaceRight >= SpaceLeft ? RightX : LeftX;
    }
    X = FMath::Clamp(X, EdgePadding, FMath::Max(EdgePadding, PageSize.X - CardSize.X - EdgePadding));
    const float Y = FMath::Clamp(
        EntryTopLeft.Y,
        EdgePadding,
        FMath::Max(EdgePadding, PageSize.Y - CardSize.Y - EdgePadding));

    SurfaceSlot->SetHorizontalAlignment(HAlign_Left);
    SurfaceSlot->SetVerticalAlignment(VAlign_Top);
    SurfaceSlot->SetPadding(FMargin(FMath::RoundToFloat(X), FMath::RoundToFloat(Y), 0.0f, 0.0f));
}

UMythicHUDLayout *UMythicCharacterPageWidget::FindHUDLayout() const {
    if (UMythicHUDLayout *Cached = Lender.Get()) {
        return Cached;
    }

    const APlayerController *PC = GetOwningPlayer();
    if (!PC) {
        return nullptr;
    }

    for (TObjectIterator<UMythicHUDLayout> It; It; ++It) {
        UMythicHUDLayout *Layout = *It;
        if (!IsValid(Layout) || Layout->HasAnyFlags(RF_ClassDefaultObject)) {
            continue;
        }
        if (Layout->GetOwningPlayer() == PC) {
            return Layout;
        }
    }
    return nullptr;
}

void UMythicCharacterPageWidget::WrapBorrowedBag(UWidget *Inventory) {
    /**
     * Make the bag wrap onto new rows; leave the equipment strips alone.
     *
     * One asset serves both jobs. The five equipment strips are single rows and want the shipped horizontal
     * orientation; the bag has to reflow as the window changes, which is the vertical one - UE names these by
     * the SCROLL axis, so "vertical" is the mode where items flow left to right and wrap onto a new row.
     *
     * UListView exposes Orientation as a property with a getter but no setter, so it is set through
     * reflection, on the borrowed instance, before the widget is rebuilt in its new parent. The asset keeps
     * shipping horizontal; the named flank strips are stood up below and restored on return.
     */
    UUserWidget *Root = Cast<UUserWidget>(Inventory);
    if (!Root) {
        return;
    }

    UUserWidget *BagHost = Cast<UUserWidget>(Root->GetWidgetFromName(BagWidgetName));
    if (!BagHost || !BagHost->WidgetTree) {
        UE_LOG(Myth, Warning, TEXT("CharacterPage: no bag widget named '%s'; the grid keeps the HUD's layout."),
               *BagWidgetName.ToString());
        return;
    }

    UTileView *Bag = nullptr;
    BagHost->WidgetTree->ForEachWidget([&Bag](UWidget *Widget) {
        if (UTileView *Tile = Cast<UTileView>(Widget)) {
            Bag = Tile;
        }
    });
    if (!Bag) {
        return;
    }

    FByteProperty *Prop = FindFProperty<FByteProperty>(UListView::StaticClass(), TEXT("Orientation"));
    if (!Prop) {
        UE_LOG(Myth, Warning, TEXT("CharacterPage: UListView has no Orientation property; the bag will not wrap."));
        return;
    }
    Prop->SetPropertyValue_InContainer(Bag, Orient_Vertical);

    /**
     * A wrapping tile view asks for the width of ONE cell, because it can always wrap. So every Automatic
     * ancestor between it and the page squeezes it back to a single column. It needs exactly one ancestor
     * that fills, and that ancestor is whichever one sits in a horizontal box.
     */
    for (UWidget *Node = Bag; Node; Node = Node->GetParent()) {
        if (UHorizontalBoxSlot *RowSlot = Cast<UHorizontalBoxSlot>(Node->Slot)) {
            RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            break;
        }
    }

    /**
     * The crossing edges of the focus graph.
     *
     * Analog navigation picks by geometry, and across the spine's gutter it picks wrong - focus falls off
     * the bag's left edge instead of landing on the equipment lists. One explicit rule each way makes the
     * crossing deterministic: left from the bag reaches the gear, right from any equipment strip reaches
     * the bag. Everything inside a list still navigates itself.
     */
    TArray<UListViewBase *> Lists;
    CollectSlotLists(Root, Lists);
    TArray<UListView *> Strips;
    for (UListViewBase *ListBase : Lists) {
        UListView *List = Cast<UListView>(ListBase);
        if (!List || List == Bag) {
            continue;
        }
        Strips.Add(List);

        /**
         * The Armor and Accessories strips stand up as columns on this page only - the paper doll hangs
         * them down the figure's flanks. Same per-instance reflection write as the bag above; the shared
         * asset still ships horizontal, and ReturnInventory lays these back down for the HUD.
         */
        if (ChainHasName(List, VerticalStripNames)) {
            Prop->SetPropertyValue_InContainer(List, Orient_Vertical);
            ReorientedStrips.AddUnique(List);
            // The slots widget's SetInventoryHeight drives its own SizeBox from SlotsPerRow on every
            // entry generation, so the box cannot be pinned from outside - the column count is the one
            // input it respects.
            if (UUserWidget *SlotsWidget = List->GetTypedOuter<UUserWidget>()) {
                if (FIntProperty *PerRow = FindFProperty<FIntProperty>(SlotsWidget->GetClass(), TEXT("SlotsPerRow"))) {
                    PerRow->SetPropertyValue_InContainer(SlotsWidget, 1);
                }
                if (UFunction *Recompute = SlotsWidget->FindFunction(FName(TEXT("SetInventoryHeight")))) {
                    TArray<uint8> Parms;
                    Parms.AddZeroed(Recompute->ParmsSize);
                    SlotsWidget->ProcessEvent(Recompute, Parms.GetData());
                }
            }
            // The rail SizeBoxes author the single-column width (96-110); the tile only columns to it if
            // every horizontal-box ancestor on the way up fills.
            for (UWidget *Node = List; Node; Node = Node->GetParent() ? Node->GetParent()
                                                                      : Cast<UWidget>(Node->GetTypedOuter<UUserWidget>())) {
                if (Node->GetFName().ToString().EndsWith(TEXT("Rail"))) {
                    break;
                }
                if (UHorizontalBoxSlot *RowSlot = Cast<UHorizontalBoxSlot>(Node->Slot)) {
                    RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
                }
            }
        }
        if (!WeaponStrip.IsValid() && !WeaponStripName.IsNone() &&
            ChainHasName(List, TArray<FName>{WeaponStripName})) {
            WeaponStrip = List;
        }
        List->SetNavigationRuleExplicit(EUINavigation::Right, Bag);
    }
    if (!WeaponStrip.IsValid() && Strips.Num() > 0) {
        WeaponStrip = Strips[0];
    }
    for (int32 i = 0; i + 1 < Strips.Num(); ++i) {
        Strips[i]->SetNavigationRuleExplicit(EUINavigation::Down, Strips[i + 1]);
        Strips[i + 1]->SetNavigationRuleExplicit(EUINavigation::Up, Strips[i]);
    }
    if (Strips.Num() > 0) {
        Bag->SetNavigationRuleExplicit(EUINavigation::Left, Strips[0]);
    }
    if (StatSheetHost) {
        Bag->SetNavigationRuleExplicit(EUINavigation::Right, StatSheetHost);
    }
    ConnectInventoryFooter(Bag, Strips.IsEmpty() ? nullptr : Strips.Last());
}

void UMythicCharacterPageWidget::ConnectInventoryFooter(UWidget *Bag, UWidget *LastEquipmentStrip) {
    RestoreInventoryFooterNavigation();
    if (!Bag || !CustomizeButton) {
        return;
    }
    // Lists handle movement between their own entries; this rule is used only when Down leaves the list.
    for (UWidget *List : {Bag, LastEquipmentStrip}) {
        if (List && !BorrowedFooterDownRules.Contains(List)) {
            BorrowedFooterDownRules.Add(List, List->Navigation ? List->Navigation->Down : FWidgetNavigationData{});
            List->SetNavigationRuleExplicit(EUINavigation::Down, CustomizeButton);
        }
    }
    CustomizeButton->SetNavigationRuleExplicit(EUINavigation::Up, Bag);
}

void UMythicCharacterPageWidget::RestoreInventoryFooterNavigation() {
    for (const auto &Entry : BorrowedFooterDownRules) {
        if (UWidget *List = Entry.Key.Get(); List && List->Navigation) {
            List->Navigation->Down = Entry.Value;
            List->BuildNavigation();
        }
    }
    BorrowedFooterDownRules.Reset();
    if (CustomizeButton) {
        CustomizeButton->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Escape);
    }
}

bool UMythicCharacterPageWidget::ChainHasName(UWidget *Leaf, const TArray<FName> &Names) {
    if (Names.Num() == 0) {
        return false;
    }
    int32 Guard = 64;
    for (UWidget *Node = Leaf; Node && Guard-- > 0;) {
        if (Names.Contains(Node->GetFName())) {
            return true;
        }
        UWidget *Next = Node->GetParent();
        if (!Next) {
            // Crossing a widget-tree boundary: the owning user widget is itself a widget in an outer tree.
            UUserWidget *Owner = Node->GetTypedOuter<UUserWidget>();
            Next = (Owner && Owner != Node) ? static_cast<UWidget *>(Owner) : nullptr;
        }
        Node = Next;
    }
    return false;
}

void UMythicCharacterPageWidget::BorrowInventory() {
    if (!InventoryHost || BorrowedInventory.IsValid()) {
        return;
    }

    UMythicHUDLayout *Layout = FindHUDLayout();
    if (!Layout) {
        return;
    }

    UWidget *Inventory = Layout->BorrowInventoryWidget();
    if (!Inventory) {
        return;
    }

    Lender = Layout;
    BorrowedInventory = Inventory;

    UCommonActivatableWidget *Activatable = Cast<UCommonActivatableWidget>(Inventory);

    if (Activatable) {
        Activatable->DeactivateWidget();
    }

    // The title belongs to the satchel column, directly over its tabs and grid; falling back to the card
    // host only when the borrowed asset has no header seat.
    if (BagHeader) {
        UPanelWidget *HeaderSeat = nullptr;
        if (UUserWidget *InventoryWidget = Cast<UUserWidget>(Inventory)) {
            HeaderSeat = Cast<UPanelWidget>(InventoryWidget->GetWidgetFromName(TEXT("BagHeaderHost")));
        }
        if (!HeaderSeat) {
            HeaderSeat = InventoryHost;
        }
        if (BagHeader->GetParent() != HeaderSeat) {
            BagHeader->RemoveFromParent();
            HeaderSeat->AddChild(BagHeader);
        }
    }

    // Content-hugging: the card ends where the grid ends instead of stretching a void to the page floor.
    if (UPanelSlot *Added = InventoryHost->AddChild(Inventory)) {
        if (UVerticalBoxSlot *V = Cast<UVerticalBoxSlot>(Added)) {
            V->SetHorizontalAlignment(HAlign_Fill);
            V->SetVerticalAlignment(VAlign_Top);
            V->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        }
    }

    Inventory->SetVisibility(ESlateVisibility::Visible);
    WrapBorrowedBag(Inventory);
    BindBagViewModel();

    // Opening onto an empty category reads as a broken bag; land on the first tab that holds anything.
    if (UInventoryVM *VM = BoundInventoryVM.Get()) {
        if (UInventorySelectionVM *Selection = BoundSelectionVM.Get()) {
            auto TabOccupied = [](const UInventoryTabVM *Tab) {
                if (!Tab) {
                    return false;
                }
                for (const UItemSlotVM *SlotVM : Tab->GetSlots()) {
                    if (SlotVM && (SlotVM->GetQuantity() > 0 || SlotVM->GetIcon() != nullptr)) {
                        return true;
                    }
                }
                return false;
            };
            if (!TabOccupied(Selection->GetSelectedTabVM())) {
                for (UInventoryTabVM *Tab : VM->InventoryTabs) {
                    if (TabOccupied(Tab)) {
                        Selection->SetSelectedTabVM(Tab);
                        break;
                    }
                }
            }
            // The tab rail is a list with its own selection; left unsynced it highlights a different
            // category than the grid shows.
            if (UUserWidget *RootWidget = Cast<UUserWidget>(Inventory)) {
                if (UListView *TabsList = Cast<UListView>(RootWidget->GetWidgetFromName(TEXT("Tabs")))) {
                    if (UInventoryTabVM *ActiveTab = Selection->GetSelectedTabVM()) {
                        TabsList->SetSelectedItem(ActiveTab);
                    }
                }
            }
        }
    }
    RefreshBagHeader();

    if (Activatable && GetOwningLocalPlayer()) {
        Activatable->ActivateWidget();
    }
}

void UMythicCharacterPageWidget::ReturnInventory() {
    RestoreInventoryFooterNavigation();
    UWidget *Inventory = BorrowedInventory.Get();
    BorrowedInventory.Reset();
    UnbindBagViewModel();
    WeaponStrip.Reset();
    if (!Inventory) {
        ReorientedStrips.Reset();
        return;
    }

    // Lay the columned strips back down before the HUD rebuilds them.
    if (FByteProperty *Prop = FindFProperty<FByteProperty>(UListView::StaticClass(), TEXT("Orientation"))) {
        for (const TWeakObjectPtr<UListView> &Weak : ReorientedStrips) {
            if (UListView *List = Weak.Get()) {
                Prop->SetPropertyValue_InContainer(List, Orient_Horizontal);
                // Hand SlotsPerRow back to the template's value and let the widget recompute its own box.
                if (UUserWidget *SlotsWidget = List->GetTypedOuter<UUserWidget>()) {
                    if (FIntProperty *PerRow = FindFProperty<FIntProperty>(SlotsWidget->GetClass(), TEXT("SlotsPerRow"))) {
                        const UObject *Template = SlotsWidget->GetArchetype();
                        const int32 Shipped = Template ? PerRow->GetPropertyValue_InContainer(Template)
                                                       : PerRow->GetPropertyValue_InContainer(SlotsWidget);
                        PerRow->SetPropertyValue_InContainer(SlotsWidget, FMath::Max(1, Shipped));
                    }
                    if (UFunction *Recompute = SlotsWidget->FindFunction(FName(TEXT("SetInventoryHeight")))) {
                        TArray<uint8> Parms;
                        Parms.AddZeroed(Recompute->ParmsSize);
                        SlotsWidget->ProcessEvent(Recompute, Parms.GetData());
                    }
                }
                for (UWidget *Node = List; Node; Node = Node->GetParent() ? Node->GetParent()
                                                                          : Cast<UWidget>(Node->GetTypedOuter<UUserWidget>())) {
                    if (Node->GetFName().ToString().EndsWith(TEXT("Rail"))) {
                        break;
                    }
                    if (UHorizontalBoxSlot *RowSlot = Cast<UHorizontalBoxSlot>(Node->Slot)) {
                        RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
                    }
                }
            }
        }
    }
    ReorientedStrips.Reset();

    if (UCommonActivatableWidget *Activatable = Cast<UCommonActivatableWidget>(Inventory)) {
        Activatable->DeactivateWidget();
    }
    // The header rides in the borrowed tree while the page is open; it must not ship back to the HUD.
    if (BagHeader && BagHeader->GetParent() && BagHeader->GetParent() != InventoryHost) {
        BagHeader->RemoveFromParent();
    }
    if (InventoryHost) {
        InventoryHost->RemoveChild(Inventory);
        if (BagEmptyState && BagEmptyState->GetParent() == InventoryHost) {
            InventoryHost->RemoveChild(BagEmptyState);
        }
    }
    if (UMythicHUDLayout *Layout = Lender.Get()) {
        Layout->ReturnInventoryWidget(Inventory);
    }
}


void UMythicCharacterPageWidget::BuildBagChrome() {
    if (!InventoryHost || !WidgetTree) {
        return;
    }

    if (!BagHeader && BagHeaderClass && GetOwningPlayer()) {
        BagHeader = CreateWidget<UMythicSectionHeader>(GetOwningPlayer(), BagHeaderClass);
        if (BagHeader) {
            BagHeader->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
    }

    if (!BagEmptyState) {
        const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();

        BagEmptyState = WidgetTree->ConstructWidget<UVerticalBox>();

        BagEmptyGlyph = WidgetTree->ConstructWidget<UImage>();
        if (const UMythicUIKit *Kit = UMythicUIKit::Get()) {
            BagEmptyGlyph->SetBrush(Kit->MakeBrush(BagEmptyGlyphId, EMythicUIState::Normal, FVector2D(48.0, 48.0)));
        }
        BagEmptyGlyph->SetColorAndOpacity(
            FLinearColor(Style.InkSubtle.R, Style.InkSubtle.G, Style.InkSubtle.B, 0.45f));
        if (UVerticalBoxSlot *GlyphSlot = Cast<UVerticalBoxSlot>(BagEmptyState->AddChild(BagEmptyGlyph))) {
            GlyphSlot->SetHorizontalAlignment(HAlign_Center);
            GlyphSlot->SetPadding(FMargin(0.0f, Style.SpaceL, 0.0f, Style.SpaceS));
        }

        BagEmptyLine = FMythicUIStyle::MakeText(this, EMythicTextRole::Body);
        if (BagEmptyLine) {
            BagEmptyLine->SetText(NSLOCTEXT("Mythic", "BagEmptyLine",
                                            "Nothing here yet - the world is generous to the thorough"));
            if (UVerticalBoxSlot *LineSlot = Cast<UVerticalBoxSlot>(BagEmptyState->AddChild(BagEmptyLine))) {
                LineSlot->SetHorizontalAlignment(HAlign_Center);
                LineSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, Style.SpaceL));
            }
        }

        BagEmptyState->SetVisibility(ESlateVisibility::Collapsed);
    }
}

UInventoryVM *UMythicCharacterPageWidget::ResolveInventoryVM() const {
    UUserWidget *Inventory = Cast<UUserWidget>(BorrowedInventory.Get());
    if (!Inventory) {
        return nullptr;
    }
    TArray<UListViewBase *> Lists;
    CollectSlotLists(Inventory, Lists);
    for (UListViewBase *ListBase : Lists) {
        UListView *List = Cast<UListView>(ListBase);
        if (!List) {
            continue;
        }
        for (UObject *Item : List->GetListItems()) {
            if (const UItemSlotVM *SlotVM = Cast<UItemSlotVM>(Item)) {
                if (UInventoryVM *VM = SlotVM->GetParentInventoryVM()) {
                    return VM;
                }
            }
        }
    }
    return nullptr;
}

void UMythicCharacterPageWidget::BindBagViewModel(UInventoryVM *PreferredVM) {
    if (BoundSelectionVM.IsValid()) {
        return;
    }
    UInventoryVM *VM = PreferredVM ? PreferredVM : ResolveInventoryVM();
    if (!VM || !VM->SelectionVM) {
        return;
    }
    BoundInventoryVM = VM;
    BoundSelectionVM = VM->SelectionVM;

    const INotifyFieldValueChanged::FFieldValueChangedDelegate Delegate =
        INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(
            this, &UMythicCharacterPageWidget::HandleBagFieldChanged);
    using FDesc = UInventorySelectionVM::FFieldNotificationClassDescriptor;
    BagTabHandle = VM->SelectionVM->AddFieldValueChangedDelegate(FDesc::SelectedTabVM, Delegate);
}

void UMythicCharacterPageWidget::UnbindBagViewModel() {
    if (UInventorySelectionVM *Selection = BoundSelectionVM.Get()) {
        if (BagTabHandle.IsValid()) {
            using FDesc = UInventorySelectionVM::FFieldNotificationClassDescriptor;
            Selection->RemoveFieldValueChangedDelegate(FDesc::SelectedTabVM, BagTabHandle);
        }
    }
    BagTabHandle.Reset();
    BoundSelectionVM = nullptr;
    BoundInventoryVM = nullptr;
}

void UMythicCharacterPageWidget::HandleBagFieldChanged(UObject *Object, UE::FieldNotification::FFieldId FieldId) {
    RefreshBagHeader();
}

void UMythicCharacterPageWidget::RefreshBagHeader() {
    UInventoryVM *VM = BoundInventoryVM.Get();
    UInventoryTabVM *Tab = BoundSelectionVM.IsValid() ? BoundSelectionVM->GetSelectedTabVM() : nullptr;
    if (!Tab && VM) {
        for (UInventoryTabVM *Candidate : VM->InventoryTabs) {
            if (Candidate) {
                Tab = Candidate;
                break;
            }
        }
    }
    if (!Tab) {
        if (BagEmptyState) {
            BagEmptyState->SetVisibility(ESlateVisibility::Collapsed);
        }
        return;
    }

    int32 Occupied = 0;
    const TArray<TObjectPtr<UItemSlotVM>> Slots = Tab->GetSlots();
    for (const UItemSlotVM *SlotVM : Slots) {
        if (SlotVM && (SlotVM->GetQuantity() > 0 || SlotVM->GetIcon() != nullptr)) {
            ++Occupied;
        }
    }

    if (BagHeader) {
        BagHeader->SetHeader(Tab->GetTabName(),
                             FText::Format(NSLOCTEXT("Mythic", "BagCapacity", "{0} / {1}"),
                                           FText::AsNumber(Occupied), FText::AsNumber(Slots.Num())),
                             Tab->GetTabIcon());
    }
    // The all-capacity grid is its own empty state; the prose line never earns space on this page.
    if (BagEmptyState) {
        BagEmptyState->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicCharacterPageWidget::CycleBagCategoryForward() {
    CycleBagCategory(1);
}

void UMythicCharacterPageWidget::CycleBagCategoryBack() {
    CycleBagCategory(-1);
}

void UMythicCharacterPageWidget::CycleBagCategory(int32 Direction) {
    UInventoryVM *VM = BoundInventoryVM.Get();
    UInventorySelectionVM *Selection = BoundSelectionVM.Get();
    if (!VM || !Selection) {
        return;
    }
    TArray<UInventoryTabVM *> Tabs;
    for (UInventoryTabVM *Tab : VM->InventoryTabs) {
        if (Tab) {
            Tabs.Add(Tab);
        }
    }
    if (Tabs.Num() == 0) {
        return;
    }
    const int32 Current = Tabs.IndexOfByKey(Selection->GetSelectedTabVM());
    const int32 Next = Current == INDEX_NONE
                           ? (Direction >= 0 ? 0 : Tabs.Num() - 1)
                           : (Current + Direction + Tabs.Num()) % Tabs.Num();
    // Through the setter so FieldNotify fires and every bound surface re-filters.
    Selection->SetSelectedTabVM(Tabs[Next]);
}

void UMythicCharacterPageWidget::BuildSockets() {
    if (!SocketStrip || Sockets.Num() > 0 || !GetOwningPlayer()) {
        return;
    }
    if (!SocketClass) {
        UE_LOG(Myth, Warning, TEXT("Runes: %s has no SocketClass; the socket strip stays empty."), *GetName());
        return;
    }
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();

    if (SocketHeaderClass) {
        SocketHeader = CreateWidget<UMythicSectionHeader>(GetOwningPlayer(), SocketHeaderClass);
        if (SocketHeader) {
            SocketHeader->SetHeader(NSLOCTEXT("Mythic", "SocketStripHeading", "Runes"), SocketCountText(),
                                    SocketEmblem.LoadSynchronous());
            SocketHeader->SetVisibility(ESlateVisibility::HitTestInvisible);
            UPanelWidget *HeaderHome = SocketHeaderHost ? SocketHeaderHost.Get() : SocketStrip.Get();
            if (UHorizontalBoxSlot *HeaderSlot = Cast<UHorizontalBoxSlot>(HeaderHome->AddChild(SocketHeader))) {
                HeaderSlot->SetVerticalAlignment(VAlign_Center);
                HeaderSlot->SetPadding(FMargin(0.0f, 0.0f, Style.SpaceL, 0.0f));
            }
            else if (UVerticalBoxSlot *StackSlot = Cast<UVerticalBoxSlot>(SocketHeader->Slot)) {
                StackSlot->SetHorizontalAlignment(HAlign_Fill);
                StackSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, Style.SectionHeadingGap));
            }
        }
    }

    for (int32 i = 0; i < FMath::Clamp(SocketCount, 1, 8); ++i) {
        UMythicRuneSocketWidget *Widget = CreateWidget<UMythicRuneSocketWidget>(GetOwningPlayer(), SocketClass);
        if (!Widget) {
            continue;
        }
        FMythicRuneSocket Socket;
        Socket.SlotIndex = i;
        Socket.Widget = Widget;
        Widget->SetSlotIndex(i);
        Widget->SetInteractive(true);
        Widget->OnPressed.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleSocketPressed);
        Widget->OnAltPressed.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleSocketAltPressed);
        Widget->OnFocusChanged.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleSocketFocusChanged);
        Widget->OnHoverChanged.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleSocketHoverChanged);

        if (SocketTooltipClass) {
            Socket.Tip = CreateWidget<UUserWidget>(Widget, SocketTooltipClass);
            if (Socket.Tip) {
                Widget->SetToolTip(Socket.Tip);
            }
        }

        if (UHorizontalBoxSlot *CellSlot = Cast<UHorizontalBoxSlot>(SocketStrip->AddChild(Widget))) {
            CellSlot->SetVerticalAlignment(VAlign_Center);
            CellSlot->SetPadding(FMargin(i == 0 ? 0.0f : Style.SpaceS, 0.0f, 0.0f, 0.0f));
        }
        Sockets.Add(Socket);
    }
    bSocketsDrawn = false;
    RefreshSockets();
}

void UMythicCharacterPageWidget::RefreshSockets() {
    const UMythicRuneComponent *Runes = FindRuneComponent();

    for (FMythicRuneSocket &Socket : Sockets) {
        if (!Socket.Widget) {
            continue;
        }
        const bool bUnlocked = Runes && Runes->IsSlotUnlocked(Socket.SlotIndex);
        const UMythicRuneDefinition *Worn = Runes ? Runes->GetRuneInSlot(Socket.SlotIndex) : nullptr;
        const FSoftObjectPath Now = Worn ? FSoftObjectPath(Worn) : FSoftObjectPath();

        const EMythicRuneSocketState State = !bUnlocked ? EMythicRuneSocketState::Sealed
                                             : Worn      ? EMythicRuneSocketState::Filled
                                                         : EMythicRuneSocketState::Empty;
        Socket.Widget->SetState(State, Worn ? ResolveRuneIcon(Worn) : nullptr, RuneCategoryColour(Worn));

        // The delegate carries no payload, so the motion keys off what changed since the last draw. Host and
        // client both go through here, so both see the same landing.
        if (bSocketsDrawn) {
            if (bUnlocked && !Socket.bLastUnlocked) {
                Socket.Widget->PlayUnseal();
            }
            if (Now != Socket.LastDrawn) {
                if (Now.IsValid()) {
                    Socket.Widget->PlayLand();
                }
                else if (Socket.LastDrawn.IsValid()) {
                    Socket.Widget->PlayUnland();
                }
            }
        }
        Socket.LastDrawn = Now;
        Socket.bLastUnlocked = bUnlocked;

        FText Line;
        switch (State) {
        case EMythicRuneSocketState::Sealed: {
            FText Deed;
            Line = SealedSocketLine(Socket.SlotIndex, Deed);
            break;
        }
        case EMythicRuneSocketState::Empty:
            Line = NSLOCTEXT("Mythic", "SocketEmptyTip", "Empty socket - choose a rune");
            break;
        case EMythicRuneSocketState::Filled:
            Line = FText::Format(NSLOCTEXT("Mythic", "SocketFilledTip", "{0}\n{1}"), Worn->Name,
                                 UMythicRuneDescriber::DescribeBehaviour(Worn, Runes));
            break;
        }
        SetSocketTip(Socket, Line);
    }
    bSocketsDrawn = Sockets.Num() > 0;

    if (FocusedSocket == INDEX_NONE) {
        RestoreSocketHeader();
    }
}

void UMythicCharacterPageWidget::SetSocketTip(const FMythicRuneSocket &Socket, const FText &Line) {
    if (!Socket.Tip) {
        return;
    }
    UWidget *Target = Socket.Tip->GetWidgetFromName(SocketTooltipTextName);
    if (URichTextBlock *Rich = Cast<URichTextBlock>(Target)) {
        Rich->SetText(Line);
    }
    else if (UTextBlock *Text = Cast<UTextBlock>(Target)) {
        // A plain block would print the <Roll> markup the describer emits, so it gets the words alone.
        Text->SetText(CharacterPage_PlainText(Line));
    }
}

FText UMythicCharacterPageWidget::SealedSocketLine(int32 SlotIndex, FText &OutDeedName) const {
    const UMythicValuesSettings *Settings = GetDefault<UMythicValuesSettings>();
    const UMythicUnlockRuleSet *Rules = Settings ? Settings->DefaultUnlockRuleSet.LoadSynchronous() : nullptr;
    const UMythicAchievementSet *Deeds = Settings ? Settings->DefaultAchievementSet.LoadSynchronous() : nullptr;
    return UMythicRuneDescriber::DescribeSealedSocket(SlotIndex, Rules, Deeds, OutDeedName);
}

UTexture2D *UMythicCharacterPageWidget::ResolveRuneIcon(const UMythicRuneDefinition *Rune) const {
    if (!Rune) {
        return nullptr;
    }
    if (RunePicker) {
        if (UTexture2D *Preloaded = RunePicker->FindPreloadedIcon(Rune)) {
            return Preloaded;
        }
    }
    return Rune->Icon.LoadSynchronous();
}

FText UMythicCharacterPageWidget::SocketCountText() const {
    const UMythicRuneComponent *Runes = FindRuneComponent();
    const int32 Open = Runes ? Runes->GetUnlockedSlots() : 0;
    int32 WornCount = 0;
    for (int32 SocketIndex = 0; SocketIndex < Open; ++SocketIndex) {
        WornCount += Runes->GetRuneInSlot(SocketIndex) ? 1 : 0;
    }
    return FText::Format(NSLOCTEXT("Mythic", "SocketCount", "{0} / {1} sockets"), FText::AsNumber(WornCount),
                         FText::AsNumber(Open));
}

void UMythicCharacterPageWidget::SetSocketHeaderTrailing(const FText &Trailing) {
    if (SocketHeader) {
        SocketHeader->SetHeader(NSLOCTEXT("Mythic", "SocketStripHeading", "Runes"), Trailing,
                                SocketEmblem.LoadSynchronous());
    }
}

void UMythicCharacterPageWidget::RestoreSocketHeader() {
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RefusalNoticeTimer);
    }
    SetSocketHeaderTrailing(SocketCountText());
}

FLinearColor UMythicCharacterPageWidget::RuneCategoryColour(const UMythicRuneDefinition *Rune) const {
    if (Rune) {
        for (const FMythicRuneCategoryColour &Entry : RuneCategoryColours) {
            if (Entry.Category.IsValid() && Rune->CategoryTags.HasTag(Entry.Category)) {
                return Entry.Colour;
            }
        }
    }
    return FLinearColor::White;
}

UMythicRuneSocketWidget *UMythicCharacterPageWidget::GetSocketWidget(int32 SlotIndex) const {
    return Sockets.IsValidIndex(SlotIndex) ? Sockets[SlotIndex].Widget.Get() : nullptr;
}

UMythicRuneComponent *UMythicCharacterPageWidget::FindRuneComponent() const {
    const APlayerController *PC = GetOwningPlayer();
    const AMythicPlayerState *PS = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    return PS ? PS->GetRuneComponent() : nullptr;
}

void UMythicCharacterPageWidget::BindRunes() {
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (!Runes) {
        return;
    }
    if (BoundRunes.IsValid() && BoundRunes.Get() != Runes) {
        UnbindRunes();
    }
    Runes->OnRunesChanged.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleRunesChanged);
    Runes->OnRuneRefused.AddUniqueDynamic(this, &UMythicCharacterPageWidget::HandleRuneRefused);
    BoundRunes = Runes;
}

void UMythicCharacterPageWidget::UnbindRunes() {
    if (UMythicRuneComponent *Runes = BoundRunes.Get()) {
        Runes->OnRunesChanged.RemoveDynamic(this, &UMythicCharacterPageWidget::HandleRunesChanged);
        Runes->OnRuneRefused.RemoveDynamic(this, &UMythicCharacterPageWidget::HandleRuneRefused);
    }
    BoundRunes.Reset();
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RefusalNoticeTimer);
    }
}

void UMythicCharacterPageWidget::HandleRunesChanged() {
    RefreshSockets();
}

void UMythicCharacterPageWidget::HandleRuneRefused(int32 SlotIndex, EMythicRuneRefusal Reason) {
    if (UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex)) {
        Socket->PlayRefuse();
    }
    SetSocketHeaderTrailing(UMythicRuneComponent::DescribeRefusal(Reason, INDEX_NONE));
    if (const UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimer(
            RefusalNoticeTimer,
            FTimerDelegate::CreateUObject(this, &UMythicCharacterPageWidget::RestoreSocketHeader),
            RefusalNoticeSeconds, false);
    }
}

void UMythicCharacterPageWidget::HandleSocketPressed(int32 SlotIndex) {
    UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex);
    if (!Socket) {
        return;
    }
    // A sealed socket answers the click with the deed that opens it, never with silence.
    if (Socket->GetState() == EMythicRuneSocketState::Sealed) {
        Socket->PlayRefuse();
        FText Deed;
        SealedSocketLine(SlotIndex, Deed);
        SetSocketHeaderTrailing(FText::Format(NSLOCTEXT("Mythic", "SocketSealedTrailing", "Sealed - earn {0}"), Deed));
        return;
    }
    LastOpenedSocket = SlotIndex;
    OpenSocketPicker(SlotIndex);
}

void UMythicCharacterPageWidget::HandleSocketAltPressed(int32 SlotIndex) {
    UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex);
    UMythicRuneComponent *Runes = FindRuneComponent();
    if (!Socket || !Runes || Socket->GetState() != EMythicRuneSocketState::Filled) {
        return;
    }
    // A request, not the decision: the strip redraws from OnRunesChanged when the server answers.
    Runes->ServerUnequipRune(SlotIndex);
}

void UMythicCharacterPageWidget::HandleSocketFocusChanged(int32 SlotIndex, bool bOn) {
    if (bOn) {
        FocusedSocket = SlotIndex;
    }
    else if (FocusedSocket == SlotIndex) {
        FocusedSocket = INDEX_NONE;
    }
    HandleSocketHoverChanged(SlotIndex, bOn);
}

void UMythicCharacterPageWidget::HandleSocketHoverChanged(int32 SlotIndex, bool bOn) {
    UMythicRuneSocketWidget *Socket = GetSocketWidget(SlotIndex);
    if (!Socket) {
        return;
    }
    // Tooltips are mouse-only, so the header trailing is how a pad reads the deed behind a sealed socket.
    if (bOn && Socket->GetState() == EMythicRuneSocketState::Sealed) {
        FText Deed;
        SealedSocketLine(SlotIndex, Deed);
        SetSocketHeaderTrailing(FText::Format(NSLOCTEXT("Mythic", "SocketSealedTrailing", "Sealed - earn {0}"), Deed));
        return;
    }
    if (!bOn && !RefusalNoticeTimer.IsValid()) {
        RestoreSocketHeader();
    }
}

void UMythicCharacterPageWidget::OpenSocketPicker(int32 SlotIndex) {
    LastOpenedAbilitySocket=INDEX_NONE;
    if (!RunePicker) {
        UE_LOG(Myth, Warning, TEXT("Runes: socket %d has no rune picker to open."), SlotIndex);
        return;
    }
    RunePicker->ConfigureMenuDismissAction();
    RunePicker->OpenForSlot(SlotIndex, this);
}

void UMythicCharacterPageWidget::OpenAppearance() {
    if (IsMutationPending() || !GetOwningPlayer()) return;
    CloseInventoryModal(false);
    if (!AppearanceEditor) AppearanceEditor=CreateWidget<UMythicAppearanceWidget>(GetOwningPlayer(),UMythicAppearanceWidget::StaticClass());
    if (AppearanceEditor) AppearanceEditor->Open(this,CustomizeButton);
}
