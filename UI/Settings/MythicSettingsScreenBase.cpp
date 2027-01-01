
#include "UI/Settings/MythicSettingsScreenBase.h"
#include "UI/Dialogue/MythicSubtitleWidget.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Controls/MythicControlsPage.h"
#include "UI/Controls/MythicInputStep.h"
#include "Components/WrapBox.h"
#include "Input/MythicControlsComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Internationalization/Internationalization.h"
#include "UI/MythicTags_UI.h"
#include "Player/MythicLocalPlayer.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Input/CommonUIInputTypes.h"
#include "CommonActionWidget.h"
#include "CommonInputSubsystem.h"

#include "Groups/CommonButtonGroupBase.h"
#include "EnhancedInputSubsystems.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"
#include "InputAction.h"

#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "ICommonInputModule.h"
#include "GenericPlatform/GenericApplication.h"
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

bool UMythicSettingsScreenBase::IsReadingBindings() const {
    return !bBrowsingSections && bControlsFocusHelp && ActiveCategory == ControlsCategory && ControlsPage;
}

void UMythicSettingsScreenBase::HandleApplyAction() {
    if (IsReadingBindings()) {
        ControlsPage->AskToClear();
        return;
    }
    if (Draft->HasStagedChanges()) {
        ApplyAndSave();
    } else if (auto* Settings = UMythicUserSettings::Get()) {
        Settings->RetryPreferences();
    }
}

void UMythicSettingsScreenBase::HandleRestoreDefaultsAction() {
    if (bBrowsingSections) return;
    if (IsReadingBindings()) {
        ControlsPage->RestoreKey();
        return;
    }
    RestoreDefaults();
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

void UMythicSettingsScreenBase::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    FieldPool.ReleaseAllSlateResources();
}

FMythicSettingsMargins FMythicSettingsMargins::Read(const UHorizontalBoxSlot &Rail, const UHorizontalBoxSlot &Page,
                                                     const UHorizontalBoxSlot &Body, const UHorizontalBoxSlot &Space) {
    const float Total = Rail.GetSize().Value + Page.GetSize().Value;
    const float Inner = Body.GetSize().Value + Space.GetSize().Value;
    if (!ensure(Total > 0.f && Inner > 0.f)) return {};
    // The open view is inside the second column, so its share of the whole page is smaller.
    return {Rail.GetSize().Value / Total, (Page.GetSize().Value / Total) * Space.GetSize().Value / Inner};
}

FMythicSettingsMargins FMythicSettingsMargins::Fit(bool bIndexed, float PageRatio) const {
    // Shrink the view of the world first so long values keep their space.
    const float Reading = (1.f - Index - View) * FMath::Max(1.f, PageRatio);
    const float Edge = FMath::Clamp(1.f - Index - Reading, 0.f, View);
    if (bIndexed) return {Index, Edge};
    const float Side = (Index + Edge) * .5f;
    return {Side, Side};
}

void UMythicSettingsScreenBase::FitFieldMargins() {
    const bool bReview = ControlsPage && ControlsPage->IsCapturing();
    const bool bIndexed = !bReview && (SectionGroup || (PreviewCategory != INDEX_NONE && ActiveCategory == PreviewCategory));
    const float Width = PageWidth->GetCachedGeometry().GetLocalSize().X;
    const auto Space = Margins.Fit(bIndexed, Width > 0.f ? PageWidth->GetWidthOverride() / Width : 1.f);
    UMythicUIManagerSubsystem::Transition(SectionScroll,
        !bReview && SectionGroup ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    const auto Stretch = [](UWidget *Widget, float Width) {
        auto *SlotInRow = CastChecked<UHorizontalBoxSlot>(Widget->Slot);
        FSlateChildSize Weight = SlotInRow->GetSize();
        if (Weight.Value != Width) {
            Weight.Value = Width;
            SlotInRow->SetSize(Weight);
        }
    };
    Stretch(RailBox, Space.Index);
    Stretch(Choices, 1.f - Space.Index);
    Stretch(StandardBody, 1.f - Space.Index - Space.View);
    Stretch(OpenView, Space.View);
    OpenView->SetVisibility(Space.View > 0.f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

#if WITH_EDITOR
void UMythicSettingsScreenBase::NativePreConstruct() {
    Super::NativePreConstruct();
    if (!IsDesignTime()) return;
    if (BackButton) BackButton->SetLabelOverride(BackLabel);
    if (ResetButton) ResetButton->SetLabelOverride(DefaultsLabel);
    if (ApplyButton) ApplyButton->SetLabelOverride(ApplyLabel);

    // Show one real section without a player, staged edits, input bindings or an audition.
    if (!Tabs || !Rail || !RowList || !ColumnClass || !TabButtonClass || !SectionButtonClass
        || Tabs->HasAnyChildren() || Rail->HasAnyChildren() || RowList->HasAnyChildren()) return;
    const auto Categories = GetCategories();
    if (Categories.IsEmpty()) return;
    for (const auto &Category : Categories) {
        auto *Tab = FieldPool.GetOrCreateInstance<UMythicJourneyButton>(TabButtonClass);
        if (!Tab) return;
        Tab->SetChoice(Category.Label, Category.Print);
        Tabs->AddChild(Tab);
        Tab->PreviewChoice(Tabs->GetChildrenCount() == 1);
    }

    auto *Sheet = FieldPool.GetOrCreateInstance<UMythicSettingsColumn>(ColumnClass);
    if (!Sheet || !Sheet->Fields) return;
    RowList->AddChild(Sheet);
    for (const auto &Field : GetRowsForCategory(0)) {
        if (IsGroupHeading(Field)) {
            auto *Section = FieldPool.GetOrCreateInstance<UMythicJourneyButton>(SectionButtonClass);
            if (!Section) return;
            Section->SetChoice(Field.Group, nullptr);
            Rail->AddChild(Section);
            Section->PreviewChoice(Rail->GetChildrenCount() == 1);
        } else if (Rail->GetChildrenCount() < 2) {
            const auto Type = GetRowClassFor(Field.Control);
            if (!Type) continue;
            auto *Row = FieldPool.GetOrCreateInstance<UMythicSettingRowBase>(Type);
            if (!Row) return;
            const bool bFirst = !Sheet->Fields->HasAnyChildren();
            Row->PreviewSetting(Field, bFirst);
            Sheet->Fields->AddChild(Row);
            if (bFirst && Text_DetailBody) Text_DetailBody->SetText(Field.Description);
        }
    }
}
#endif

void UMythicSettingsScreenBase::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(GetOwningLocalPlayer());
    if (!Draft) return;
    if (const UWorld *World = GetWorld(); World && !UMythicAuthorityWorldSubsystem::IsPlayMap(*World)) {
        if (const auto *Loaded = GetCatalog()) TitleCatalog = Loaded->CreatePersonalView(this);
    }
    Margins = FMythicSettingsMargins::Read(*CastChecked<UHorizontalBoxSlot>(RailBox->Slot),
        *CastChecked<UHorizontalBoxSlot>(Choices->Slot), *CastChecked<UHorizontalBoxSlot>(StandardBody->Slot),
        *CastChecked<UHorizontalBoxSlot>(OpenView->Slot));
    for (UWidget *Host : {RowList.Get(), LensRows.Get()}) {
        for (UWidget *Parent = Host; Parent; Parent = Parent->GetParent()) {
            if (auto *Scroll = Cast<UScrollBox>(Parent)) {
                Scroll->OnUserScrolled.AddUniqueDynamic(this, &ThisClass::OnRowsScrolled);
                Scroll->SetScrollWhenFocusChanges(EScrollWhenFocusChanges::AnimatedScroll);
                Scroll->SetNavigationDestination(EDescendantScrollDestination::IntoView);
                break;
            }
        }
    }
    if (ControlsPage && ControlsPage->GetReadingScroll()) {
        ControlsPage->GetReadingScroll()->OnUserScrolled.AddUniqueDynamic(this, &ThisClass::OnRowsScrolled);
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
    Draft->ReadDisplayModes(true);
    Draft->OnPreviewChanged.AddWeakLambda(this, [this](FName Setting) {
        if (Setting == FocusedRow.SourceName && UMythicSubtitleWidget::IsReadingOption(Setting)) {
            ReadingSample->Preview(*Draft, Setting);
        }
    });
    CultureHandle = FInternationalization::Get().OnCultureChanged().AddUObject(this, &ThisClass::RefreshLanguage);
    ResizeHandle = FViewport::ViewportResizedEvent.AddUObject(this, &ThisClass::OnViewportResized);
    if (FMythicDisplayMode::CanChange(GetWorld())) {
        MonitorHandle = FSlateApplication::Get().GetPlatformApplication()->OnDisplayMetricsChanged().AddWeakLambda(
            this, [this](const FDisplayMetrics &) { RefreshDisplayOptions(true); });
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnPreferenceSaveChanged.AddUObject(this, &ThisClass::PushChrome);
        InterfaceHandle = Settings->OnInterfaceChanged.AddUObject(this, &ThisClass::ScheduleReflow);
    }
    if (auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer())) {
        DeviceHandle = Input->OnInputMethodChangedNative.AddWeakLambda(this, [this](ECommonInputType) {
            RefreshSectionShortcut();
            RefreshCategoryHints();
            if (ControlsPage) ControlsPage->RefreshCancelHint();
        });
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
    if (bScreenBuilt || !RowList || !ensure(ColumnClass)) {
        return;
    }
    const UMythicSettingsCatalog *Loaded = GetCatalog();
    if (!Loaded) {
        return;
    }
    bScreenBuilt = true;
    const auto &Theme = FMythicUIStyle::Get();
    const auto Prepare = [this, &Theme](UMythicBoundActionButton *Button, TSubclassOf<UCommonButtonStyle> Style) {
        Button->SetStyle(Style);
        Button->SetActionBarPromptOnly(false);
        Button->SetMinDimensions(FMath::RoundToInt(Theme.ActionButtonMinWidth), FMath::RoundToInt(Theme.ActionButtonMinHeight));
        Button->bNavigateToNextWidgetOnDisable = true;
        Button->OnFocusReceived().AddUObject(this, &ThisClass::RefreshActionHelp);
        Button->OnFocusLost().AddUObject(this, &ThisClass::RefreshActionHelp);
        // Hiding a key action must leave Back in the same place under the cursor.
        if (auto *Room = Cast<USizeBox>(Button->GetParent())) {
            Room->SetMinDesiredWidth(Theme.ActionButtonMinWidth);
            if (Button != BackButton) {
                if (auto *SlotInBar = Cast<UHorizontalBoxSlot>(Room->Slot)) {
                    SlotInBar->SetPadding(FMargin(Theme.ActionButtonGap, 0.f, 0.f, 0.f));
                }
            }
        }
    };
    Prepare(BackButton, Theme.QuietActionButtonStyle.LoadSynchronous());
    Prepare(ResetButton, Theme.SecondaryActionButtonStyle.LoadSynchronous());
    Prepare(ApplyButton, Theme.PrimaryActionButtonStyle.LoadSynchronous());
    BackButton->OnClicked().AddUObject(this, &ThisClass::HandleBackAction);
    FMythicActionRim::Attach(*PreviousTabCue);
    FMythicActionRim::Attach(*NextTabCue);

    const TArray<FMythicSettingCategory> Cats = GetCategories();
    if (Tabs && TabButtonClass) {
        TabGroup = NewObject<UCommonButtonGroupBase>(this);
        TabGroup->SetSelectionRequired(true);
    }
    for (int32 CatIndex = 0; CatIndex < Cats.Num(); ++CatIndex) {
        if (TabGroup) {
            auto *Button = FieldPool.GetOrCreateInstance<UMythicJourneyButton>(TabButtonClass);
            Button->SetChoice(Cats[CatIndex].Label, Cats[CatIndex].Print);
            Button->SetIsSelectable(true);
            Button->OnClicked().AddUObject(this, &UMythicSettingsScreenBase::HandleTabClicked, CatIndex);
            Button->OnHovered().AddUObject(this, &ThisClass::UpdateCompactTitle);
            Button->OnUnhovered().AddUObject(this, &ThisClass::UpdateCompactTitle);
            Button->OnFocusReceived().AddUObject(this, &ThisClass::UpdateCompactTitle);
            Button->OnFocusLost().AddUObject(this, &ThisClass::UpdateCompactTitle);
            Tabs->AddChild(Button);
            TabGroup->AddWidget(Button);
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
            auto *Sheet = FieldPool.GetOrCreateInstance<UMythicSettingsColumn>(ColumnClass);
            (CatIndex == PreviewCategory ? LensRows : RowList)->AddChild(Sheet);
            Container = Sheet->Fields;
        }
        CategoryContainers.Add(Container);
        const TArray<FMythicSettingDefinition> CatRows = GetRowsForCategory(CatIndex);

        UMythicScrollRow *Heading = nullptr;
        for (const FMythicSettingDefinition &Def : CatRows) {
            if (CatIndex == ControlsCategory && Def.Control == EMythicSettingControl::Keybind) continue;
            if (CatIndex != ControlsCategory && IsGroupHeading(Def)) continue;
            UVerticalBox *Column = Container;
            const TSubclassOf<UMythicSettingRowBase> RowClass =
                IsGroupHeading(Def) ? GroupHeadingClass : GetRowClassFor(Def.Control);
            if (!RowClass) {
                continue;
            }
            auto *Row = FieldPool.GetOrCreateInstance<UMythicSettingRowBase>(RowClass);
            if (CatIndex == PreviewCategory) Row->StackForPreview();
            Row->SetDefinition(Def, this, Draft);
            if (Def.Source == EMythicSettingSource::SessionRule) {
                SessionRows.Add(Row);
            }
            UPanelSlot *Added = Column->AddChild(Row);
            if (UVerticalBoxSlot *VSlot = Cast<UVerticalBoxSlot>(Added)) {
                const auto &Style = FMythicUIStyle::Get();
                const bool bHeading = IsGroupHeading(Def);
                if (bHeading) {
                    Heading = Cast<UMythicScrollRow>(Row->GetRootWidget());
                } else if (Heading) {
                    Heading->KeepWithNext(Row, Style.SectionHeadingGap);
                    Heading = nullptr;
                }
                const bool bFirst = Column->GetChildrenCount() <= 1;
                VSlot->SetPadding(FMargin(0.0f, (bHeading && !bFirst) ? Style.SectionGap : 0.0f,
                                          0.0f, bHeading ? Style.SectionHeadingGap : 0.0f));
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
    const FText ActionHelp = FocusedActionHelp();
    if (LensHelp && ActiveCategory == PreviewCategory) {
        LensHelp->SetText(ActionHelp.IsEmpty() ? FocusedRow.Description : ActionHelp);
    }
    if (ActiveCategory == ControlsCategory) ControlsPage->ShowDeviceLegend(bControlHelp);
    if (bControlHelp && !ControlsPage->IsCapturing() && !SectionTitles.IsEmpty()) {
        const FText Section = ControlsPage->CurrentBindingSection();
        HighlightSection(Section.IsEmpty() ? SectionTitles.Last() : Section);
    } else if (!bControlHelp && bHasFocus && SectionGroup) {
        HighlightSection(ActiveCategory == ControlsCategory ? SectionTitles.Last() : FocusedRow.Group);
    }
    ReadingSample->Preview(*Draft, bHasFocus && !bControlHelp && ActionHelp.IsEmpty() ? FocusedRow.SourceName : NAME_None);
    if (Text_DetailTitle) {
        Text_DetailTitle->SetText(bControlHelp ? ControlsFocusTitle : (bHasFocus ? FocusedRow.Label : FText::GetEmpty()));
    }
    if (Text_DetailBody) {
        FText Detail = bControlHelp ? ControlsFocusBody : (bHasFocus ? FocusedRow.Description : EmptyDetailHint);
        if (!bControlHelp && bHasFocus && (FocusedRow.SourceName == FMythicDisplayMode::WindowMode
            || FocusedRow.SourceName == FMythicDisplayMode::Resolution)) {
            if (!FMythicDisplayMode::CanChange(GetWorld())) {
                Detail = NSLOCTEXT("MythicSettings", "DisplayOutsideEditor", "Display changes are available in the standalone game.");
            } else if (FocusedRow.SourceName == FMythicDisplayMode::Resolution && !Draft->IsSettingAvailable(FocusedRow)) {
                Detail = NSLOCTEXT("MythicSettings", "DisplayFixed", "Borderless uses the desktop resolution.");
            }
        }
        if (!bControlHelp && bHasFocus && Draft->IsPartySuspended(FocusedRow)) {
            const FText Hint = bReadOnly
                ? NSLOCTEXT("Mythic", "GuestPartyAfterPvP", "Shared Party will be {0} when Player vs Player ends.")
                : NSLOCTEXT("Mythic", "PartyAfterPvP", "Turn off Player vs Player to change this rule. Shared Party will be {0}.");
            Detail = FText::Format(Hint, Draft->GetDisplayText(FocusedRow));
        }
        if (bReadOnly && bPendingApply) {
            Detail = FText::Format(NSLOCTEXT("Mythic", "PersonalPending", "{0}\n\n{1}"), Detail, SessionReadOnlyHint);
        }
        Text_DetailBody->SetText(ActionHelp.IsEmpty() ? Detail : ActionHelp);
    }
    if (Text_Status) {
        const bool bBindings = ControlsPage && ActiveCategory == ControlsCategory;
        const bool bRecording = bBindings && ControlsPage->IsCapturing();
        const bool bSaveNote = bBindings && !ControlsPage->GetSaveNote().IsEmpty();
        FText Note = bSaveNote ? ControlsPage->GetSaveNote() : PendingApplyHint;
        if (bReadOnly) Note = bPendingApply
            ? NSLOCTEXT("Mythic", "GuestEdits", "Your personal settings have unapplied changes.")
            : SessionReadOnlyHint;
        const auto* Personal = UMythicUserSettings::Get();
        const bool bSaveError = !bControlHelp && Personal && Personal->HasSaveError();
        if (bSaveError) Note = NSLOCTEXT("MythicSettings", "PreferencesSaveFailed", "Couldn’t save settings. Changes are active for now.");
        Text_Status->SetText(Note);
        UMythicUIManagerSubsystem::Transition(Text_Status, !bRecording && (bSaveError || bSaveNote || bReadOnly || bPendingApply)
            ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }

    RefreshActionBar();
}

void UMythicSettingsScreenBase::RefreshActionHelp() {
    if (IsActivated() && !bLeavingSettings) PushChrome();
}

FText UMythicSettingsScreenBase::FocusedActionHelp() const {
    const auto Focused = [Player = GetOwningPlayer()](const UWidget *Button) {
        return Button && Player && (Button->HasUserFocus(Player) || Button->HasUserFocusedDescendants(Player));
    };
    if (Focused(BackButton)) {
        if (!bPendingApply) return NSLOCTEXT("MythicSettings", "BackTooltip", "Return to the previous screen.");
        return ActiveCategory == ControlsCategory
            ? NSLOCTEXT("MythicSettings", "DiscardExceptKeys", "Discard unapplied edits. Saved bindings stay in place.")
            : NSLOCTEXT("MythicSettings", "CancelTooltip", "Discard every unapplied change and go back.");
    }
    if (Focused(ResetButton)) {
        return IsReadingBindings()
            ? NSLOCTEXT("Mythic", "ReturnBinding", "Review the original key for this action.")
            : NSLOCTEXT("MythicSettings", "ResetScopeTip", "Choose which defaults to preview before applying your changes.");
    }
    if (!Focused(ApplyButton)) return FText::GetEmpty();
    if (IsReadingBindings()) return NSLOCTEXT("Mythic", "RemoveBinding", "Choose whether to remove this key.");
    return bPendingApply
        ? NSLOCTEXT("MythicSettings", "ApplySettingsHelp", "Apply and save changes across all tabs.")
        : NSLOCTEXT("MythicSettings", "SaveRetryTooltip", "Save your applied settings again.");
}

void UMythicSettingsScreenBase::RefreshActionBar() {
    if (!ResetButton && !BackButton && !ApplyButton) {
        return;
    }

    const bool bPending = Draft->HasStagedChanges();
    const bool bKey = IsReadingBindings();
    const auto* Personal = UMythicUserSettings::Get();
    const bool bRetry = !bKey && !bPending && Personal && Personal->HasSaveError();
    const bool bCanApply = bKey ? ControlsPage->CanClearKey() : bPending || bRetry;
    const bool bGuest = !bKey && FocusedRow.Source == EMythicSettingSource::SessionRule && !Draft->IsSettingAvailable(FocusedRow);
    const bool bCanReset = bKey ? ControlsPage->CanRestoreKey() : Draft->HasNonDefaultValues(
        GetCatalog(), FocusedRow, EMythicDefaultScope::Page);
    bPendingApply = bPending;

    if (ResetButton) {
        ResetButton->SetLabelOverride(bKey ? NSLOCTEXT("MythicSettings", "ResetKey", "Reset key") : DefaultsLabel);
        ResetButton->SetIsEnabled(bCanReset && !bBrowsingSections);
        UMythicUIManagerSubsystem::Transition(ResetButton,
            (bKey && !bCanReset) || bGuest ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    }
    if (BackButton) {
        const FText Discard = ActiveCategory == ControlsCategory
            ? NSLOCTEXT("MythicSettings", "DiscardPending", "Discard edits") : CancelLabel;
        BackButton->SetLabelOverride(bPending ? Discard : BackLabel);
        BackButton->FitAlternateLabel(bPending ? BackLabel : Discard);
        BackButton->SetIsEnabled(true);
    }
    if (ApplyButton) {
        ApplyButton->SetLabelOverride(bKey ? NSLOCTEXT("Mythic", "BindClear", "Clear")
            : bRetry ? NSLOCTEXT("MythicSettings", "SaveRetry", "Retry")
            : bGuest ? NSLOCTEXT("Mythic", "LocalApply", "Apply mine") : ApplyLabel);
        ApplyButton->SetIsEnabled(bCanApply);
        UMythicUIManagerSubsystem::Transition(ApplyButton, bKey && !bCanApply ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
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
    UWidget *FooterTarget = (bPending || bRetry) && ApplyButton && ApplyButton->GetIsEnabled() ? static_cast<UWidget *>(ApplyButton.Get())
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
    Show(OpenSky, bPreview, ESlateVisibility::HitTestInvisible);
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
        Container->SetVisibility(bActive ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
        if (!bActive) {
            continue;
        }
        for (UWidget *Child : Container->GetAllChildren()) {
            if (UMythicSettingRowBase *Row = Cast<UMythicSettingRowBase>(Child)) {
                Row->SetVisibility(ESlateVisibility::Visible);
                Row->Redraw();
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
    if (TabGroup && TabButtons.IsValidIndex(ActiveCategory)) {
        TabGroup->SelectButtonAtIndex(ActiveCategory, false);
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

    BuildSections();
    FitFieldMargins();
    UWidget *ActiveTab = TabButtons.IsValidIndex(ActiveCategory) ? TabButtons[ActiveCategory].Get() : nullptr;
    UWidget *Entry = FirstSetting;
    if (ActiveCategory != ControlsCategory && SectionGroup) {
        const int32 Section = SectionTitles.IndexOfByPredicate(
            [this](const FText &Name) { return Name.EqualTo(FocusedRow.Group); });
        PresentSection(Section == INDEX_NONE ? 0 : Section, ActiveCategory);
    }
    UWidget *FirstSection = Rail && Rail->GetChildrenCount() ? Rail->GetChildAt(0) : nullptr;
    UWidget *Anchor = FirstSection ? FirstSection : ActiveTab;
    if (ControlsPage && ActiveCategory == ControlsCategory) {
        ControlsPage->SetRailFocus(Anchor, FirstSetting);
        Entry = ControlsPage->GetBindingFocus();
    } else if (Anchor && !SectionGroup) {
        for (UMythicSettingRowBase *Row : ActiveRows) {
            if (!Row || IsGroupHeading(Row->GetDefinition())) continue;
            Row->SetNavigationRuleExplicit(EUINavigation::Up, Anchor);
            break;
        }
    }
    const int32 Count = TabButtons.Num();
    for (int32 Index = 0; Index < Count; ++Index) {
        auto *Tab = TabButtons[Index].Get();
        Tab->SetNavigationRuleExplicit(EUINavigation::Left, TabButtons[(Index + Count - 1) % Count]);
        Tab->SetNavigationRuleExplicit(EUINavigation::Right, TabButtons[(Index + 1) % Count]);
        if (Entry) Tab->SetNavigationRuleExplicit(EUINavigation::Down, Entry);
    }
    PushChrome();
    RequestFocusInView();
}

void UMythicSettingsScreenBase::BuildSections() {
    if (!Rail || !SectionButtonClass) return;
    ShowFieldHelp(true);
    SectionReturn.Reset();
    if (SectionGroup) SectionGroup->RemoveAll();
    for (auto* Child : Rail->GetAllChildren()) {
        auto* Button = CastChecked<UMythicJourneyButton>(Child);
        Button->OnClicked().RemoveAll(this);
        Button->OnFocusReceived().RemoveAll(this);
        Button->OnFocusLost().RemoveAll(this);
        if (Button->GetSelected()) Button->ClearSelection();
        Button->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
        Button->SetNavigationRuleBase(EUINavigation::Next, EUINavigationRule::Escape);
        FieldPool.Release(Button);
    }
    Rail->ClearChildren();
    SectionTitles.Reset();
    SectionGroup = nullptr;
    if (ActiveCategory == ControlsCategory) {
        SectionTitles = ControlsPage->GetBindingSections();
        if (!ActiveRows.IsEmpty()) SectionTitles.Add(NSLOCTEXT("Mythic", "InputPreferences", "Preferences"));
    } else {
        for (const auto &Row : ActiveRows) {
            const auto &Def = Row->GetDefinition();
            if (!Def.Group.IsEmpty() && !SectionTitles.ContainsByPredicate(
                    [&Def](const FText &Name) { return Name.EqualTo(Def.Group); })) {
                SectionTitles.Add(Def.Group);
            }
        }
    }
    if (SectionTitles.Num() < 2) {
        RefreshSectionShortcut();
        return;
    }
    SectionGroup = NewObject<UCommonButtonGroupBase>(this);
    SectionGroup->SetSelectionRequired(true);
    UCommonButtonBase *Previous = nullptr;
    for (int32 Index = 0; Index < SectionTitles.Num(); ++Index) {
        auto *Button = FieldPool.GetOrCreateInstance<UMythicJourneyButton>(SectionButtonClass);
        Button->SetChoice(SectionTitles[Index], nullptr);
        if (Button->Shortcut) FMythicActionRim::Attach(*Button->Shortcut);
        Button->SetIsSelectable(true);
        Button->OnFocusReceived().AddUObject(this, &ThisClass::ShowFieldHelp, false);
        Button->OnFocusLost().AddUObject(this, &ThisClass::ShowFieldHelp, true);
        Button->OnClicked().AddUObject(this, &ThisClass::GoToSection, Index);
        Rail->AddChild(Button);
        SectionGroup->AddWidget(Button);
        if (Previous) {
            Button->SetNavigationRuleExplicit(EUINavigation::Up, Previous);
            Previous->SetNavigationRuleExplicit(EUINavigation::Down, Button);
        } else if (TabButtons.IsValidIndex(ActiveCategory)) {
            Button->SetNavigationRuleExplicit(EUINavigation::Up, TabButtons[ActiveCategory]);
        }
        Button->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Stop);
        Previous = Button;
    }
    SectionScroll->ScrollToStart();
    RefreshSectionShortcut();
}

void UMythicSettingsScreenBase::ShowFieldHelp(bool bShow) {
    // A section cannot clear a binding or reset the field we just left.
    bBrowsingSections = !bShow;
    if (IsActivated() && !bLeavingSettings) RefreshActionBar();
    if (Text_DetailBody) UMythicUIManagerSubsystem::Transition(
        Text_DetailBody, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

UWidget *UMythicSettingsScreenBase::SectionTarget(int32 Index) const {
    if (!SectionTitles.IsValidIndex(Index)) return nullptr;
    const bool bBindings = ActiveCategory == ControlsCategory;
    if (bBindings && ControlsPage->GetBindingSections().IsValidIndex(Index)) {
        return ControlsPage->FindBindingSection(SectionTitles[Index]);
    }
    for (const auto &Row : ActiveRows) {
        const auto &Def = Row->GetDefinition();
        if (!IsGroupHeading(Def) && (bBindings || Def.Group.EqualTo(SectionTitles[Index]))) return Row;
    }
    return nullptr;
}

void UMythicSettingsScreenBase::GoToSection(int32 Index) {
    if (IsTurningPage() || ControlsPage->IsCapturing() || !GetOwningPlayer()) return;
    UWidget *Target = SectionTarget(Index);
    if (!Target) return;
    if (Index == ReturnSectionIndex && SectionReturn.IsValid()
        && SectionReturn->IsVisible()) {
        Target = SectionReturn.Get();
    } else if (ActiveCategory == ControlsCategory) {
        SectionStart = ControlsPage->GetBindingSections().IsValidIndex(Index) ? Target : ActiveRows[0].Get();
    }
    SectionReturn.Reset();
    RefreshSectionShortcut();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Stroke);
    if (ActiveCategory == ControlsCategory || Target->IsVisible()) {
        Target->SetUserFocus(GetOwningPlayer());
        RequestFocusInView();
        return;
    }
    UMythicUIManagerSubsystem::Transition(CategoryContainers[ActiveCategory], ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::PresentSection, Index, ActiveCategory));
}

int32 UMythicSettingsScreenBase::FocusedSectionIndex() const {
    auto *Player = GetOwningPlayer();
    if (!Player || !SectionGroup || !Rail) return INDEX_NONE;
    for (int32 Index = 0; Index < Rail->GetChildrenCount(); ++Index) {
        // CommonButtonBase normally forwards focus to its inner button.
        const UWidget *Button = Rail->GetChildAt(Index);
        if (Button->HasUserFocus(Player) || Button->HasUserFocusedDescendants(Player)) return Index;
    }
    return INDEX_NONE;
}

FReply UMythicSettingsScreenBase::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (SectionGroup && !IsTurningPage() && CanCycleCategoryFromInput()) {
        const auto Key = Event.GetKey();
        if (!Key.IsGamepadKey() && SectionBinding.IsValid()) {
            // Slate would consume a mapped Tab as ordinary Next before CommonUI could see it.
            const auto *Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetOwningLocalPlayer());
            if (Input && Input->QueryKeysMappedToAction(SectionAction).Contains(Key)) {
                if (!Event.IsRepeat()) SwitchSectionFocus();
                return FReply::Handled();
            }
        }
        const int32 Section = FocusedSectionIndex();
        if (Section != INDEX_NONE && FMythicInputStep::FromKey(Key).Delta > 0) {
            if (!Event.IsRepeat()) GoToSection(Section);
            return FReply::Handled();
        }
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

void UMythicSettingsScreenBase::PresentSection(int32 Index, int32 Category) {
    if (Category != ActiveCategory || !SectionTitles.IsValidIndex(Index) || bLeavingSettings) return;
    auto *Target = Cast<UMythicSettingRowBase>(SectionTarget(Index));
    if (!Target) return;
    UMythicSettingRowBase *Previous = nullptr;
    for (const auto &Row : ActiveRows) {
        const bool bCurrent = Row->GetDefinition().Group.EqualTo(SectionTitles[Index]);
        Row->SetVisibility(bCurrent ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        if (!bCurrent) continue;
        if (Previous) {
            Previous->SetNavigationRuleExplicit(EUINavigation::Down, Row);
            Previous->SetNavigationRuleExplicit(EUINavigation::Next, Row);
        }
        UWidget *Above = Previous ? static_cast<UWidget *>(Previous) : Rail->GetChildAt(Index);
        Row->SetNavigationRuleExplicit(EUINavigation::Up, Above);
        Row->SetNavigationRuleExplicit(EUINavigation::Previous, Above);
        Previous = Row;
    }
    if (Previous) {
        auto *Next = Rail->GetChildAt((Index + 1) % SectionTitles.Num());
        Previous->SetNavigationRuleExplicit(EUINavigation::Down, Next);
        Previous->SetNavigationRuleExplicit(EUINavigation::Next, Next);
    }
    if (auto *List = Cast<UScrollBox>(Category == PreviewCategory ? LensRows->GetParent() : ListScroll.Get())) {
        List->ScrollToStart();
    }
    auto *Content = CategoryContainers[Category].Get();
    if (!Content->IsVisible()) {
        UMythicUIManagerSubsystem::Transition(Content, ESlateVisibility::SelfHitTestInvisible);
        CategoryEntry = Target;
        SetFocusedRow(Target->GetDefinition());
        for (const auto &Tab : TabButtons) Tab->SetNavigationRuleExplicit(EUINavigation::Down, Target);
        Target->SetUserFocus(GetOwningPlayer());
    }
    HighlightSection(SectionTitles[Index]);
    RequestFocusInView();
}

void UMythicSettingsScreenBase::HighlightSection(const FText &Name) {
    if (!SectionGroup || Name.IsEmpty()) return;
    const int32 Index = SectionTitles.IndexOfByPredicate([&Name](const FText &Title) { return Title.EqualTo(Name); });
    if (Index == INDEX_NONE || Index == SectionGroup->GetSelectedButtonIndex()) return;
    SectionGroup->SelectButtonAtIndex(Index, false);
    RefreshSectionShortcut();
    SectionScroll->ScrollWidgetIntoView(Rail->GetChildAt(Index), false, EDescendantScrollDestination::IntoView);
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

void UMythicSettingsScreenBase::StopAudition(FName Except) {
    if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
        Audio->StopAudition(Except);
    }
}

void UMythicSettingsScreenBase::EnterCategory(int32 Index) {
    StopAudition();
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
    const int32 Section = FocusedSectionIndex();
    if (Section != INDEX_NONE) return Rail->GetChildAt(Section);
    if (Player) {
        for (const auto &Tab : TabButtons) {
            if (Tab->HasUserFocus(Player) || Tab->HasUserFocusedDescendants(Player)) return Tab;
        }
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
    StopAudition(Row.SourceName);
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
    for (const auto &Row : ActiveRows) {
        if (!Row) continue;
        const FName Key = Row->GetDefinition().SourceName;
        if (Key == FMythicDisplayMode::Resolution || Key == UMythicUserSettings::HUDPresetKey()
            || UMythicUserSettings::HUDKeys().Contains(Key)) Row->Redraw();
    }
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

void UMythicSettingsScreenBase::FitCategoryStrip() {
    if (!Tabs || TabButtons.IsEmpty() || ControlsPage->IsCapturing()) return;
    const float Available = Tabs->GetCachedGeometry().GetLocalSize().X;
    if (Available <= 0.f) return;
    // The selected label can be wider. Never measure names while they are hidden.
    if (FullStripWidth <= 0.f || !CompactTitle->IsVisible()) {
        float Width = 0.f;
        for (const auto &Tab : TabButtons) {
            if (Tab->GetDesiredSize().X <= 0.f) return;
            Width += Tab->GetDesiredSize().X;
        }
        if (const auto *Strip = Cast<UWrapBox>(Tabs)) Width += Strip->GetInnerSlotPadding().X * (TabButtons.Num() - 1);
        FullStripWidth = FMath::Max(FullStripWidth, Width);
    }
    const bool bCompact = Available < FullStripWidth;
    ShowTabNames(!bCompact);
    CompactTitle->SetVisibility(bCompact ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    FitFieldMargins();
    UpdateCompactTitle();
}

void UMythicSettingsScreenBase::ShowTabNames(bool bShow) {
    for (const auto &Tab : TabButtons) {
        if (auto *Name = Tab->GetWidgetFromName(FMythicUIStyle::Get().MenuButtonLabelName)) {
            Name->SetVisibility(bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        }
    }
}

void UMythicSettingsScreenBase::RefreshLanguage() {
    // A compact strip measured with hidden names would stay too small for the new language.
    FullStripWidth = 0.f;
    ShowTabNames(true);
    ScheduleReflow();
}

void UMythicSettingsScreenBase::UpdateCompactTitle() {
    if (!CompactTitle || !CompactTitle->IsVisible()) return;
    int32 Index = ActiveCategory;
    for (int32 I = 0; I < TabButtons.Num(); ++I) {
        const auto &Button = TabButtons[I];
        if (Button->IsHovered() || Button->HasUserFocus(GetOwningPlayer())) {
            Index = I;
            break;
        }
    }
    const auto *Loaded = GetCatalog();
    if (Loaded && Loaded->Categories.IsValidIndex(Index)) CompactTitle->SetText(Loaded->Categories[Index].Label);
}

void UMythicSettingsScreenBase::RefreshDisplayOptions(bool bReadMonitor) {
    if (!Draft || Draft->IsTestingDisplay()) return;
    Draft->ReadDisplayModes(bReadMonitor);
    for (const auto &Row : ActiveRows) {
        if (Row && Row->GetDefinition().Source == EMythicSettingSource::Special) Row->Redraw();
    }
    PushChrome();
}

void UMythicSettingsScreenBase::OnViewportResized(FViewport *Viewport, uint32) {
    const auto *World = GetWorld();
    const auto *Client = World ? World->GetGameViewport() : nullptr;
    if (Client && Client->Viewport == Viewport) {
        RefreshDisplayOptions(false);
        ScheduleReflow();
    }
}

void UMythicSettingsScreenBase::ScheduleReflow() {
    ResizeFrame = GFrameCounter;
    if (LayoutHandle.IsValid()) {
        FSlateApplication::Get().OnPostTick().Remove(LayoutHandle);
        LayoutHandle.Reset();
    }
    RequestFocusInView();
}

void UMythicSettingsScreenBase::NativeOnAddedToFocusPath(const FFocusEvent &InFocusEvent) {
    Super::NativeOnAddedToFocusPath(InFocusEvent);
    // A covering modal can keep the old layout cached through a resize.
    RequestFocusInView();
}

void UMythicSettingsScreenBase::RequestFocusInView() {
    if (LayoutHandle.IsValid() || !IsActivated() || bLeavingSettings) return;
    LayoutHandle = FSlateApplication::Get().OnPostTick().AddUObject(this, &ThisClass::BringFocusIntoView);
}

void UMythicSettingsScreenBase::BringFocusIntoView(float) {
    // Slate may still have the old layout in the frame that the viewport changes.
    if (ResizeFrame == GFrameCounter) return;
    FSlateApplication::Get().OnPostTick().Remove(LayoutHandle);
    LayoutHandle.Reset();
    if (!IsActivated() || bLeavingSettings) return;
    const bool bCompact = CompactTitle->IsVisible();
    FitCategoryStrip();
    if (bCompact != CompactTitle->IsVisible()) {
        // The focused row can move when the tabs change height.
        RequestFocusInView();
        return;
    }
    // Direct jumps reveal the first control. Ordinary movement and return visits keep the current scroll.
    const bool bJump = ActiveCategory == ControlsCategory && SectionStart.IsValid();
    UWidget *Target = bJump ? SectionStart.Get() : NativeGetDesiredFocusTarget();
    SectionStart.Reset();
    for (UWidget *Parent = Target; Parent && Parent != this;) {
        if (auto *Scroll = Cast<UScrollBox>(Parent)) {
            const auto Destination = bJump ? EDescendantScrollDestination::TopOrLeft : EDescendantScrollDestination::IntoView;
            Scroll->ScrollWidgetIntoView(Target, false, Destination, bJump ? 0.f : Scroll->GetNavigationScrollPadding());
            break;
        }
        if (auto *Panel = Parent->GetParent()) Parent = Panel;
        else Parent = Parent->GetTypedOuter<UUserWidget>();
    }
}

void UMythicSettingsScreenBase::OnRowsScrolled(float) {
    if (!IsActivated() || bLeavingSettings || bBrowsingSections || IsTurningPage() || LayoutHandle.IsValid()) return;
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (!Input || Input->GetCurrentInputType() == ECommonInputType::Gamepad) return;
    LayoutHandle = FSlateApplication::Get().OnPostTick().AddUObject(this, &ThisClass::FollowVisibleRows);
}

void UMythicSettingsScreenBase::FollowVisibleRows(float) {
    auto *Player = GetOwningPlayer();
    const bool bBindings = ActiveCategory == ControlsCategory;
    UScrollBox *List = bBindings ? ControlsPage->GetReadingScroll()
        : Cast<UScrollBox>(ActiveCategory == PreviewCategory ? LensRows->GetParent() : ListScroll.Get());
    const bool bReading = Player && IsActivated() && !bLeavingSettings && !bBrowsingSections && !IsTurningPage()
        && !ControlsPage->IsCapturing() && List && List->HasUserFocusedDescendants(Player);
    const bool bMoving = bReading && List->GetIsScrolling();
    if (bMoving) {
        if (!IsTouchInput()) return;
    } else {
        FSlateApplication::Get().OnPostTick().Remove(LayoutHandle);
        LayoutHandle.Reset();
        if (!bReading) return;
    }

    TArray<UWidget *> Targets;
    if (bBindings) ControlsPage->AppendBindingTargets(Targets);
    for (const auto &Row : ActiveRows) {
        if (!Row || IsGroupHeading(Row->GetDefinition())) continue;
        if (Row->FocusedNumber()) {
            if (!bMoving) {
                List->ScrollWidgetIntoView(Row.Get(), false, EDescendantScrollDestination::IntoView, List->GetNavigationScrollPadding());
            }
            return;
        }
        Targets.Add(Row);
    }

    const auto Host = List->GetCachedWidget();
    if (!Host) return;

    // Clipped rows can keep their last painted position after a long drag.
    TMap<const SWidget *, UWidget *> Fields;
    for (UWidget *Row : Targets) {
        if (!Row || !Row->IsVisible() || !Row->GetIsEnabled()) continue;
        if (auto Widget = Row->GetCachedWidget()) Fields.Add(Widget.Get(), Row);
    }

    const FGeometry &Layout = Host->GetCachedGeometry();
    const FSlateRect View = Layout.GetLayoutBoundingRect();
    UWidget *Nearest = nullptr;
    float Best = MAX_flt;
    const auto FindRow = [&](auto &Visit, const SWidget &Parent, const FGeometry &Geometry) -> bool {
        FArrangedChildren Children(EVisibility::Visible);
        Parent.ArrangeChildren(Geometry, Children);
        for (int32 Index = 0; Index < Children.Num(); ++Index) {
            const auto &Child = Children[Index];
            const FSlateRect Area = Child.Geometry.GetLayoutBoundingRect();
            if (Area.Bottom <= View.Top || Area.Top >= View.Bottom) continue;
            UWidget *Row = Fields.FindRef(&Child.Widget.Get());
            if (!Row) {
                if (Visit(Visit, *Child.Widget, Child.Geometry)) return true;
                continue;
            }
            if (Area.Top < View.Top || Area.Bottom > View.Bottom) continue;
            const float Center = Area.GetCenter().Y;
            if (Row->HasUserFocus(Player) || Row->HasUserFocusedDescendants(Player)) return true;
            const float Distance = FMath::Abs(Center - View.GetCenter().Y);
            if (Distance < Best) {
                Best = Distance;
                Nearest = Row;
            }
        }
        return false;
    };
    if (FindRow(FindRow, *Host, Layout)) return;
    if (!Nearest) return;

    // Changing focus during a swipe must not pull the list back under the finger.
    const auto Previous = List->GetScrollWhenFocusChanges();
    List->SetScrollWhenFocusChanges(EScrollWhenFocusChanges::NoScroll);
    Nearest->SetUserFocus(Player);
    List->SetScrollWhenFocusChanges(Previous);
}

void UMythicSettingsScreenBase::NativeOnDeactivated() {
    StopAudition();
    if (Draft) Draft->OnPreviewChanged.RemoveAll(this);
    FViewport::ViewportResizedEvent.Remove(ResizeHandle);
    FInternationalization::Get().OnCultureChanged().Remove(CultureHandle);
    CultureHandle.Reset();
    if (auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer())) {
        Input->OnInputMethodChangedNative.Remove(DeviceHandle);
    }
    if (MonitorHandle.IsValid() && FSlateApplication::IsInitialized()) {
        FSlateApplication::Get().GetPlatformApplication()->OnDisplayMetricsChanged().Remove(MonitorHandle);
        MonitorHandle.Reset();
    }
    if (LayoutHandle.IsValid() && FSlateApplication::IsInitialized()) {
        FSlateApplication::Get().OnPostTick().Remove(LayoutHandle);
        LayoutHandle.Reset();
    }
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnPreferenceSaveChanged.RemoveAll(this);
        Settings->OnInterfaceChanged.Remove(InterfaceHandle);
    }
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
    if (bCapturing) CompactTitle->SetVisibility(ESlateVisibility::Collapsed);
    CastChecked<UHorizontalBoxSlot>(StandardBody->Slot)->SetVerticalAlignment(bCapturing ? VAlign_Center : VAlign_Top);
    if (Text_DetailBody) Text_DetailBody->SetJustification(bCapturing ? ETextJustify::Center : ETextJustify::Left);
    FitFieldMargins();
    RequestFocusInView();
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
    SectionBinding.Unregister();
    SectionBinding = FUIActionBindingHandle();
    SectionReturn.Reset();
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
    StopAudition();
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

void UMythicSettingsScreenBase::AskAboutDisplay(FIntPoint Size) {
    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer());
    if (!Prompt) {
        Draft->EndDisplayTrial(false);
        RefreshRows();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        return;
    }
    Prompt->Ask(FText::Format(NSLOCTEXT("MythicSettings", "KeepDisplay", "Keep this display at {0}?"),
                              FMythicDisplayMode::Dimensions(Size)),
        FText::GetEmpty(), NSLOCTEXT("MythicSettings", "Keep", "Keep"),
        NSLOCTEXT("MythicSettings", "Revert", "Revert"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
            const bool bKeep = Answer == EMythicPromptAnswer::Confirmed && IsActivated() && !bLeavingSettings;
            if (Draft->EndDisplayTrial(bKeep)) {
                CommitApply(true);
            } else if (IsActivated() && !bLeavingSettings) {
                RefreshRows();
            }
        }));
    Prompt->SetDeadline(DisplayTrialSeconds, NSLOCTEXT("MythicSettings", "DisplayCountdown",
        "Your previous display returns in {0} {0}|plural(one=second,other=seconds)."));
}

void UMythicSettingsScreenBase::CommitApply(bool bKeptDisplay) {
    if (Draft->IsTestingDisplay()) return;
    if (const auto Trial = Draft->TryDisplay()) {
        AskAboutDisplay(Trial->Size);
        return;
    }
    // Changing the host's rules needs no display reconfiguration on this machine.
    auto *Settings = bKeptDisplay || Draft->HasLocalChanges() ? UMythicUserSettings::Get() : nullptr;
    const FIntPoint Resolution = Settings ? Settings->GetScreenResolution() : FIntPoint::ZeroValue;
    const auto WindowMode = Settings ? Settings->GetFullscreenMode() : EWindowMode::Windowed;
    const bool bViewOnly = Draft->OnlyCameraAndScaleChanged();
    Draft->CommitStaged();
    if (Settings) {
        // The saved resolution may differ from the player's live window after a manual resize.
        if (!bKeptDisplay && (Resolution != Settings->GetScreenResolution() || WindowMode != Settings->GetFullscreenMode())) {
            Settings->SavePreferences(true);
        } else if (bViewOnly) {
            Settings->ApplyComfort();
        } else {
            Settings->ApplyNonResolutionSettings();
            Settings->SavePreferences();
        }
    }
    bPendingApply = false;
    RefreshRows();
    OnPendingApplyChanged();
    OnCategoryChanged();
}

void UMythicSettingsScreenBase::RestoreDefaults() {
    StopAudition();
    if (!Draft || !IsActivated() || bLeavingSettings || IsReadingBindings() || IsEditingNumber() || IsTurningPage()) return;
    using Scope = EMythicDefaultScope;
    const auto *Data = GetCatalog();
    if (!Data || !Data->Categories.IsValidIndex(ActiveCategory)) return;
    const auto &Page = Data->Categories[ActiveCategory];
    if (Page.Id != FocusedRow.Category) return;
    const auto Changed = Draft->ChangedDefaults(Data, FocusedRow, Scope::Page);
    if (Changed.IsEmpty()) return;

    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer());
    if (!Prompt) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        return;
    }

    const auto &Selection = Changed.Num() == 1 ? Changed[0] : FocusedRow;
    TArray<FMythicPromptChoice> ResetChoices;
    const auto Offer = [&](Scope Extent, const FText &Caption, UMaterialInterface *Mark) {
        ResetChoices.Add({Caption, Mark, FSimpleDelegate::CreateWeakLambda(this, [this, Selection, Extent] {
            if (!IsActivated() || bLeavingSettings) return;
            Draft->RestoreDefaults(GetCatalog(), Selection, Extent);
            RefreshRows();
        })});
    };

    // Each option must have a distinct outcome, even if only one field was changed on this page.
    const bool bField = Changed.ContainsByPredicate([&](const auto &Row) { return Row.SourceName == Selection.SourceName; });
    if (bField) {
        Offer(Scope::Field, FText::Format(NSLOCTEXT("MythicSettings", "RestoreField", "Set {0} to {1}"),
                                         Selection.Label, Draft->DefaultText(Selection)), ResetFieldMark);
    }
    const int32 Total = Changed.Num();
    const int32 Group = Draft->ChangedDefaults(Data, Selection, Scope::Section).Num();
    if (Group > (bField ? 1 : 0) && Group < Total && !Selection.Group.IsEmpty()) {
        Offer(Scope::Section, FText::Format(NSLOCTEXT("MythicSettings", "RestoreSection",
            "Reset {Name}  ·  {Count} {Count}|plural(one=change,other=changes)"),
            FFormatNamedArguments{{TEXT("Name"), Selection.Group}, {TEXT("Count"), Group}}), ResetGroupMark);
    }
    if (Total > 1) {
        Offer(Scope::Page, FText::Format(NSLOCTEXT("MythicSettings", "RestorePage",
            "Reset {Page}  ·  {Count} {Count}|plural(one=change,other=changes)"),
            FFormatNamedArguments{{TEXT("Page"), Page.Label}, {TEXT("Count"), Total}}), Page.Print);
    }
    // The catalogue keeps local preferences and the host's rules in separate reset scopes.
    const FText Effect = Changed[0].Source == EMythicSettingSource::SessionRule
        ? NSLOCTEXT("MythicSettings", "RuleResetChoices", "Review first. Applying these rules affects everyone in this world.")
        : NSLOCTEXT("MythicSettings", "LocalResetChoices", "Review before applying.");
    Prompt->AskChoices(NSLOCTEXT("MythicSettings", "RestoreQuestion", "Restore defaults?"), Effect,
                       NSLOCTEXT("MythicSettings", "LeaveDefaults", "Cancel"), MoveTemp(ResetChoices));
}

bool UMythicSettingsScreenBase::IsEditingNumber() const {
    return ActiveRows.ContainsByPredicate([](const auto &Row) { return Row && Row->FocusedNumber(); });
}

bool UMythicSettingsScreenBase::CanCycleCategoryFromInput() const {
    if (!IsActivated() || bLeavingSettings || IsEditingNumber() || (ControlsPage && ControlsPage->IsCapturing())) return false;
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
    RefreshSectionShortcut();
    RefreshCategoryHints();
}

bool UMythicSettingsScreenBase::IsTouchInput() const {
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    return Input && Input->GetCurrentInputType() == ECommonInputType::Touch;
}

void UMythicSettingsScreenBase::RefreshSectionShortcut() {
    if (!SectionGroup || !PreviousCategoryBinding.IsValid() || !SectionAction) {
        SectionBinding.Unregister();
        SectionBinding = FUIActionBindingHandle();
        return;
    }
    if (!SectionBinding.IsValid()) {
        FBindUIActionArgs Args(SectionAction, false,
            FSimpleDelegate::CreateUObject(this, &ThisClass::SwitchSectionFocus));
        Args.InputMode = ECommonInputMode::Menu;
        Args.bConsumeInput = true;
        SectionBinding = RegisterUIActionBinding(Args);
    }
    const bool bTouch = IsTouchInput();
    for (int32 Index = 0; Index < Rail->GetChildrenCount(); ++Index) {
        auto *Section = CastChecked<UMythicJourneyButton>(Rail->GetChildAt(Index));
        if (auto *Hint = Section->Shortcut.Get()) {
            const bool bHere = !bTouch && Index == SectionGroup->GetSelectedButtonIndex();
            if (bHere) Hint->SetInputActionBinding(SectionBinding);
            UMythicUIManagerSubsystem::Transition(Hint, bHere
                ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        }
    }
}

void UMythicSettingsScreenBase::SwitchSectionFocus() {
    auto *Player = GetOwningPlayer();
    if (!Player || !SectionGroup || !CanCycleCategoryFromInput() || IsTurningPage()) return;
    const int32 Selected = SectionGroup->GetSelectedButtonIndex();
    if (!SectionTitles.IsValidIndex(Selected)) return;
    const int32 Index = FocusedSectionIndex();
    if (Index != INDEX_NONE) {
        GoToSection(Index);
        return;
    }
    ReturnSectionIndex = Selected;
    SectionReturn = ActiveCategory == ControlsCategory && IsReadingBindings()
        ? ControlsPage->GetBindingFocus() : static_cast<UWidget *>(CategoryEntry.Get());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Stroke);
    Rail->GetChildAt(Selected)->SetUserFocus(Player);
    RequestFocusInView();
}

void UMythicSettingsScreenBase::HandleCategoryInput(int32 Delta) {
    if (CanCycleCategoryFromInput()) CycleCategory(Delta);
}

void UMythicSettingsScreenBase::RefreshCategoryHints() {
    PreviousTabCue->SetInputActionBinding(PreviousCategoryBinding);
    NextTabCue->SetInputActionBinding(NextCategoryBinding);
    // TabCues also contains the touch destinations.
    const bool bBound = PreviousCategoryBinding.IsValid() && NextCategoryBinding.IsValid();
    const auto Hint = IsTouchInput() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible;
    for (auto *Cue : {PreviousTabCue.Get(), NextTabCue.Get()}) {
        UMythicUIManagerSubsystem::Transition(Cue, Hint);
    }
    UMythicUIManagerSubsystem::Transition(TabCues, bBound ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}
