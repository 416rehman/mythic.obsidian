
#include "UI/Settings/MythicSettingsScreenBase.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Controls/MythicControlsPage.h"
#include "Input/MythicControlsComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "UI/MythicTags_UI.h"
#include "Player/MythicLocalPlayer.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Input/CommonUIInputTypes.h"
#include "CommonActionWidget.h"

#include "Groups/CommonButtonGroupBase.h"
#include "InputAction.h"
#include "InputMappingContext.h"

#include "Blueprint/WidgetTree.h"
#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "ICommonInputModule.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Mythic/Mythic.h"
#include "Player/MythicPlayerState.h"
#include "TimerManager.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UObject/ConstructorHelpers.h"

UMythicSettingsScreenBase::UMythicSettingsScreenBase(const FObjectInitializer &ObjectInitializer)
    : Super(ObjectInitializer) {
    static const ConstructorHelpers::FObjectFinder<UInputMappingContext> CategoryMapping(
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IMC_UI_Categories.IMC_UI_Categories"));
    static const ConstructorHelpers::FObjectFinder<UInputAction> PreviousAction(
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IA_UI_PreviousCategory.IA_UI_PreviousCategory"));
    static const ConstructorHelpers::FObjectFinder<UInputAction> NextAction(
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IA_UI_NextCategory.IA_UI_NextCategory"));
    InputMapping = CategoryMapping.Object;
    // Menu inputs must win over the remappable gameplay context, including Interact on gamepad X.
    InputMappingPriority = 1100;
    PreviousCategoryAction = PreviousAction.Object;
    NextCategoryAction = NextAction.Object;
}

bool UMythicSettingsScreenBase::IsReadingBindings() const {
    return bControlsFocusHelp && ActiveCategory == ControlsCategory && ControlsPage;
}

void UMythicSettingsScreenBase::HandleApplyAction() {
    if (IsReadingBindings()) {
        ControlsPage->AskToClear();
        return;
    }
    if (Draft->HasStagedChanges()) {
        ApplyAndSave();
    }
}

void UMythicSettingsScreenBase::HandleRestoreDefaultsAction() {
    if (IsReadingBindings()) {
        ControlsPage->RestoreKey();
        return;
    }
    if (Draft->HasNonDefaultValues(GetCatalog())) {
        RestoreDefaults();
    }
}

void UMythicSettingsScreenBase::HandleBackAction() {
    if (TryHandleNestedBackAction()) return;
    DeactivateWidget();
}

UMythicSettingsCatalog *UMythicSettingsScreenBase::GetCatalog() const {
    if (TitleCatalog) return TitleCatalog;
    return Catalog.IsNull() ? nullptr : Catalog.LoadSynchronous();
}

TArray<FMythicSettingCategory> UMythicSettingsScreenBase::GetCategories() const {
    const UMythicSettingsCatalog *Loaded = GetCatalog();
    return Loaded ? Loaded->Categories : TArray<FMythicSettingCategory>();
}

void UMythicSettingsScreenBase::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(GetOwningLocalPlayer());
    if (!Draft) return;
    if (const UWorld *World = GetWorld(); World && !UMythicAuthorityWorldSubsystem::IsPlayMap(*World)) {
        if (const auto *Loaded = GetCatalog()) TitleCatalog = Loaded->CreatePersonalView(this);
    }
    // Resolve the scroll host through the bound content instead of a designer widget name.
    for (UWidget *Host : {RowList.Get(), LensRows.Get()}) {
        for (UWidget *Parent = Host; Parent; Parent = Parent->GetParent()) {
            if (auto *Scroll = Cast<UScrollBox>(Parent)) {
                Scroll->SetScrollWhenFocusChanges(EScrollWhenFocusChanges::AnimatedScroll);
                Scroll->SetNavigationDestination(EDescendantScrollDestination::IntoView);
                break;
            }
        }
    }
    BuildScreen();
}

void UMythicSettingsScreenBase::NativeOnActivated() {
    bLeavingSettings=false;
    if (!Draft) {
        Super::NativeOnActivated();
        DeactivateWidget();
        return;
    }
    Draft->RevertStaged();
    ResizeHandle = FViewport::ViewportResizedEvent.AddUObject(this, &ThisClass::OnViewportResized);
    if (auto *Settings = UMythicUserSettings::Get()) {
        InterfaceHandle = Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::RequestFocusInView);
    }
    SessionBindRetries = 0;
    // Built before Super, because activation drives the first focus pass and a screen whose rows do not
    // exist yet focuses nothing and never gets asked again.
    BuildScreen();
    ApplyCategoryVisibility();
    Super::NativeOnActivated();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);

    // This widget instance can be popped and pushed repeatedly without being destroyed. Activation owns
    // these handles, so clean up any stale pair before registering the new routing epoch.
    ReleaseActionBindings();

    BindCategoryActions();

    if (UInputAction *Apply = ApplyInputAction.LoadSynchronous()) {
        FInputActionExecutedDelegate OnApply;
        OnApply.BindDynamic(this, &UMythicSettingsScreenBase::HandleApplyAction);
        RegisterInputActionBinding(Apply, IE_Pressed, OnApply, /*ShowInActionBar*/ false, ApplyBinding);
    }
    if (UInputAction *Restore = RestoreDefaultsInputAction.LoadSynchronous()) {
        FInputActionExecutedDelegate OnRestore;
        OnRestore.BindDynamic(this, &UMythicSettingsScreenBase::HandleRestoreDefaultsAction);
        RegisterInputActionBinding(Restore, IE_Pressed, OnRestore, /*ShowInActionBar*/ false, RestoreBinding);
    }
    BuildActionBar();
    if (ApplyButton) {
        ApplyButton->SetRepresentedAction(ApplyBinding.Handle);
    }
    if (ResetButton) {
        ResetButton->SetRepresentedAction(RestoreBinding.Handle);
    }
    if (BackButton) {
        // CommonActivatableWidget already owns the canonical Back binding. The visible control uses that
        // same lifecycle for keyboard/gamepad, while its click delegate provides the mouse path. Creating
        // another UI binding for the same action makes CommonUI reject one as a duplicate.
        BackButton->SetGlyphEnhancedAction(ICommonInputModule::GetSettings().GetEnhancedInputBackAction());
    }
    BindSessionRules();
    // The rows were built at initialisation with no session context, so every session row drew read-only.
    RefreshRows();

    UE_LOG(Myth, Log, TEXT("Settings activated: apply %s/%s, restore %s/%s"),
           ApplyInputAction.IsNull() ? TEXT("UNSET") : TEXT("ok"),
           ApplyBinding.Handle.IsValid() ? TEXT("ok") : TEXT("INVALID"),
           RestoreDefaultsInputAction.IsNull() ? TEXT("UNSET") : TEXT("ok"),
           RestoreBinding.Handle.IsValid() ? TEXT("ok") : TEXT("INVALID"));
}

void UMythicSettingsScreenBase::BuildScreen() {
    if (bScreenBuilt || !RowList) {
        return;
    }
    const UMythicSettingsCatalog *Loaded = GetCatalog();
    if (!Loaded) {
        return;
    }
    bScreenBuilt = true;
    FMythicActionRim::Attach(*PreviousTabCue);
    FMythicActionRim::Attach(*NextTabCue);

    const TArray<FMythicSettingCategory> Cats = GetCategories();
    for (int32 CatIndex = 0; CatIndex < Cats.Num(); ++CatIndex) {
        if (Rail && TabButtonClass) {
            if (!RailGroup) {
                RailGroup = NewObject<UCommonButtonGroupBase>(this);
                RailGroup->SetSelectionRequired(true);
            }
            auto *Button = WidgetTree->ConstructWidget<UMythicJourneyButton>(TabButtonClass);
            Button->SetChoice(Cats[CatIndex].Label, Cats[CatIndex].Print);
            Button->SetIsSelectable(true);
            Button->OnClicked().AddUObject(this, &UMythicSettingsScreenBase::HandleTabClicked, CatIndex);
            Rail->AddChild(Button);
            RailGroup->AddWidget(Button);
            TabButtons.Add(Button);
        }

        // Use the world behind the lens controls when the player has a pawn. Title settings retain the help column.
        if (LensRows && GetOwningPlayerPawn() && Cats[CatIndex].Id == SETTINGS_CATEGORY_CAMERA) {
            PreviewCategory = CatIndex;
        }
        UVerticalBox *Container;
        if (Cats[CatIndex].Id == SETTINGS_CATEGORY_CONTROLS) {
            ControlsCategory = CatIndex;
            auto *Player = GetOwningPlayer();
            ControlsPage->InitializeControls(Player ? Player->FindComponentByClass<UMythicControlsComponent>() : nullptr);
            ControlsPage->OnCaptureStateChanged.AddUObject(this, &ThisClass::HandleControlsCapture);
            ControlsPage->OnFocusHelp.AddUObject(this, &ThisClass::HandleControlsFocusHelp);
            ControlsPage->OnSaveNoteChanged.BindUObject(this, &ThisClass::HandleBindingSaveNote);
            Container = ControlsPage->GetSettingsColumn();
        } else {
            Container = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
            (CatIndex == PreviewCategory ? LensRows : RowList)->AddChild(Container);
        }
        CategoryContainers.Add(Container);
        const TArray<FMythicSettingDefinition> CatRows = GetRowsForCategory(CatIndex);

        for (const FMythicSettingDefinition &Def : CatRows) {
            if (CatIndex==ControlsCategory && Def.Control==EMythicSettingControl::Keybind) continue;
            UVerticalBox *Column = Container;
            const TSubclassOf<UMythicSettingRowBase> RowClass =
                IsGroupHeading(Def) ? GroupHeadingClass : GetRowClassFor(Def.Control);
            if (!RowClass) {
                continue;
            }
            UMythicSettingRowBase *Row = WidgetTree->ConstructWidget<UMythicSettingRowBase>(RowClass);
            Row->SetDefinition(Def, this, Draft);
            if (Def.Source == EMythicSettingSource::SessionRule) {
                SessionRows.Add(Row);
            }
            UPanelSlot *Added = Column->AddChild(Row);
            if (UVerticalBoxSlot *VSlot = Cast<UVerticalBoxSlot>(Added)) {
                const bool bHeading = IsGroupHeading(Def);
                const bool bFirst = Column->GetChildrenCount() <= 1;
                const UMythicUIStyleSettings &S = FMythicUIStyle::Get();
                VSlot->SetPadding(FMargin(0.0f, (bHeading && !bFirst) ? S.SectionGap : 0.0f,
                                          0.0f, bHeading ? S.SectionHeadingGap : 0.0f));
            }
        }
    }

    ApplyCategoryVisibility();
}

void UMythicSettingsScreenBase::PushChrome() {
    bPendingApply = Draft->HasStagedChanges();
    const bool bControlHelp=bControlsFocusHelp && ActiveCategory==ControlsCategory;
    const bool bHasFocus = !FocusedRow.Label.IsEmpty();
    const bool bReadOnly = bHasFocus && !bControlHelp && FocusedRow.Source == EMythicSettingSource::SessionRule
        && !Draft->IsSettingAvailable(FocusedRow);
    if (LensHelp && ActiveCategory == PreviewCategory) LensHelp->SetText(FocusedRow.Description);
    if (Text_DetailTitle) {
        Text_DetailTitle->SetText(bControlHelp ? ControlsFocusTitle : (bHasFocus ? FocusedRow.Label : FText::GetEmpty()));
    }
    if (Text_DetailBody) {
        FText Detail = bControlHelp ? ControlsFocusBody : (bHasFocus ? FocusedRow.Description : EmptyDetailHint);
        if (!bControlHelp && bHasFocus && Draft->IsPartySuspended(FocusedRow)) {
            const FText Hint = bReadOnly
                ? NSLOCTEXT("Mythic", "GuestPartyAfterPvP", "Shared Party will be {0} when Player vs Player ends.")
                : NSLOCTEXT("Mythic", "PartyAfterPvP", "Turn off Player vs Player to change this rule. Shared Party will be {0}.");
            Detail = FText::Format(Hint, Draft->GetDisplayText(FocusedRow));
        }
        if (bReadOnly && bPendingApply) {
            Detail = FText::Format(NSLOCTEXT("Mythic", "PersonalPending", "{0}\n\n{1}"), Detail, SessionReadOnlyHint);
        }
        Text_DetailBody->SetText(Detail);
    }
    if (Text_Status) {
        const bool bBindings = ControlsPage && ActiveCategory == ControlsCategory;
        const bool bRecording = bBindings && ControlsPage->IsCapturing();
        const bool bSaveNote = bBindings && !ControlsPage->GetSaveNote().IsEmpty();
        FText Note = bSaveNote ? ControlsPage->GetSaveNote() : PendingApplyHint;
        if (bReadOnly) Note = bPendingApply
            ? NSLOCTEXT("Mythic", "GuestEdits", "Your personal settings have unapplied changes.")
            : SessionReadOnlyHint;
        Text_Status->SetText(Note);
        UMythicUIManagerSubsystem::Transition(Text_Status, !bRecording && (bSaveNote || bReadOnly || bPendingApply)
            ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }

    RefreshActionBar();
}

UMythicBoundActionButton *UMythicSettingsScreenBase::CreateActionButton(
    TSubclassOf<UCommonButtonStyle> StyleClass) {
    if (!ActionBar) {
        return nullptr;
    }

    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    UClass *ButtonClass = Style.ActionButtonClass.IsNull()
                              ? nullptr
                              : Style.ActionButtonClass.LoadSynchronous();
    if (!ButtonClass || !ButtonClass->IsChildOf(UMythicBoundActionButton::StaticClass())) {
        UE_LOG(Myth, Error,
               TEXT("Settings footer requires ActionButtonClass to derive from UMythicBoundActionButton"));
        return nullptr;
    }

    UMythicBoundActionButton *Button =
        WidgetTree->ConstructWidget<UMythicBoundActionButton>(ButtonClass);
    if (!Button) {
        return nullptr;
    }

    if (StyleClass) {
        Button->SetStyle(StyleClass);
    }
    Button->SetMinDimensions(FMath::RoundToInt(Style.ActionButtonMinWidth),
                             FMath::RoundToInt(Style.ActionButtonMinHeight));
    Button->SetIsSelectable(false);
    Button->SetShouldSelectUponReceivingFocus(false);
    Button->bNavigateToNextWidgetOnDisable = true;

    // Clear and Default key come and go as focus moves. Keep Back still under the pointer.
    auto *Room = WidgetTree->ConstructWidget<USizeBox>();
    Room->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    Room->SetMinDesiredWidth(Style.ActionButtonMinWidth);
    Room->SetContent(Button);
    if (UPanelSlot *Added = ActionBar->AddChild(Room)) {
        if (UHorizontalBoxSlot *FooterSlot = Cast<UHorizontalBoxSlot>(Added)) {
            FooterSlot->SetVerticalAlignment(VAlign_Center);
            FooterSlot->SetPadding(
                FMargin(ActionBar->GetChildrenCount() > 1 ? Style.ActionButtonGap : 0.0f,
                        0.0f, 0.0f, 0.0f));
        }
    }
    // Constructing the Blueprint child applies its designer defaults. Select interactive mode only after
    // insertion so the prompt-only default cannot overwrite this screen-local button's hit-test state.
    Button->SetActionBarPromptOnly(false);
    return Button;
}

void UMythicSettingsScreenBase::BuildActionBar() {
    if (!ActionBar) {
        return;
    }

    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    if (!BackButton) {
        BackButton = CreateActionButton(Style.QuietActionButtonStyle.LoadSynchronous());
        if (BackButton) {
            BackButton->OnClicked().AddUObject(this, &UMythicSettingsScreenBase::HandleBackAction);
        }
    }
    if (!ResetButton) {
        ResetButton = CreateActionButton(Style.SecondaryActionButtonStyle.LoadSynchronous());
    }
    if (!ApplyButton) {
        ApplyButton = CreateActionButton(Style.PrimaryActionButtonStyle.LoadSynchronous());
    }
}

void UMythicSettingsScreenBase::RefreshActionBar() {
    if (!ResetButton && !BackButton && !ApplyButton) {
        return;
    }

    const bool bPending = Draft->HasStagedChanges();
    const bool bKey = IsReadingBindings();
    const bool bCanApply = bKey ? ControlsPage->CanClearKey() : bPending;
    const bool bGuest = !bKey && FocusedRow.Source == EMythicSettingSource::SessionRule && !Draft->IsSettingAvailable(FocusedRow);
    const bool bCanReset = bKey ? ControlsPage->CanRestoreKey() : Draft->HasNonDefaultValues(GetCatalog());
    bPendingApply = bPending;

    if (ResetButton) {
        ResetButton->SetLabelOverride(bKey ? NSLOCTEXT("Mythic", "RestoreOneKey", "Default key")
            : bGuest ? NSLOCTEXT("Mythic", "LocalDefaults", "My defaults") : DefaultsLabel);
        ResetButton->SetIsEnabled(bCanReset);
        UMythicUIManagerSubsystem::Transition(ResetButton, bKey && !bCanReset ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
        ResetButton->SetToolTipText(bKey
            ? NSLOCTEXT("Mythic", "ReturnBinding", "Review the original key for this action.")
            : NSLOCTEXT("MythicSettings", "ResetTooltip",
                      "Preview the default settings. Choose Apply to keep them or Discard to go back."));
    }
    if (BackButton) {
        BackButton->SetLabelOverride(bPending ? CancelLabel : BackLabel);
        BackButton->FitAlternateLabel(bPending ? BackLabel : CancelLabel);
        BackButton->SetIsEnabled(true);
        BackButton->SetToolTipText(
            bPending
                ? NSLOCTEXT("MythicSettings", "CancelTooltip", "Discard every unapplied change and go back.")
                : NSLOCTEXT("MythicSettings", "BackTooltip", "Return to the previous screen."));
    }
    if (ApplyButton) {
        ApplyButton->SetLabelOverride(bKey ? NSLOCTEXT("Mythic", "BindClear", "Clear")
            : bGuest ? NSLOCTEXT("Mythic", "LocalApply", "Apply mine") : ApplyLabel);
        ApplyButton->SetIsEnabled(bCanApply);
        UMythicUIManagerSubsystem::Transition(ApplyButton, bKey && !bCanApply ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
        ApplyButton->SetToolTipText(bKey
            ? NSLOCTEXT("Mythic", "RemoveBinding", "Choose whether to remove this key.")
            : bPending
                ? NSLOCTEXT("MythicSettings", "ApplyTooltip", "Apply and save every staged setting.")
                : NSLOCTEXT("MythicSettings", "ApplyDisabledTooltip", "No unapplied changes."));
    }

    TArray<UMythicBoundActionButton *> EnabledButtons;
    if (BackButton) {
        EnabledButtons.Add(BackButton);
    }
    if (ResetButton && ResetButton->GetIsEnabled()) {
        EnabledButtons.Add(ResetButton);
    }
    if (ApplyButton && ApplyButton->GetIsEnabled()) {
        EnabledButtons.Add(ApplyButton);
    }
    for (int32 Index = 0; Index < EnabledButtons.Num(); ++Index) {
        UMythicBoundActionButton *Button = EnabledButtons[Index];
        if (Index > 0) Button->SetNavigationRuleExplicit(EUINavigation::Left, EnabledButtons[Index - 1]);
        else Button->SetNavigationRuleBase(EUINavigation::Left, EUINavigationRule::Stop);
        if (Index + 1 < EnabledButtons.Num()) Button->SetNavigationRuleExplicit(EUINavigation::Right, EnabledButtons[Index + 1]);
        else Button->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Stop);
        Button->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
    }

    UMythicSettingRowBase *LastSetting = nullptr;
    for (int32 Index = ActiveRows.Num() - 1; Index >= 0; --Index) {
        if (ActiveRows[Index] && ActiveRows[Index]->GetIsEnabled() && ActiveRows[Index]->IsVisible()
            && !IsGroupHeading(ActiveRows[Index]->GetDefinition())) {
            LastSetting = ActiveRows[Index];
            break;
        }
    }
    UWidget *FooterTarget = bPending && ApplyButton && ApplyButton->GetIsEnabled() ? static_cast<UWidget *>(ApplyButton.Get())
                                                    : static_cast<UWidget *>(BackButton.Get());
    if (LastSetting && FooterTarget) {
        LastSetting->SetNavigationRuleExplicit(EUINavigation::Down, FooterTarget);
        for (UMythicBoundActionButton *Button : EnabledButtons) {
            Button->SetNavigationRuleExplicit(EUINavigation::Up, LastSetting);
        }
    }
}

void UMythicSettingsScreenBase::UpdateCameraPreview(bool bPreview) const {
    auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    if (!Local) return;
    const auto *Washes = Cast<UHorizontalBox>(CameraWashes);
    if (!bPreview || !Washes || Washes->GetChildrenCount() < 3) {
        Local->SetCameraPreview(*this, false);
        return;
    }
    const auto Width = [Washes](int32 Index) {
        return CastChecked<UHorizontalBoxSlot>(Washes->GetChildAt(Index)->Slot)->GetSize().Value;
    };
    const int32 Last = Washes->GetChildrenCount() - 1;
    float Total = 0.f;
    for (int32 Index = 0; Index <= Last; ++Index) Total += Width(Index);
    const bool bEyes = FocusedRow.SourceName == UMythicUserSettings::FirstPersonLensKey();
    if (Total > 0.f) {
        Local->SetCameraPreview(*this, true, bEyes, FVector2D(Width(0), Width(Last)) / Total, ActionBar);
    } else {
        Local->SetCameraPreview(*this, false);
    }
}

void UMythicSettingsScreenBase::ApplyCategoryVisibility() {
    const bool bPreview = PreviewCategory != INDEX_NONE && ActiveCategory == PreviewCategory;
    UpdateCameraPreview(bPreview);
    const auto Show = [](UWidget *Panel, bool bVisible, ESlateVisibility Visible) {
        UMythicUIManagerSubsystem::Transition(Panel, bVisible ? Visible : ESlateVisibility::Collapsed);
    };
    Show(Backdrop, !bPreview, ESlateVisibility::HitTestInvisible);
    Show(CameraWashes, bPreview, ESlateVisibility::HitTestInvisible);
    Show(LensHelp, bPreview, ESlateVisibility::HitTestInvisible);
    Show(StandardColumns, !bPreview, ESlateVisibility::SelfHitTestInvisible);
    Show(CameraColumns, bPreview, ESlateVisibility::SelfHitTestInvisible);
    bControlsFocusHelp = ActiveCategory == ControlsCategory;
    Show(ListScroll, !bControlsFocusHelp, ESlateVisibility::Visible);
    Show(ControlsPage, bControlsFocusHelp, ESlateVisibility::SelfHitTestInvisible);
    ControlsFocusTitle=NSLOCTEXT("Mythic","ControlsFocusTitle","Bindings");
    ControlsFocusBody=NSLOCTEXT("Mythic","ControlsFocusHint","Choose a keyboard or controller binding. Review changes before applying them.");
    ActiveRows.Reset();
    for (int32 Index = 0; Index < CategoryContainers.Num(); ++Index) {
        UPanelWidget *Container = CategoryContainers[Index];
        if (!Container) {
            continue;
        }
        const bool bActive = Index == ActiveCategory;
        // Collapsed, not Hidden: Hidden still walks every child during the Slate pre-pass to compute
        // geometry nothing will draw.
        Container->SetVisibility(bActive ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
        if (!bActive) {
            continue;
        }
        // The current full-width layout stores rows directly in the category container. Retain support
        // for one nested panel as well so a future alternate layout does not silently lose focus routing.
        for (UWidget *Child : Container->GetAllChildren()) {
            if (UMythicSettingRowBase *Row = Cast<UMythicSettingRowBase>(Child)) {
                ActiveRows.Add(Row);
                continue;
            }
            if (UPanelWidget *NestedPanel = Cast<UPanelWidget>(Child)) {
                for (UWidget *NestedChild : NestedPanel->GetAllChildren()) {
                    if (UMythicSettingRowBase *Row = Cast<UMythicSettingRowBase>(NestedChild)) {
                        ActiveRows.Add(Row);
                    }
                }
            }
        }
    }

    // Activate the embedded category only after its container is visible, so
    // CommonUI's desired-focus pass cannot target an invisible binding row.
    if (ControlsPage) {
        if (ActiveCategory==ControlsCategory) ControlsPage->ActivateWidget();
        else ControlsPage->DeactivateWidget();
    }

    // The group deselects whatever was selected before; asking each button to drop its own state does not
    // work when the button is neither toggleable nor grouped.
    if (RailGroup && TabButtons.IsValidIndex(ActiveCategory)) {
        RailGroup->SelectButtonAtIndex(ActiveCategory, false);
    }

    FocusedRow = FMythicSettingDefinition();
    UMythicSettingRowBase *FirstSetting = nullptr;
    UMythicSettingRowBase *Previous = nullptr;
    for (UMythicSettingRowBase *Row : ActiveRows) {
        if (!Row || IsGroupHeading(Row->GetDefinition()) || !Row->IsVisible() || !Row->GetIsEnabled()) continue;
        const auto &Def = Row->GetDefinition();
        if (!FirstSetting || (!Def.SourceName.IsNone() && Def.SourceName == LastSettingByCategory.FindRef(Def.Category))) {
            FirstSetting = Row;
            FocusedRow = Def;
        }
        if (Previous) {
            Previous->SetNavigationRuleExplicit(EUINavigation::Next, Row);
            Previous->SetNavigationRuleExplicit(EUINavigation::Down, Row);
            Row->SetNavigationRuleExplicit(EUINavigation::Previous, Previous);
            Row->SetNavigationRuleExplicit(EUINavigation::Up, Previous);
        }
        Previous = Row;
    }
    CategoryEntry = FirstSetting;

    UCommonButtonBase *ActiveTab = TabButtons.IsValidIndex(ActiveCategory) ? TabButtons[ActiveCategory].Get() : nullptr;
    if (FirstSetting) {
        for (const TObjectPtr<UCommonButtonBase> &Tab : TabButtons) {
            if (Tab) {
                Tab->SetNavigationRuleExplicit(EUINavigation::Right, FirstSetting);
            }
        }
    }
    if (ActiveTab) {
        for (UMythicSettingRowBase *Row : ActiveRows) {
            if (Row) {
                Row->SetNavigationRuleExplicit(EUINavigation::Left, ActiveTab);
            }
        }
    }

    if (ControlsPage && ActiveCategory==ControlsCategory) {
        ControlsPage->SetRailFocus(ActiveTab,FirstSetting);
        if (auto* First=ControlsPage->GetBindingFocus()) for (auto& Tab:TabButtons) if (Tab) Tab->SetNavigationRuleExplicit(EUINavigation::Right,First);
    }
    PushChrome();
}

void UMythicSettingsScreenBase::SetActiveCategoryIndex(int32 Index) {
    if (ControlsPage && ControlsPage->IsCapturing()) return;
    const auto *Loaded = GetCatalog();
    if (!Loaded || !Loaded->Categories.IsValidIndex(Index)) return;
    const int32 Current = IsTurningPage() ? PendingCategory : ActiveCategory;
    if (Index == Current) return;
    if (!IsActivated()) {
        ActiveCategory = Index;
        return;
    }

    // A second shoulder press during the fade replaces the destination without losing a step.
    PendingCategory = Index;
    auto *Page = ActiveCategory == PreviewCategory ? CameraColumns.Get() : StandardColumns.Get();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
    UMythicUIManagerSubsystem::Transition(Page, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::EnterCategory, Index));
}

void UMythicSettingsScreenBase::EnterCategory(int32 Index) {
    PendingCategory = INDEX_NONE;
    if (!IsActivated() || bLeavingSettings) return;
    ActiveCategory = Index;
    ApplyCategoryVisibility();
    ClearFocusRestorationTarget();
    const bool bBindings = ControlsPage && ActiveCategory == ControlsCategory;
    if (bBindings) ControlsPage->ClearFocusRestorationTarget();
    OnCategoryChanged();
    if (bBindings) ControlsPage->RequestRefreshFocus();
    else RequestRefreshFocus();
}

void UMythicSettingsScreenBase::CycleCategory(int32 Delta) {
    const auto *Loaded = GetCatalog();
    if (!Loaded || Loaded->Categories.IsEmpty()) return;
    const int32 Count = Loaded->Categories.Num();
    const int32 Current = IsTurningPage() ? PendingCategory : ActiveCategory;
    SetActiveCategoryIndex(((Current + Delta) % Count + Count) % Count);
}

void UMythicSettingsScreenBase::HandleTabClicked(int32 CategoryIndex) {
    SetActiveCategoryIndex(CategoryIndex);
}

UWidget *UMythicSettingsScreenBase::NativeGetDesiredFocusTarget() const {
    // CommonUI refocuses on device changes. Focusing the row would commit a half-typed number.
    auto *Player = GetOwningPlayer();
    for (UMythicSettingRowBase *Row : ActiveRows) {
        if (!Row || !Player || !Row->GetIsEnabled() || !Row->IsVisible()) continue;
        if (auto *Number = Row->FocusedNumber()) return Number;
        if (Row->HasUserFocus(Player) || Row->HasUserFocusedDescendants(Player)) return Row;
    }
    if (ControlsPage && ActiveCategory==ControlsCategory) return ControlsPage->GetBindingFocus();
    if (auto *Entry = CategoryEntry.Get(); Entry && Entry->IsVisible() && Entry->GetIsEnabled()) return Entry;
    // First real setting, never a heading: a heading takes focus but answers no input, so the pad feels dead.
    for (UMythicSettingRowBase *Row : ActiveRows) {
        if (Row && !IsGroupHeading(Row->GetDefinition())) {
            return Row;
        }
    }
    return TabButtons.Num() > 0 ? TabButtons[0].Get() : Super::NativeGetDesiredFocusTarget();
}

TSubclassOf<UMythicSettingRowBase> UMythicSettingsScreenBase::GetRowClassFor(EMythicSettingControl Control) const {
    const TSubclassOf<UMythicSettingRowBase> *Found = RowClasses.Find(Control);
    return Found ? *Found : nullptr;
}

bool UMythicSettingsScreenBase::IsGroupHeading(const FMythicSettingDefinition &Row) {
    // A heading carries its group name and nothing to read or write, which is what marks it apart from a
    // real setting without needing a second list for the Blueprint to keep in step.
    return Row.SourceName.IsNone() && !Row.Group.IsEmpty();
}

TArray<FMythicSettingDefinition> UMythicSettingsScreenBase::GetRowsForActiveCategory() const {
    return GetRowsForCategory(ActiveCategory);
}

TArray<FMythicSettingDefinition> UMythicSettingsScreenBase::GetRowsForCategory(int32 CategoryIndex) const {
    TArray<FMythicSettingDefinition> Rows;

    const UMythicSettingsCatalog *Loaded = GetCatalog();
    const TArray<FMythicSettingCategory> Cats = GetCategories();
    if (!Loaded || !Cats.IsValidIndex(CategoryIndex)) {
        return Rows;
    }
    const FMythicSettingCategory &Category = Cats[CategoryIndex];

    // Groups come out in the order the category authored, and anything in a group the category forgot to
    // list still appears - at the end, rather than vanishing.
    TArray<FText> Order = Category.GroupOrder;
    for (const FMythicSettingDefinition &Def : Loaded->Settings) {
        if (Def.Category != Category.Id) {
            continue;
        }
        const bool bKnown = Order.ContainsByPredicate(
            [&Def](const FText &G) { return G.EqualTo(Def.Group); });
        if (!bKnown) {
            Order.Add(Def.Group);
        }
    }

    // A heading is only worth its line when there is more than one group to tell apart. With a single
    // group it restates the category the rail already has selected - a section inside a section of one,
    // which is what makes the page read as over-structured.
    int32 LiveGroups = 0;
    for (const FText &GroupName : Order) {
        for (const FMythicSettingDefinition &Def : Loaded->Settings) {
            if (Def.Category == Category.Id && Def.Group.EqualTo(GroupName)) {
                ++LiveGroups;
                break;
            }
        }
    }
    const bool bShowHeadings = LiveGroups > 1;

    for (const FText &GroupName : Order) {
        TArray<FMythicSettingDefinition> InGroup;
        for (const FMythicSettingDefinition &Def : Loaded->Settings) {
            if (Def.Category == Category.Id && Def.Group.EqualTo(GroupName)) {
                InGroup.Add(Def);
            }
        }
        if (InGroup.Num() == 0) {
            continue;
        }

        if (bShowHeadings) {
            FMythicSettingDefinition Heading;
            Heading.Group = GroupName;
            Heading.Label = GroupName;
            Heading.Category = Category.Id;
            Rows.Add(Heading);
        }
        Rows.Append(InGroup);
    }

    return Rows;
}

void UMythicSettingsScreenBase::SetFocusedRow(const FMythicSettingDefinition &Row) {
    bControlsFocusHelp=false;
    FocusedRow = Row;
    if (PreviewCategory != INDEX_NONE && ActiveCategory == PreviewCategory) {
        UpdateCameraPreview(true);
    }
    if (!Row.SourceName.IsNone()) LastSettingByCategory.Add(Row.Category, Row.SourceName);
    if (auto *Player = GetOwningPlayer()) {
        const auto *Current = ActiveRows.FindByPredicate([Player](const auto &Active) {
            return Active && (Active->HasUserFocus(Player) || Active->HasUserFocusedDescendants(Player));
        });
        if (Current) {
            // A confirmation takes focus away before CommonUI asks where to return.
            CategoryEntry = *Current;
            if (ControlsPage && ActiveCategory == ControlsCategory && ControlsPage->IsActivated()
                && !ControlsPage->IsCapturing()) ControlsPage->DeactivateWidget();
        }
    }
    PushChrome();
    OnFocusedRowChanged();
}

void UMythicSettingsScreenBase::MarkPendingApply() {
    for (UMythicSettingRowBase *Row : SessionRows) {
        if (Row && UMythicSettingAccess::GetSessionRuleTag(Row->GetDefinition()) == SESSION_RULE_SHAREDPARTY) {
            Row->Redraw();
        }
    }
    const bool bWasPending = bPendingApply;
    bPendingApply = Draft->HasStagedChanges();
    PushChrome();
    if (bWasPending != bPendingApply) {
        OnPendingApplyChanged();
    }
}

void UMythicSettingsScreenBase::OnViewportResized(FViewport *Viewport, uint32) {
    const auto *World = GetWorld();
    const auto *Client = World ? World->GetGameViewport() : nullptr;
    if (Client && Client->Viewport == Viewport) RequestFocusInView();
}

void UMythicSettingsScreenBase::RequestFocusInView() {
    if (bReflowPending || !IsActivated()) return;
    bReflowPending = true;
    // Wrapping measures its new width on paint. Ask for the current choice after that pass.
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::BringFocusIntoView));
}

void UMythicSettingsScreenBase::BringFocusIntoView() {
    bReflowPending = false;
    if (!IsActivated() || bLeavingSettings) return;
    UWidget *Target = NativeGetDesiredFocusTarget();
    for (UWidget *Parent = Target; Parent && Parent != this;) {
        if (auto *Scroll = Cast<UScrollBox>(Parent)) {
            Scroll->ScrollWidgetIntoView(Target, false, EDescendantScrollDestination::IntoView,
                                         Scroll->GetNavigationScrollPadding());
            break;
        }
        if (auto *Panel = Parent->GetParent()) Parent = Panel;
        else Parent = Parent->GetTypedOuter<UUserWidget>();
    }
}

void UMythicSettingsScreenBase::NativeOnDeactivated() {
    FViewport::ViewportResizedEvent.Remove(ResizeHandle);
    if (auto *Settings = UMythicUserSettings::Get()) Settings->OnInterfaceChanged.Remove(InterfaceHandle);
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->SetCameraPreview(*this, false);
    bLeavingSettings=true;
    if (IsTurningPage()) {
        PendingCategory = INDEX_NONE;
        UMythicUIManagerSubsystem::CancelTransition(ActiveCategory == PreviewCategory ? CameraColumns : StandardColumns);
    }
    if (ControlsPage) ControlsPage->DeactivateWidget();
    ReleaseActionBindings();
    UnbindSessionRules();
    if (Draft) Draft->RevertStaged();
    bPendingApply = false;
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    Super::NativeOnDeactivated();
}

void UMythicSettingsScreenBase::BindSessionRules() {
    UnbindSessionRules();
    if (SessionRows.IsEmpty()) return;
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (AMythicGameState *GameState = World->GetGameState<AMythicGameState>()) {
        BoundGameState = GameState;
        SessionRuleChangedHandle =
            GameState->OnSessionRuleChangedNative.AddUObject(this, &UMythicSettingsScreenBase::HandleSessionRuleChanged);
    }
    else {
        GameStateSetWorld = World;
        GameStateSetHandle = World->GameStateSetEvent.AddUObject(this, &UMythicSettingsScreenBase::HandleGameStateSet);
    }

    const APlayerController *Controller = GetOwningPlayer();
    AMythicPlayerState *State = Controller ? Controller->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (State) {
        BoundPlayerState = State;
        SessionAdminChangedHandle =
            State->OnSessionAdminChangedNative.AddUObject(this, &UMythicSettingsScreenBase::HandleSessionAdminChanged);
    }
    else if (Controller) {
        RetrySessionBindNextTick();
    }
}

void UMythicSettingsScreenBase::UnbindSessionRules() {
    if (AMythicGameState *GameState = BoundGameState.Get(); GameState && SessionRuleChangedHandle.IsValid()) {
        GameState->OnSessionRuleChangedNative.Remove(SessionRuleChangedHandle);
    }
    SessionRuleChangedHandle.Reset();
    BoundGameState.Reset();

    if (UWorld *World = GameStateSetWorld.Get(); World && GameStateSetHandle.IsValid()) {
        World->GameStateSetEvent.Remove(GameStateSetHandle);
    }
    GameStateSetHandle.Reset();
    GameStateSetWorld.Reset();

    if (AMythicPlayerState *State = BoundPlayerState.Get(); State && SessionAdminChangedHandle.IsValid()) {
        State->OnSessionAdminChangedNative.Remove(SessionAdminChangedHandle);
    }
    SessionAdminChangedHandle.Reset();
    BoundPlayerState.Reset();

    if (UWorld *World = GetWorld(); World && SessionBindRetryHandle.IsValid()) {
        World->GetTimerManager().ClearTimer(SessionBindRetryHandle);
    }
    SessionBindRetryHandle.Invalidate();
}

void UMythicSettingsScreenBase::RetrySessionBindNextTick() {
    UWorld *World = GetWorld();
    if (!World || SessionBindRetries >= MaxSessionBindRetries) {
        return;
    }
    ++SessionBindRetries;
    SessionBindRetryHandle = World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this] {
        SessionBindRetryHandle.Invalidate();
        if (!IsActivated() || bLeavingSettings) {
            return;
        }
        BindSessionRules();
        RefreshRows();
    }));
}

void UMythicSettingsScreenBase::HandleGameStateSet(AGameStateBase *GameState) {
    if (!IsActivated() || bLeavingSettings) {
        return;
    }
    BindSessionRules();
    RefreshRows();
}

void UMythicSettingsScreenBase::HandleSessionAdminChanged(bool bSessionAdmin) {
    if (!IsActivated() || bLeavingSettings) {
        return;
    }
    RefreshRows();
}

void UMythicSettingsScreenBase::HandleSessionRuleChanged(FGameplayTag Rule, float OldValue, float NewValue) {
    if (!IsActivated() || bLeavingSettings) {
        return;
    }
    // A staged value the host just landed is no longer a change. Re-writing what the row shows lets the
    // buffer drop it by its own rule, so Apply does not stay lit for a write the server would ignore.
    if (const UMythicSettingsCatalog *Loaded = GetCatalog()) {
        for (const FMythicSettingDefinition &Def : Loaded->Settings) {
            if (UMythicSettingAccess::GetSessionRuleTag(Def) == Rule) {
                Draft->WriteValue(Def, Draft->ReadValue(Def));
                break;
            }
        }
    }
    RefreshRows();
}

void UMythicSettingsScreenBase::RefreshRows() {
    for (UMythicSettingRowBase *Row : ActiveRows) {
        if (Row) {
            Row->Redraw();
        }
    }
    for (UMythicSettingRowBase *Row : SessionRows) {
        if (Row && !ActiveRows.Contains(Row)) {
            Row->Redraw();
        }
    }
    const bool bWasPending = bPendingApply;
    PushChrome();
    if (bWasPending != bPendingApply) {
        OnPendingApplyChanged();
    }
}


bool UMythicSettingsScreenBase::TryHandleNestedBackAction() {
    if (ControlsPage && ControlsPage->TryHandleNestedBackAction()) return true;
    for (UMythicSettingRowBase *Row : ActiveRows) {
        if (Row && Row->CancelNumberEdit()) return true;
    }
    return false;
}

bool UMythicSettingsScreenBase::NativeOnHandleBackAction() { if (TryHandleNestedBackAction()) return true; return Super::NativeOnHandleBackAction(); }
void UMythicSettingsScreenBase::HandleControlsFocusHelp(const FText& Title,const FText& Body) {
    if (bLeavingSettings || !IsActivated() || ActiveCategory!=ControlsCategory || !ControlsPage) return;
    // A real button focus event reclaims the embedded leaf after a generic row.
    // Activation's desired target preserves that already-focused button.
    if (!ControlsPage->IsActivated()) ControlsPage->ActivateWidget();
    bControlsFocusHelp=true; ControlsFocusTitle=Title; ControlsFocusBody=Body;
    PushChrome();
}

void UMythicSettingsScreenBase::HandleBindingSaveNote() {
    if (!IsActivated() || bLeavingSettings || ActiveCategory != ControlsCategory) return;
    PushChrome();
    RequestFocusInView();
}

void UMythicSettingsScreenBase::HandleControlsCapture(bool bCapturing) {
    const auto Commands = bCapturing ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible;
    UMythicUIManagerSubsystem::Transition(ActionBar, Commands);
    if (Rail) Rail->SetVisibility(bCapturing ? ESlateVisibility::HitTestInvisible : ESlateVisibility::SelfHitTestInvisible);
    ReleaseActionBindings();
    if (bCapturing || bLeavingSettings || !IsActivated()) return;
    BindCategoryActions();
    if (auto* Action=ApplyInputAction.LoadSynchronous()) {
        FInputActionExecutedDelegate Callback; Callback.BindDynamic(this,&ThisClass::HandleApplyAction);
        RegisterInputActionBinding(Action,IE_Pressed,Callback,false,ApplyBinding);
    }
    if (auto* Action=RestoreDefaultsInputAction.LoadSynchronous()) {
        FInputActionExecutedDelegate Callback; Callback.BindDynamic(this,&ThisClass::HandleRestoreDefaultsAction);
        RegisterInputActionBinding(Action,IE_Pressed,Callback,false,RestoreBinding);
    }
    if (ApplyButton) ApplyButton->SetRepresentedAction(ApplyBinding.Handle);
    if (ResetButton) ResetButton->SetRepresentedAction(RestoreBinding.Handle);
    RefreshActionBar();
}

void UMythicSettingsScreenBase::NativeDestruct() {
    ReleaseActionBindings();
    UnbindSessionRules();
    Super::NativeDestruct();
}

void UMythicSettingsScreenBase::ReleaseActionBindings() {
    PreviousCategoryBinding.Unregister();
    NextCategoryBinding.Unregister();
    PreviousCategoryBinding=FUIActionBindingHandle();
    NextCategoryBinding=FUIActionBindingHandle();
    RefreshCategoryHints();
    if (ApplyBinding.Handle.IsValid()) {
        UnregisterInputBinding(ApplyBinding);
    }
    if (RestoreBinding.Handle.IsValid()) {
        UnregisterInputBinding(RestoreBinding);
    }
    ApplyBinding = FInputActionBindingHandle();
    RestoreBinding = FInputActionBindingHandle();
}

void UMythicSettingsScreenBase::ApplyAndSave() {
    if (!Draft->HasStagedChanges()) {
        return;
    }
    if (NeedsPvPConfirm()) {
        OpenPvPConfirm();
        return;
    }
    CommitApply();
}

bool UMythicSettingsScreenBase::NeedsPvPConfirm() const {
    const UMythicSettingsCatalog *Loaded = GetCatalog();
    if (!Loaded) {
        return false;
    }
    for (const FMythicSettingDefinition &Def : Loaded->Settings) {
        if (UMythicSettingAccess::GetSessionRuleTag(Def) != SESSION_RULE_PVP) {
            continue;
        }
        return Draft->ReadValue(Def) >= 0.5f && Draft->ReadCommittedValue(Def) < 0.5f;
    }
    return false;
}

void UMythicSettingsScreenBase::OpenPvPConfirm() {
    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer());
    if (!Prompt) {
        if (Text_Status) {
            Text_Status->SetText(NSLOCTEXT("MythicSettings", "PvPConfirmUnavailable",
                "Couldn’t confirm PvP. Changes are still pending. Try again or cancel."));
            UMythicUIManagerSubsystem::Transition(Text_Status, ESlateVisibility::HitTestInvisible);
        }
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        return;
    }
    Prompt->Ask(NSLOCTEXT("Mythic", "PvPPromptTitle", "Enable Player vs Player?"),
        NSLOCTEXT("Mythic", "PvPPromptBody",
                  "Everyone outside your party becomes attackable and the shared party dissolves."),
        NSLOCTEXT("Mythic", "PvPPromptYes", "Enable"), NSLOCTEXT("Mythic", "PvPPromptNo", "Keep Off"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
            if (Answer == EMythicPromptAnswer::Confirmed && IsActivated() && !bLeavingSettings
                && Draft->HasStagedChanges()) {
                CommitApply();
            }
        }));
}

void UMythicSettingsScreenBase::CommitApply() {
    // Changing the host's rules needs no display reconfiguration on this machine.
    auto *Settings = Draft->HasLocalChanges() ? UMythicUserSettings::Get() : nullptr;
    const FIntPoint Resolution = Settings ? Settings->GetScreenResolution() : FIntPoint::ZeroValue;
    const auto WindowMode = Settings ? Settings->GetFullscreenMode() : EWindowMode::Windowed;
    const bool bViewOnly = Draft->OnlyCameraAndScaleChanged();
    Draft->CommitStaged();
    if (Settings) {
        // The saved resolution may differ from the player's live window after a manual resize.
        if (Resolution != Settings->GetScreenResolution() || WindowMode != Settings->GetFullscreenMode()) {
            Settings->ApplySettings(false);
        } else if (bViewOnly) {
            Settings->ApplyComfort();
        } else {
            Settings->ApplyNonResolutionSettings();
            Settings->SaveSettings();
        }
    }
    bPendingApply = false;
    PushChrome();
    OnPendingApplyChanged();
    OnCategoryChanged();
}

void UMythicSettingsScreenBase::RestoreDefaults() {
    Draft->RestoreDefaults(GetCatalog());
    bPendingApply = Draft->HasStagedChanges();
    PushChrome();
    OnPendingApplyChanged();

    for (UMythicSettingRowBase *Row : ActiveRows) {
        if (Row) {
            Row->Redraw();
        }
    }
    OnCategoryChanged();
}


bool UMythicSettingsScreenBase::CanCycleCategoryFromInput() const {
    if (!IsActivated() || bLeavingSettings || (ControlsPage && ControlsPage->IsCapturing())) return false;
    const auto* LocalPlayer=GetOwningLocalPlayer();
    const auto* Router=LocalPlayer ? LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>():nullptr;
    if (!Router || Router->IsPendingTreeChange()) return false;
    const auto* Leaf=Router->GetLeafmostActivatableWidget();
    // The uncaptured embedded Controls category is part of this screen. A
    // picker, modal or any other child owns input instead of its Settings parent.
    return Leaf==this || (Leaf==ControlsPage && ActiveCategory==ControlsCategory
        && ControlsPage && ControlsPage->IsActivated());
}

void UMythicSettingsScreenBase::BindCategoryActions() {
    if (!IsActivated() || bLeavingSettings || (ControlsPage && ControlsPage->IsCapturing())) return;
    const auto Bind=[this](UInputAction* Action,int32 Delta,FUIActionBindingHandle& Handle) {
        if (Handle.IsValid() || !Action) return;
        FBindUIActionArgs Args(Action,false,
            FSimpleDelegate::CreateUObject(this,&ThisClass::HandleCategoryInput,Delta));
        Args.InputMode=ECommonInputMode::Menu;
        Args.KeyEvent=IE_Pressed;
        Args.bConsumeInput=true;
        Handle=RegisterUIActionBinding(Args);
    };
    Bind(PreviousCategoryAction,-1,PreviousCategoryBinding);
    Bind(NextCategoryAction,1,NextCategoryBinding);
    RefreshCategoryHints();
}

void UMythicSettingsScreenBase::HandleCategoryInput(int32 Delta) {
    if (CanCycleCategoryFromInput()) CycleCategory(Delta);
}

void UMythicSettingsScreenBase::RefreshCategoryHints() {
    PreviousTabCue->SetInputActionBinding(PreviousCategoryBinding);
    NextTabCue->SetInputActionBinding(NextCategoryBinding);
    UMythicUIManagerSubsystem::Transition(TabCues, PreviousCategoryBinding.IsValid() && NextCategoryBinding.IsValid()
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}
