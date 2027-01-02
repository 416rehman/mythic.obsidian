// Copyright Stellar Games. All Rights Reserved.

#include "UI/FrontEnd/MythicTitleScreen.h"
#include "UI/Widgets/MythicCollectionBar.h"

#include "Camera/CameraActor.h"
#include "CommonActionWidget.h"
#include "CommonButtonBase.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "CommonRotator.h"
#include "Components/Button.h"
#include "CommonSessionSubsystem.h"
#include "CommonTextBlock.h"
#include "CommonUIExtensions.h"
#include "CommonUserTypes.h"
#include "Components/EditableText.h"
#include "HAL/PlatformApplicationMisc.h"
#include "UI/Widgets/MythicTextEntry.h"
#include "UI/Menu/MythicAppearanceWidget.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/SizeBox.h"
#include "Components/StackBox.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Layout/WidgetPath.h"
#include "LoadingProcessTask.h"
#include "LoadingScreenManager.h"
#include "UI/Controls/MythicInputStep.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/OnlineFriendsInterface.h"
#include "Interfaces/OnlinePresenceInterface.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystem.h"
#include "TimerManager.h"
#include "OnlineSubsystemUtils.h"
#include "Player/MythicLocalPlayer.h"
#include "Settings/MythicPersistenceSettings.h"
#include "Settings/MythicSessionSettings.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "System/MythicGameInstance.h"
#include "UI/MythicTags_UI.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Settings/MythicSettingsScreenBase.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicButtonFeedback.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicTitle"

namespace {
using EHost = EMythicHostAccess;
using EPage = EMythicJourneyPage;
using ERecord = EMythicJourneyRecord;
using ECommand = EMythicJourneyCommand;
using ERecordState = EMythicRosterState;
using EOrder = EMythicGameOrder;

constexpr EHost LocalAccess[] = {EHost::Private, EHost::Public};
constexpr EHost OnlineAccess[] = {EHost::Private, EHost::Invitation, EHost::Friends, EHost::Public};

FText LocalNetworkUnavailable() {
    return LOCTEXT("LocalUnavailable", "Local network unavailable. You can still play privately.");
}

void FrameTitleForGuest(APlayerController *Controller) {
    // CameraActor skips auto-activation on clients. Each title window uses its own local seat.
    if (!Controller || Controller->GetNetMode() != NM_Client) return;
    const ULocalPlayer *Player = Controller->GetLocalPlayer();
    if (!Player) return;
    const int32 Seat = Player->GetIndexInGameInstance();
    if (Seat == INDEX_NONE) return;
    for (TActorIterator<ACameraActor> Camera(Controller->GetWorld()); Camera; ++Camera) {
        if (Camera->GetAutoActivatePlayerIndex() != Seat) continue;
        if (Controller->GetViewTarget() != *Camera) Controller->SetViewTarget(*Camera);
        return;
    }
}

FText FileStatus(ERecordState State) {
    switch (State) {
        case ERecordState::Older: return LOCTEXT("OlderCharacter", "Earlier game version");
        case ERecordState::Newer: return LOCTEXT("NewerCharacter", "Newer game version");
        case ERecordState::Unavailable: return LOCTEXT("UnreadableCharacter", "Save unavailable");
        case ERecordState::Ready: return FText();
    }
    return FText();
}
using ESound = EMythicInterfaceSound;

void Note(UCommonTextBlock *Text, const FText &Value) {
    Text->SetText(Value);
    Text->SetVisibility(Value.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

bool HasFocus(const UWidget *Widget, APlayerController *Player) {
    return Widget && Player && (Widget->HasUserFocus(Player) || Widget->HasUserFocusedDescendants(Player));
}

void ShowPrint(UMythicClothImage &Image, UMaterialInterface *Print) {
    if (!Print) return Image.SetVisibility(ESlateVisibility::Collapsed);
    Image.SetVisibility(ESlateVisibility::HitTestInvisible);
    const auto *Ink = Cast<UMaterialInstanceDynamic>(Image.GetBrush().GetResourceObject());
    if (Ink && Ink->Parent == Print) return;
    Image.SetBrushFromMaterial(Print);
    Image.SynchronizeProperties();
}

FText Summary(const FMythicCharacterMetadata &Entry) {
    if (Entry.bIsDead) return LOCTEXT("Fallen", "Fallen");
    return FText::Format(LOCTEXT("CharacterSummary", "Level {0}  ·  {1}"),
        FText::AsNumber(Entry.Level), FText::AsDate(Entry.LastPlayed, EDateTimeStyle::Short));
}
}

void UMythicJourneyButton::NativePreConstruct() {
    Super::NativePreConstruct();
    // The designer builds thumbnails even while required children are being added.
    if (IsDesignTime() && Shortcut) Shortcut->SetVisibility(ESlateVisibility::Collapsed);
    RefreshPrint(false);
}

void UMythicJourneyButton::AllowStep(bool bAllowed) {
    if (IsInteractionEnabled() == bAllowed) return;
    // Keep controller focus so reaching a stop never moves the next press to a neighbour.
    SetIsInteractionEnabled(bAllowed);
    ChoiceLight->RefreshFeedback();
}

void UMythicJourneyButton::MuteClick() {
    ChoiceLight->ActivationSound = ESound::Silent;
}

void UMythicJourneyButton::ShowShortcut() {
    if (!Shortcut) return;
    bShowShortcut = true;
    Shortcut->OnInputMethodChanged.AddUniqueDynamic(this, &ThisClass::RefreshPrint);
    Shortcut->OnInputIconUpdated.AddUniqueDynamic(this, &ThisClass::ShortcutReady);
    RefreshPrint(false);
}

void UMythicJourneyButton::ShortcutReady() {
    // On the first visit Common UI can supply the key before changing its visibility.
    ShowPrint(*Pictogram, nullptr);
}

void UMythicJourneyButton::RefreshPrint(bool) {
    // Common Input hides key glyphs on touch. Keep the action's own print in that space.
    if (Pictogram) ShowPrint(*Pictogram, bShowShortcut && Shortcut->IsVisible() ? nullptr : Print.Get());
}

#if WITH_EDITOR
void UMythicJourneyButton::PreviewChoice(bool bCurrent) {
    if (!ChoiceLight) return;
    ChoiceLight->SetRenderOpacity(bCurrent ? 1.f : 0.f);
    if (auto *Mark = GetWidgetFromName(ChoiceLight->FocusMark)) Mark->SetRenderOpacity(0.f);
}
#endif

void UMythicJourneyButton::SetChoice(const FText &Caption, UMaterialInterface *Picture, bool bEnabled) {
    if (IsDesignTime() && (!ChoiceLight || !Pictogram)) return;
    Print = Picture;
    FMythicUIStyle::SetCommand(this, Caption, bEnabled, ChoiceLight->ChoiceLabel);
    if (Caption.IsEmpty()) return;
    RefreshPrint(false);
    if (!IsDesignTime()) ChoiceLight->RefreshFeedback();
}

TConstArrayView<EMythicHostAccess> UMythicJourneySelector::HostChoices(bool bLocal) {
    if (bLocal) return LocalAccess;
    return OnlineAccess;
}

void UMythicJourneySelector::ShowAccess(EMythicHostAccess Policy) {
    ShowPrint(*Pictogram, Policies.FindRef(Policy));
}

void UMythicJourneySelector::ShowBrowse(EMythicBrowse Source) {
    ShowPrint(*Pictogram, Sources.FindRef(Source));
}

void UMythicJourneyRow::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    ShowRecord(*CastChecked<UMythicJourneyVM>(Object));
}

void UMythicJourneyRow::PaintSelection(bool bSelected) {
    const auto *List = GetOwningListView();
    MarkRecord(bSelected, List && (List->HasAnyUserFocus() || List->HasFocusedDescendants()));
}

void UMythicJourneyRow::MarkRecord(bool bSelected, bool bListFocused) {
    // A remembered result can remain selected while a different command owns the diamond.
    Super::PaintSelection(bSelected && bListFocused);
    const auto &Style = FMythicUIStyle::Get();
    NameText->SetColorAndOpacity(bSelected ? Style.AccentBright : Style.Ink);
}

void UMythicJourneyRow::ShowRecord(const UMythicJourneyVM &Entry) {
    ShowPrint(*Pictogram, Marks.FindRef(Entry.Record));
    NameText->SetText(Entry.Name);
    Note(DetailText, Entry.Detail);
}

void UMythicGameRow::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    // A recycled row may still have the column widths of a wider window.
    if (const auto *List = GetOwningListView()) FitColumns(List->GetCachedGeometry().GetLocalSize().X);
    const auto &Entry = *CastChecked<UMythicJourneyVM>(Object);
    // The reason appears beside Join so a page of full games need not repeat it.
    if (!Entry.bAvailable) DetailText->SetVisibility(ESlateVisibility::Collapsed);
    Restricted->SetVisibility(Entry.bAvailable ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    PeopleMark->SetVisibility(Entry.bAvailable && Entry.Capacity > 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    People->SetText(Entry.Capacity > 0
        ? FText::Format(LOCTEXT("Occupancy", "{0} / {1}"), FText::AsNumber(Entry.Players), FText::AsNumber(Entry.Capacity))
        : FText());
    Response->SetText(Entry.Latency != INDEX_NONE
        ? FText::Format(LOCTEXT("ResponseTime", "{0} ms"), FText::AsNumber(Entry.Latency))
        : FText());
}

void UMythicGameRow::FitColumns(float ListWidth) {
    TravelFacts->SetOrientation(ListWidth < SideBySideWidth ? Orient_Vertical : Orient_Horizontal);
}

bool UMythicGameRow::IsNameClipped() const {
    const float Width = NameText->GetCachedGeometry().GetLocalSize().X;
    return Width > 0.f && NameText->GetDesiredSize().X > Width;
}

void UMythicGameRow::PaintSelection(bool bSelected) {
    Super::PaintSelection(bSelected);
    UMythicUIManagerSubsystem::Transition(ReadingLight,
        bSelected ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const auto &Style = FMythicUIStyle::Get();
    People->SetColorAndOpacity(bSelected ? Style.AccentBright : Style.Ink);
    Response->SetColorAndOpacity(bSelected ? Style.AccentBright : Style.InkSubtle);
}

void UMythicGameRow::NativeOnEntryReleased() {
    UMythicUIManagerSubsystem::CancelTransition(ReadingLight);
    ReadingLight->SetVisibility(ESlateVisibility::Collapsed);
    Super::NativeOnEntryReleased();
}

void UMythicTitleScreen::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    ComfortPool.ReleaseAllSlateResources();
}

void UMythicTitleScreen::NativeOnInitialized() {
    Super::NativeOnInitialized();
    FMythicActionRim::BindChoose(*ChooseSymbol);
    BreakAway->MuteClick();
    BreakAway->SetChoice(LOCTEXT("CancelJoin", "Cancel"), BreakAway->Print);
    BreakAway->OnClicked().AddUObject(this, &ThisClass::CancelJoin);
    for (auto *Button : {QuitBtn.Get(), ReturnBtn.Get(), BreakAway.Get()}) {
        if (!Button->Shortcut) continue;
        FMythicActionRim::BindBack(*Button->Shortcut);
        Button->ShowShortcut();
    }
    DefaultChoice = ChooseLabel->GetText();
    ChooseSymbol->OnInputMethodChanged.AddUniqueDynamic(this, &ThisClass::DeviceChanged);

    const auto Bind = [this](UCommonButtonBase *Button, auto Callback) {
        Button->OnFocusReceived().AddUObject(this, &ThisClass::Remember, static_cast<UWidget *>(Button));
        Button->OnClicked().AddWeakLambda(this, [this, Button, Callback] {
            if (!IsActivated() || bWaiting || TurningTo) return;
            Remember(Button);
            Callback();
        });
    };
    // Opening the roster, creating a character and travelling each have their own response.
    ContinueBtn->MuteClick();
    Bind(ContinueBtn, [this] { Continue(); });
    Bind(CharactersBtn, [this] { Show(EPage::Characters); });
    Bind(HostBtn, [this] {
        Hosting = OnLocalNetwork() || !CanUseOnlinePlay() ? EHost::Private : EHost::Friends;
        Show(EPage::Host);
    });
    Bind(JoinBtn, [this] { Show(EPage::Join); });
    Bind(OptionsBtn, [this] { OpenSettings(); });
    Bind(CreditsBtn, [this] { Show(EPage::Credits); });
    Bind(QuitBtn, [this] { GetGameInstance<UMythicGameInstance>()->AskToQuit(); });
    Forward->OnPressed().AddWeakLambda(this, [this] {
        PressedGame = Page == EPage::Join && !OffscreenGame.IsValid() ? Selected() : nullptr;
    });
    Bind(Forward, [this] {
        // Releasing Show selection must never join a game that has scrolled back into view.
        if (Page == EPage::Join && !OffscreenGame.IsValid() && Selected() != PressedGame.Get()) return;
        Choose();
    });
    Bind(Alternate, [this] { Other(); });
    ErasePrint = Erase->Print;
    Bind(Erase, [this] {
        if (Page == EPage::Join && bCanChangeVisitor) {
            AfterRoster = EPage::Join;
            Show(EPage::Characters);
        } else if (Page == EPage::Characters) {
            ConfirmErase();
        }
    });
    Bind(ReturnBtn, [this] { NativeOnHandleBackAction(); });
    HostExplanations->OnReflow.AddWeakLambda(this, [this] {
        if (HostExplanations->IsVisible()) ShowHostHelp();
    });
    AccessChoice->OnFocusReceived().AddUObject(this, &ThisClass::Remember, static_cast<UWidget *>(AccessChoice));
    AccessChoice->OnRotatedEvent.AddWeakLambda(this, [this](int32 Index, bool) {
        if (TurningTo || bChangingPage || bWaiting) return;
        if (Page == EPage::Join) {
            if (OnLocalNetwork()) return;
            Browse = static_cast<EMythicBrowse>(Index);
            UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change);
            Show(EPage::Join);
            return;
        }
        const auto Choices = UMythicJourneySelector::HostChoices(OnLocalNetwork());
        if (Page != EPage::Host || !Choices.IsValidIndex(Index)) return;
        Hosting = Choices[Index];
        Remember(AccessChoice);
        Note(Notice(), FText());
        RefreshButtons();
        UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change);
    });
    AccessChoice->OnClicked().AddUObject(AccessChoice.Get(), &UCommonRotator::ShiftTextRight);
    AccessLeft->OnClicked.AddDynamic(AccessChoice.Get(), &UCommonRotator::ShiftTextLeft);
    AccessRight->OnClicked.AddDynamic(AccessChoice.Get(), &UCommonRotator::ShiftTextRight);
    NameField->Editor->OnTextChanged.AddDynamic(this, &ThisClass::NameChanged);
    NameField->Editor->OnTextCommitted.AddDynamic(this, &ThisClass::NameCommitted);
    FullGameName->SetColorAndOpacity(FMythicUIStyle::Get().AccentBright);
    FindGame->Connect(*GameList, ReturnBtn);
    GameWindow->OnReflow.AddUObject(this, &ThisClass::FitGameRows);
    GameList->OnListViewScrolled().AddWeakLambda(this, [this](float, float) { QueueGameRead(); });
    GameList->OnEntryWidgetGenerated().AddWeakLambda(this, [this](UUserWidget &Row) {
        if (GameList->GetEntryWidgetFromItem(GameList->GetSelectedItem()) == &Row) {
            QueueGameRead();
        }
    });
    FindGame->BindOrder(*OrderControls, *PreviousOrderKey, *NextOrderKey,
        TDelegate<void(int32)>::CreateUObject(this, &ThisClass::ChangeOrder));
    PreviousOrder->OnClicked().AddUObject(this, &ThisClass::ChangeOrder, -1);
    NextOrder->OnClicked().AddUObject(this, &ThisClass::ChangeOrder, 1);
    CycleOrder->OnClicked().AddUObject(this, &ThisClass::ChangeOrder, 1);
    FindGame->OnFilterChanged.BindUObject(this, &ThisClass::FilterDirectory);
    FindGame->PageSource.BindWeakLambda(this, [this]() -> UListView * {
        return Page == EPage::Join && !TurningTo && !bWaiting && !BrowseResults.IsEmpty() ? GameList.Get() : nullptr;
    });
    for (auto *List : {Records.Get(), GameList.Get()}) {
        List->OnItemSelectionChanged().AddUObject(this, &ThisClass::OnSelection);
        List->OnItemClicked().AddUObject(this, &ThisClass::OnItemChosen);
        List->OnItemDoubleClicked().AddUObject(this, &ThisClass::OpenRecord);
    }
}

UListView *UMythicTitleScreen::ActiveList() const {
    return Page == EPage::Join ? GameList.Get() : Records.Get();
}

UCommonTextBlock *UMythicTitleScreen::Notice() const {
    return Page == EPage::Title ? TitleNotice.Get() : Message.Get();
}

void UMythicTitleScreen::DeviceChanged(bool) {
    if (IsActivated()) RefreshChoiceCue();
}

void UMythicTitleScreen::RefreshChoiceCue(const FWidgetPath *Next) {
    if (!ChooseSymbol->IsVisible() || Page == EPage::Credits || Page == EPage::Create) {
        UMythicUIManagerSubsystem::Transition(ChooseSpace, ESlateVisibility::Collapsed);
        return;
    }
    const auto *Control = BrowseResults.IsEmpty() ? nullptr : FindGame->FocusedControl(Next);
    const auto Focused = [&](const UWidget *Widget) {
        return Next ? Next->ContainsWidget(Widget->GetCachedWidget().Get()) : HasFocus(Widget, GetOwningPlayer());
    };
    const bool bUnavailable = Focused(ReturnBtn) || Focused(QuitBtn) || (bSearching && Focused(Alternate))
        || (Focused(ActiveList()) && (!Forward->IsVisible() || !Forward->GetIsEnabled()));
    FText Caption = DefaultChoice;
    if (Control && Control->IsA<UEditableText>()) {
        Caption = FPlatformApplicationMisc::RequiresVirtualKeyboard() ? LOCTEXT("EditSearch", "Edit")
            : FindGame->Matches().IsEmpty() ? LOCTEXT("FinishSearch", "Done") : LOCTEXT("ReadMatches", "Results");
    }
    ChooseLabel->SetText(Caption);
    UMythicUIManagerSubsystem::Transition(ChooseSpace,
        bUnavailable ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UMythicTitleScreen::AcceptRecord() {
    if (bWaiting) return;
    if (!BrowseResults.IsEmpty() && FindGame->HandleAccept()) return;
    if (ActiveList()->IsVisible() && HasFocus(ActiveList(), GetOwningPlayer())) Choose();
}

void UMythicTitleScreen::ReleaseRecordAction() {
    if (!RecordAction.IsValid()) return;
    RemoveActionBinding(RecordAction);
    RecordAction.Unregister();
}

void UMythicTitleScreen::NativeOnFocusChanging(const FWeakWidgetPath &Previous, const FWidgetPath &Next, const FFocusEvent &Event) {
    Super::NativeOnFocusChanging(Previous, Next, Event);
    const auto *Local = GetOwningLocalPlayer();
    const auto User = Local ? Local->GetSlateUser() : nullptr;
    if (!User || static_cast<uint32>(User->GetUserIndex()) != Event.GetUser()) return;
    const bool bFocused = IsActivated() && ActiveList()->IsVisible() && Next.ContainsWidget(ActiveList()->GetCachedWidget().Get());
    // A window activation can lose the whole Slate path. Restore the field or list
    // the player actually used, even when the last command was Sign in or Delete.
    if (IsActivated() && Page != EPage::Title && !TurningTo) {
        if (bFocused) PageFocus = ActiveList();
        else if (NameField->IsVisible() && Next.ContainsWidget(NameField->GetCachedWidget().Get())) PageFocus = NameField->Editor.Get();
        else if (!BrowseResults.IsEmpty()) {
            if (auto *Control = FindGame->FocusedControl(&Next)) PageFocus = Control;
        }
    }
    if (bFocused != Previous.ContainsWidget(ActiveList()->GetCachedWidget().Get())) {
        if (auto *Selected = ActiveList()->GetSelectedItem()) {
            if (auto *Row = Cast<UMythicJourneyRow>(ActiveList()->GetEntryWidgetFromItem(Selected))) Row->MarkRecord(true, bFocused);
        }
    }
    if (IsActivated() && !TurningTo) RefreshChoiceCue(&Next);
    const auto *Control = IsActivated() && !BrowseResults.IsEmpty() ? FindGame->FocusedControl(&Next) : nullptr;
    const bool bFilter = Control && (!Control->IsA<UEditableText>() || !FPlatformApplicationMisc::RequiresVirtualKeyboard());
    if (!bFocused && !bFilter) {
        ReleaseRecordAction();
        return;
    }

    // A synthetic click at the centre of a long list can open a different save.
    if (const auto *Click = ICommonInputModule::GetSettings().GetEnhancedInputClickAction(); Click && !RecordAction.IsValid()) {
        FBindUIActionArgs Args(Click, false, FSimpleDelegate::CreateUObject(this, &ThisClass::AcceptRecord));
        Args.InputMode = ECommonInputMode::Menu;
        RecordAction = RegisterUIActionBinding(Args);
    }
}

FReply UMythicTitleScreen::NativeOnMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) {
    if (Page == EPage::Title && Event.GetEffectingButton() == EKeys::LeftMouseButton) {
        // Slate can refocus the viewport after a handled click unless the reply names the target.
        if (!bWaiting && !TurningTo) {
            if (UWidget *Target = NativeGetDesiredFocusTarget()) {
                return FReply::Handled().SetUserFocus(Target->TakeWidget(), EFocusCause::Mouse);
            }
        }
        return FReply::Handled();
    }
    return Super::NativeOnMouseButtonDown(Geometry, Event);
}

FReply UMythicTitleScreen::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (bWaiting) return Super::NativeOnPreviewKeyDown(Geometry, Event);
    if (!BrowseResults.IsEmpty()) {
        if (FindGame->PreviewShortcut(Event)) return FReply::Handled();
        if (FindGame->IsSearching() && FSlateApplication::Get().GetNavigationActionFromKey(Event) == EUINavigationAction::Back) {
            if (!Event.IsRepeat()) NativeOnHandleBackAction();
            return FReply::Handled();
        }
    }
    // Let Back leave the page even when the native editor would consume Escape.
    if (NameField->IsVisible() && HasFocus(NameField, GetOwningPlayer())
        && FSlateApplication::Get().GetNavigationActionFromKey(Event) == EUINavigationAction::Back) {
        if (!Event.IsRepeat()) NativeOnHandleBackAction();
        return FReply::Handled();
    }
    if (ActiveList()->IsVisible() && HasFocus(ActiveList(), GetOwningPlayer()) && FMythicInputStep::FromKey(Event.GetKey()).bAccept) {
        if (!Event.IsRepeat()) Choose();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

void UMythicTitleScreen::Remember(UWidget *Widget) {
    if (TurningTo) return;
    if (Page == EPage::Title) TitleFocus = Widget;
    else PageFocus = Widget;
}

UWidget *UMythicTitleScreen::NativeGetDesiredFocusTarget() const {
    if (bWaiting && Page == EPage::Join) return BreakAway;
    if (Page == EPage::Create) return Creator->GetDesiredFocusTarget();
    if (!BrowseResults.IsEmpty() && FindGame->HasControlsFocus()) return FindGame->FocusedControl();
    if (Page != EPage::Title && NameField->IsVisible() && HasFocus(NameField, GetOwningPlayer())) return NameField->Editor;
    if (Page != EPage::Title && ActiveList()->IsVisible() && HasFocus(ActiveList(), GetOwningPlayer())) return ActiveList();
    UWidget *Last = Page == EPage::Title ? TitleFocus.Get() : PageFocus.Get();
    if (Last == ActiveList() && !ActiveList()->GetNumItems()) Last = nullptr;
    if (Last == AccessChoice.Get() && !AccessControls->IsVisible()) Last = nullptr;
    if (const auto *Row = Cast<UMythicSettingRowBase>(Last)) {
        if (auto *Number = Row->FocusedNumber()) return Number;
    }
    if (Last && Last->IsVisible() && Last->GetIsEnabled()) return Last;
    if (Page == EPage::Title) return ContinueBtn;
    if (Page == EPage::Comfort) return Forward;
    if (AccessControls->IsVisible() && (Page == EPage::Host
        || (Page == EPage::Join && !GetGameInstance<UMythicGameInstance>()->GetRequestedSession()))) return AccessChoice;
    if (ActiveList()->GetNumItems() && ActiveList()->GetIsEnabled()) return ActiveList();
    UCommonButtonBase *CommandsInOrder[] = {Forward, Alternate, ReturnBtn};
    for (auto *Button : CommandsInOrder) {
        if (Button->IsVisible() && Button->GetIsEnabled()) return Button;
    }
    return nullptr;
}

void UMythicTitleScreen::NativeOnActivated() {
    Super::NativeOnActivated();
    SetVisibility(ESlateVisibility::Visible);
    auto *Game = GetGameInstance<UMythicGameInstance>();
    if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Player->CancelVisit();
    Game->OnInvitation.AddUObject(this, &ThisClass::ShowInvitation);
    const auto Report = [this](const UMythicGameInstance::FTravelProblem &Problem) {
        if (Problem.Reason.IsEmpty()) return;
        const bool bRetry = Problem.bReturnToJoin && Page == EPage::Title && !TurningTo;
        HandleError(Problem.Reason, bRetry);
        if (bRetry) {
            // CommonUI may still have Continue as its leaf when the loading layer releases input.
            ClearFocusRestorationTarget();
            JoinBtn->SetUserFocus(GetOwningPlayer());
        }
    };
    Game->OnJourneyError.AddWeakLambda(this, Report);
    if (auto *Loader = Game->GetSubsystem<ULoadingScreenManager>()) {
        Loader->OnConnectionCancelled.AddWeakLambda(this, [this] {
            if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Player->CancelVisit();
            if (bWaiting) {
                SetPending(false);
                // By the time the net driver is connecting, the platform has already joined the session.
                if (auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>()) Sessions->CleanUpSessions();
            }
            Note(Notice(), FText());
            RefreshButtons();
            RequestRefreshFocus();
        });
    }
    if (const auto Sessions = Game->GetSubsystem<UCommonSessionSubsystem>()) {
        Sessions->OnCreateSessionCompleteEvent.AddUObject(this, &ThisClass::SessionFinished);
        Sessions->OnJoinSessionCompleteEvent.AddUObject(this, &ThisClass::SessionFinished);
    }
    if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
        Player->OnLoginResult.AddWeakLambda(this, [this](bool bSucceeded) {
            if (!IsActivated()) return;
            ReleaseStartupProfile();
            if (!bSucceeded && (Page == EPage::Host || Page == EPage::Join)) {
                RefreshButtons();
                Explain(LOCTEXT("SignInUnavailable", "Could not sign in. Check your connection and try again."));
            } else {
                UpdateTitle();
            }
        });
    }
    if (const auto Identity = Online::GetIdentityInterface(GetWorld())) {
        IdentityChange = Identity->AddOnLoginStatusChangedDelegate_Handle(GetOwningLocalPlayer()->GetLocalPlayerIndex(),
            FOnLoginStatusChangedDelegate::CreateWeakLambda(this, [this](int32, ELoginStatus::Type, ELoginStatus::Type, const FUniqueNetId &) {
                RefreshIdentity();
            }));
    }

    const auto JourneyError = Game->TakeJourneyError();
    if (JourneyError.bReturnToJoin) TitleFocus = JoinBtn.Get();
    if (bFirstActivation) {
        bFirstActivation = false;
        FrameTitleForGuest(GetOwningPlayer());
        // The title can activate before GameInstance::OnStart requests the platform identity.
        GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::ReadStartupProfile);
        const auto *Settings = UMythicUserSettings::Get();
        const bool bWelcome = Settings && !Settings->HasSeenComfort();
        // Hide the scale box with its content so its next prepass never inherits a zero-height slot.
        TitleFit->SetVisibility(ESlateVisibility::Collapsed);
        Journey->SetVisibility(ESlateVisibility::Collapsed);
        Present(bWelcome ? EPage::Comfort : Game->GetRequestedSession() ? EPage::Join : EPage::Title, FText());
    } else {
        if (Page == EPage::Comfort) PrepareComfort();
        UpdateTitle();
        RefreshButtons();
        if (Game->GetRequestedSession()) ShowInvitation();
    }
    Report(JourneyError);
    RequestRefreshFocus();
}

void UMythicTitleScreen::ReadStartupProfile() {
    const auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    if (!IsActivated() || !Player || !Player->IsSigningIn()) return;
    UpdateTitle();
    const auto *Loader = GetGameInstance()->GetSubsystem<ULoadingScreenManager>();
    if (Page != EPage::Title || !Loader || !Loader->IsStartupCover()
        || !Player->IsRestoringLogin() || RosterWaitSeconds <= 0.f) return;

    // Don't wait for a portal or make an offline player wait for the network timeout.
    StartupProfile = ULoadingProcessTask::CreateLoadingScreenProcessTask(this, TEXT("Reading the returning player's roster"));
    GetWorld()->GetTimerManager().SetTimer(ProfileDeadline, this, &ThisClass::ReleaseStartupProfile, RosterWaitSeconds);
}

void UMythicTitleScreen::ReleaseStartupProfile() {
    if (!StartupProfile) return;
    StartupProfile->Unregister();
    StartupProfile = nullptr;
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(ProfileDeadline);
}

void UMythicTitleScreen::NativeOnDeactivated() {
    ReleaseStartupProfile();
    ++TitleRevision;
    ++OpenRevision;
    ReleaseRecordAction();
    if (TurningTo) {
        TurningTo.Reset();
        if (Page == EPage::Join) UMythicUIManagerSubsystem::Transition(BrowserPane, ESlateVisibility::SelfHitTestInvisible);
        UMythicUIManagerSubsystem::Transition(ChapterBody(), ESlateVisibility::SelfHitTestInvisible);
    }
    StopSearch();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Wait);
    if (auto *Game = GetGameInstance<UMythicGameInstance>()) {
        Game->OnInvitation.RemoveAll(this);
        Game->OnJourneyError.RemoveAll(this);
        if (auto *Loader = Game->GetSubsystem<ULoadingScreenManager>()) Loader->OnConnectionCancelled.RemoveAll(this);
        if (auto *Sessions = Game->GetSubsystem<UCommonSessionSubsystem>()) {
            Sessions->OnCreateSessionCompleteEvent.RemoveAll(this);
            Sessions->OnJoinSessionCompleteEvent.RemoveAll(this);
        }
    }
    if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
        Player->OnLoginResult.RemoveAll(this);
    }
    if (IdentityChange.IsValid() && GetOwningLocalPlayer()) {
        if (const auto Identity = Online::GetIdentityInterface(GetWorld())) {
            Identity->ClearOnLoginStatusChangedDelegate_Handle(GetOwningLocalPlayer()->GetLocalPlayerIndex(), IdentityChange);
        }
        IdentityChange.Reset();
    }
    Super::NativeOnDeactivated();
}

UMythicSaveGameSubsystem *UMythicTitleScreen::Saves() const {
    return GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>();
}

bool UMythicTitleScreen::CanUseOnlinePlay() const {
    const auto Identity = Online::GetIdentityInterface(GetWorld());
    auto *Player = GetOwningLocalPlayer();
    return Player && Identity && Online::GetSessionInterface(GetWorld()) && Player->GetPreferredUniqueNetId().IsValid()
        && Identity->GetLoginStatus(Player->GetLocalPlayerIndex()) == ELoginStatus::LoggedIn;
}

bool UMythicTitleScreen::OnLocalNetwork() const {
    return UCommonSessionSubsystem::UsesLocalNetwork(GetWorld());
}

bool UMythicTitleScreen::NeedsRosterRetry() const {
    return (Page == EPage::Host || Page == EPage::Characters || (Page == EPage::Join && CanUseOnlinePlay()))
        && !Saves()->HasReadableRoster();
}

void UMythicTitleScreen::RefreshIdentity() {
    VisitorId.Reset();
    {
        TGuardValue<bool> Changing(bChangingPage, true);
        NameField->Editor->SetIsPassword(true);
        NameField->Editor->SetText(FText());
    }
    if (TurningTo || bWaiting) return;
    if (Page == EPage::Characters || Page == EPage::Join || Page == EPage::Host) {
        if (Page == EPage::Host) Hosting = EHost::Private;
        Show(Page);
    } else {
        Note(Notice(), FText());
        UpdateTitle();
        RefreshButtons();
    }
}

void UMythicTitleScreen::PrepareComfort() {
    const auto *Screen = SettingsScreen ? Cast<UMythicSettingsScreenBase>(SettingsScreen->GetDefaultObject()) : nullptr;
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    auto *Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(GetOwningLocalPlayer());
    if (!Catalog || !Draft) return;

    if (!ComfortRows->HasAnyChildren()) {
        for (FName Key : ComfortOptions) {
            const auto *Def = Catalog->Settings.FindByPredicate([Key](const auto &Setting) {
                return Setting.Source == EMythicSettingSource::Property && Setting.SourceName == Key;
            });
            if (!Def || !Draft->IsSettingAvailable(*Def)) continue;
            const auto Control = Screen->GetRowClassFor(Def->Control);
            if (!Control) continue;
            auto *Row = ComfortPool.GetOrCreateInstance<UMythicSettingRowBase>(Control);
            Row->SetDefinition(*Def, nullptr, Draft);
            Row->OnLocalFocus.BindUObject(this, &ThisClass::Remember, static_cast<UWidget *>(Row));
            Row->OnAdjustment.BindUObject(this, &ThisClass::ApplyComfort);
            ComfortRows->AddChild(Row);
        }
    }
    // Each setting has one navigation stop. Only an explicit edit enters a number.
    UWidget *Previous = nullptr;
    auto Link = [&Previous](UWidget *Control) {
        if (Previous) {
            Previous->SetNavigationRuleExplicit(EUINavigation::Down, Control);
            Previous->SetNavigationRuleExplicit(EUINavigation::Next, Control);
            Control->SetNavigationRuleExplicit(EUINavigation::Up, Previous);
            Control->SetNavigationRuleExplicit(EUINavigation::Previous, Previous);
        }
        Previous = Control;
    };
    for (UWidget *Child : ComfortRows->GetAllChildren()) {
        if (auto *Row = Cast<UMythicSettingRowBase>(Child)) {
            Row->Redraw();
            Link(Row);
        }
    }
    Link(Forward);
    Link(Alternate);
}

void UMythicTitleScreen::ApplyComfort() {
    GetOwningLocalPlayer()->GetSubsystem<UMythicSettingAccess>()->CommitStaged();
    if (auto *Settings = UMythicUserSettings::Get()) Settings->ApplyComfort();
}

void UMythicTitleScreen::UpdateTitle() {
    const auto Characters = Saves()->GetLocalCharacters(*GetOwningPlayer());
    const FString Id = Saves()->GetLocalSelection(*GetOwningPlayer());
    const auto *Chosen = Characters.FindByPredicate([&Id](const auto &Row) { return Row.CharacterID == Id; });
    const uint32 Revision = ++TitleRevision;
    const FText Name = Chosen ? FText::FromString(Chosen->DisplayName) : FText();
    const auto ShowCurrent = [this, Name](const FText &Status) {
        Note(LastCharacter, Name.IsEmpty() ? FText() : FText::Format(LOCTEXT("ReturnTo", "{0}    {1}"), Name, Status));
    };
    const auto Pick = [this] {
        ContinueBtn->SetChoice(LOCTEXT("ChooseCharacter", "Choose character"), CharactersBtn->Print);
    };
    const auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    const bool bSigningIn = Player && Player->IsSigningIn();
    if (!Saves()->HasReadableRoster()) {
        ContinueBtn->SetChoice(LOCTEXT("RetryRoster", "Try again"), CommandPrints.FindRef(ECommand::Refresh));
        Note(LastCharacter, UMythicSaveGameSubsystem::RosterReadError());
    } else if (Characters.IsEmpty()) {
        // A local profile can acquire its saved roster when platform sign-in completes.
        if (bSigningIn) ContinueBtn->SetChoice(LOCTEXT("Play", "Play"), CommandPrints.FindRef(ECommand::Play));
        else ContinueBtn->SetChoice(LOCTEXT("Begin", "New game"), CommandPrints.FindRef(ECommand::Create));
        Note(LastCharacter, FText());
    } else if (!Chosen || Chosen->bIsDead) {
        Pick();
        ShowCurrent(LOCTEXT("Fallen", "Fallen"));
    } else {
        ContinueBtn->SetChoice(LOCTEXT("Continue", "Continue"), CommandPrints.FindRef(ECommand::Play));
        ShowCurrent(FText::Format(LOCTEXT("CharacterLevel", "Level {0}"), FText::AsNumber(Chosen->Level)));
        Saves()->CheckLocalCharacter(*GetOwningPlayer(), Id, FMythicRosterChecked::CreateWeakLambda(this,
            [this, Revision, ShowCurrent, Pick](ERecordState State, const FMythicFirstVisit &) {
                if (State == ERecordState::Ready || Revision != TitleRevision || Page != EPage::Title || TurningTo) return;
                Pick();
                ShowCurrent(FileStatus(State));
            }));
    }
    if (Page != EPage::Title) return;
    const bool bOnline = !bSigningIn && CanUseOnlinePlay();
    const bool bLocal = bOnline && OnLocalNetwork();
    Note(Connection, !JoinProblem.IsEmpty() ? JoinProblem
        : bSigningIn ? LOCTEXT("SigningIn", "Signing in…")
        : bLocal ? LOCTEXT("LocalNetwork", "Local network")
        : bOnline ? LOCTEXT("Online", "Online") : LOCTEXT("Offline", "Offline"));
    if (auto *Glass = Lamp->GetDynamicMaterial()) {
        Glass->SetVectorParameterValue(ServiceParameter, FLinearColor(bOnline, bSigningIn, 0.f));
    }
}

void UMythicTitleScreen::OpenSettings() {
    if (!SettingsScreen || !UCommonUIExtensions::PushContentToLayer_ForPlayer(GetOwningLocalPlayer(), UI_LAYER_MENU, SettingsScreen)) {
        Explain(LOCTEXT("SettingsUnavailable", "Settings could not be opened."));
    }
}

void UMythicTitleScreen::Continue() {
    if (!Saves()->HasReadableRoster()) {
        UpdateTitle();
        if (!Saves()->HasReadableRoster()) UMythicInterfaceAudioSubsystem::Respond(this, ESound::Denied);
        return;
    }
    const auto Characters = Saves()->GetLocalCharacters(*GetOwningPlayer());
    const FString Chosen = Saves()->GetLocalSelection(*GetOwningPlayer());
    if (Characters.IsEmpty()) {
        AfterCreation = EPage::Title;
        Show(EPage::Create);
        return;
    }
    if (Chosen.IsEmpty()) {
        Show(EPage::Characters);
        return;
    }
    OpenCharacter(Chosen);
}

void UMythicTitleScreen::CheckRecord(UMythicJourneyVM &Entry) {
    Entry.bAvailable = false;
    TWeakObjectPtr<UMythicJourneyVM> WeakEntry(&Entry);
    Saves()->CheckLocalCharacter(*GetOwningPlayer(), Entry.Id, FMythicRosterChecked::CreateWeakLambda(this,
        [this, WeakEntry](ERecordState State, const FMythicFirstVisit &) {
            auto *Record = WeakEntry.Get();
            if (!Record || Records->GetIndexForItem(Record) == INDEX_NONE) return;
            Record->bAvailable = State == ERecordState::Ready;
            if (!Record->bAvailable) {
                Record->SetDetail(FileStatus(State));
                if (auto *Row = Cast<UMythicJourneyRow>(Records->GetEntryWidgetFromItem(Record))) Row->ShowRecord(*Record);
            }
            if (Record == Selected() && !bChangingPage && !TurningTo) RefreshButtons();
        }));
}

void UMythicTitleScreen::FinishCreation(bool bAccepted) {
    if (Page != EPage::Create || TurningTo || bWaiting || !IsActivated()) return;
    if (!bAccepted) {
        Show(AfterCreation);
        return;
    }
    FText Error;
    if (!Saves()->CreateLocalCharacter(*GetOwningPlayer(), Creator->ChosenName(), Creator->ChosenAppearance(), Error)) {
        Creator->CreationFailed(Error);
        return;
    }
    UMythicInterfaceAudioSubsystem::Respond(this, ESound::Receipt);
    BeforeCreation.Reset();
    if (AfterRoster == EPage::Join) VisitorId.Reset();
    if (AfterCreation != EPage::Title) {
        Show(AfterCreation);
        return;
    }
    TurningTo = EPage::Title;
    UMythicUIManagerSubsystem::Transition(Creator, ESlateVisibility::Collapsed, FSimpleDelegate::CreateWeakLambda(this, [this] {
        Present(EPage::Title, FText());
        Continue();
    }));
}

void UMythicTitleScreen::OpenCharacter(const FString &Id) {
    // Another game instance can change the slot while its name is on screen.
    const uint32 Revision = ++OpenRevision;
    SetPending(true);
    Saves()->CheckLocalCharacter(*GetOwningPlayer(), Id, FMythicRosterChecked::CreateWeakLambda(this,
        [this, Revision, Id](ERecordState State, const FMythicFirstVisit &Visit) {
            if (!bWaiting || Revision != OpenRevision || !IsActivated()) return;
            SetPending(false);
            const bool bVisiting = Page == EPage::Characters && AfterRoster == EPage::Join;
            if (State != ERecordState::Ready || (!bVisiting && !Saves()->SelectLocalCharacter(*GetOwningPlayer(), Id))) {
                if (Page == EPage::Host) AfterRoster = Page;
                Show(EPage::Characters, LOCTEXT("CharacterMissing", "Choose another character or create a new one."));
            } else if (Page == EPage::Characters && AfterRoster != EPage::Title) {
                if (bVisiting) VisitorId = Id;
                Show(AfterRoster);
            } else if (Page == EPage::Host && Hosting != EMythicHostAccess::Private) {
                OpenWorld(Visit.DisplayName);
            } else {
                SetPending(true);
                GetGameInstance<UMythicGameInstance>()->ContinueGame();
            }
        }));
}

void UMythicTitleScreen::SetPending(bool bPending, const FText &Progress) {
    const bool bChangeVisit = Page == EPage::Join && bPending != bWaiting;
    bWaiting = bPending;
    if (bPending) BeginWait();
    else GetWorld()->GetTimerManager().ClearTimer(Wait);
    Commands->SetVisibility(bPending ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    TitleFit->SetIsEnabled(!bPending);
    Journey->SetIsEnabled(!bPending);
    BrowserPane->SetIsEnabled(!bPending);
    Creator->SetIsEnabled(!bPending);
    if (Page == EPage::Join) {
        Note(Notice(), FText());
        if (bPending) VisitProgress->SetText(Progress);
        if (bChangeVisit) {
            BreakAway->SetIsEnabled(bPending);
            // These commands share the left margin. Keep Back live even as the previous words clear.
            auto *Outgoing = bPending ? Journey.Get() : Reservation.Get();
            UMythicUIManagerSubsystem::Transition(Outgoing, ESlateVisibility::Collapsed,
                FSimpleDelegate::CreateWeakLambda(this, [this, bPending] {
                    if (!IsActivated() || TurningTo || Page != EPage::Join || bPending != bWaiting) return;
                    UMythicUIManagerSubsystem::Transition(bPending ? Reservation : Journey, ESlateVisibility::SelfHitTestInvisible);
                    RequestRefreshFocus();
                }));
        }
    } else {
        Note(Notice(), Progress);
    }
}

void UMythicTitleScreen::Explain(const FText &Reason) {
    Note(Notice(), Reason);
    if (!Reason.IsEmpty()) UMythicInterfaceAudioSubsystem::Respond(this, ESound::Denied);
}

UMythicJourneyVM *UMythicTitleScreen::Add(ERecord Record, const FString &Id, const FText &Name, const FText &Detail) {
    auto *Entry = NewObject<UMythicJourneyVM>(this);
    Entry->Record = Record;
    Entry->Id = Id;
    Entry->Name = Name;
    Entry->Detail = Detail;
    ActiveList()->AddItem(Entry);
    return Entry;
}

UMythicJourneyVM *UMythicTitleScreen::Selected() const {
    UObject *Item = ActiveList()->GetSelectedItem();
    return Item && ActiveList()->GetIndexForItem(Item) != INDEX_NONE ? Cast<UMythicJourneyVM>(Item) : nullptr;
}

UMythicJourneyVM *UMythicJourneyVM::Preferred(TConstArrayView<UObject *> Entries, const FString &LastId) {
    UMythicJourneyVM *First = nullptr;
    for (auto *Object : Entries) {
        auto *Entry = CastChecked<UMythicJourneyVM>(Object);
        if (!LastId.IsEmpty() && Entry->Id == LastId) return Entry;
        if (!First || (!First->bAvailable && Entry->bAvailable)) First = Entry;
    }
    return First;
}

void UMythicJourneyVM::DistinguishHosts(TConstArrayView<UObject *> Entries) {
    if (Entries.Num() < 2) return;
    TMap<FString, TArray<UMythicJourneyVM *, TInlineAllocator<1>>> Names;
    for (auto *Item : Entries) {
        auto *Entry = CastChecked<UMythicJourneyVM>(Item);
        Names.FindOrAdd(Entry->Name.ToString()).Add(Entry);
    }
    for (auto &Pair : Names) {
        auto &Games = Pair.Value;
        if (Games.Num() < 2) continue;
        // Reply order changes on refresh. Keep matching names distinct without printing an address.
        Games.Sort([](const UMythicJourneyVM &A, const UMythicJourneyVM &B) { return A.Id < B.Id; });
        for (int32 Index = 0; Index < Games.Num(); ++Index) {
            auto *Entry = Games[Index];
            Entry->SharedHostName = Entry->Name;
            Entry->Name = FText::Format(LOCTEXT("SameName", "{0} ({1})"), Entry->SharedHostName, FText::AsNumber(Index + 1));
        }
    }
}

void UMythicTitleScreen::Select(const FString &Id) {
    if (auto *Item = UMythicJourneyVM::Preferred(ActiveList()->GetListItems(), Id)) {
        ActiveList()->SetSelectedItem(Item);
        ActiveList()->RequestScrollItemIntoView(Item);
    }
}

void UMythicTitleScreen::OnSelection(UObject *Object) {
    if (TurningTo || bChangingPage || !Object || ActiveList()->GetIndexForItem(Object) == INDEX_NONE) return;
    const auto *Item = CastChecked<UMythicJourneyVM>(Object);
    if (Page == EPage::Join) {
        LastSession.Add(Browse, Item->Id);
        QueueGameRead();
    }
    Remember(ActiveList());
    RefreshButtons();
}

void UMythicTitleScreen::OnItemChosen(UObject *Object) {
    if (!Object || TurningTo || bChangingPage || bWaiting || ActiveList()->GetIndexForItem(Object) == INDEX_NONE) return;
    ActiveList()->SetSelectedItem(Object);
    Remember(ActiveList());
    RefreshButtons();
}

void UMythicTitleScreen::OpenRecord(UObject *Object) {
    OnItemChosen(Object);
    if (Object && Selected() == Object) Choose();
}

UWidget *UMythicTitleScreen::ChapterBody() const {
    if (Page == EPage::Create) return Creator;
    return Page == EPage::Title ? TitleFit.Get() : Journey.Get();
}

void UMythicTitleScreen::Show(EPage Target, FText Reason) {
    if (bWaiting) return;
    if (Target == EPage::Create && !Saves()->HasReadableRoster()) {
        Explain(UMythicSaveGameSubsystem::RosterReadError());
        return;
    }
    if (Target == Page && !TurningTo) {
        Present(Target, MoveTemp(Reason));
        return;
    }

    // Keep the old list and its focus alive until the outgoing ink has cleared.
    TurningTo = Target;
    if (Page == EPage::Join) UMythicUIManagerSubsystem::Transition(BrowserPane, ESlateVisibility::Collapsed);
    const auto Sound = Page == EPage::Comfort ? ESound::Accept : Target == EPage::Title ? ESound::Back : ESound::Page;
    UMythicInterfaceAudioSubsystem::Respond(this, Sound);
    UMythicUIManagerSubsystem::Transition(ChapterBody(), ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::Present, Target, MoveTemp(Reason)));
}

void UMythicTitleScreen::Present(EPage Target, FText Reason) {
    TurningTo.Reset();
    TGuardValue<bool> Changing(bChangingPage, true);
    StopSearch();
    PageFocus.Reset();
    const bool bEntered = Page != Target;
    if (Page == EPage::Join) {
        if (const auto *Current = Selected()) LastSession.Add(ListedSource, Current->Id);
        if (!BrowseResults.IsEmpty()) LastQuery.Add(ListedSource, FindGame->SearchText());
    }
    if (Target == EPage::Title) LastQuery.Reset();
    if (bEntered && Page == EPage::Comfort) {
        Journey->SetVisibility(ESlateVisibility::Collapsed);
        for (auto *Button : {Forward.Get(), Alternate.Get()}) {
            for (auto Direction : {EUINavigation::Up, EUINavigation::Down, EUINavigation::Next, EUINavigation::Previous}) {
                Button->SetNavigationRuleBase(Direction, EUINavigationRule::Escape);
            }
        }
    }
    if (Page == EPage::Create && bEntered) Creator->DeactivateWidget();
    Page = Target;
    if (bEntered) {
        // Keep the backing over the sun until the last control has faded out.
        ChapterWidth->SetWidthOverride((Page == EPage::Comfort ? TitleCloth : StandardCloth)->GetWidthOverride());
        const auto Sheet = Page == EPage::Create ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible;
        UMythicUIManagerSubsystem::Transition(WelcomeIndigo,
            Page == EPage::Comfort ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        const bool bDirectory = Page == EPage::Join;
        UMythicUIManagerSubsystem::Transition(StandardCloth,
            bDirectory ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
        UMythicUIManagerSubsystem::Transition(DirectoryWash,
            bDirectory ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        UMythicUIManagerSubsystem::Transition(BrowserPane,
            bDirectory ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
        UMythicUIManagerSubsystem::Transition(TitleCloth, Sheet);
        UMythicUIManagerSubsystem::Transition(TitleFoot, Sheet);
    }
    const bool bReturningToJoin = Page == EPage::Join && AfterRoster == EPage::Join;
    if (Page != EPage::Characters && Page != EPage::Create) AfterRoster = EPage::Title;
    NameField->Editor->SetIsPassword(true);
    if (AfterRoster != EPage::Join && !bReturningToJoin) NameField->Editor->SetText(FText());
    if (Page == EPage::Title) {
        VisitorId.Reset();
        VisitNote = FText();
        LastSession.Remove(EMythicBrowse::Code);
    }
    const bool bCredits = Page == EPage::Credits;
    Credits->SetVisibility(bCredits ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(Footer, bCredits || Page == EPage::Join ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicUIManagerSubsystem::Transition(ChapterBody(), ESlateVisibility::SelfHitTestInvisible);
    const bool bLocal = OnLocalNetwork();
    if (bLocal) Browse = EMythicBrowse::Open;
    Note(AccessNote, FText());
    UMythicUIManagerSubsystem::CancelTransition(FullGameName);
    FullGameName->SetVisibility(ESlateVisibility::Collapsed);
    OffscreenGame.Reset();
    HostExplanations->SetVisibility(ESlateVisibility::Collapsed);
    ComfortRows->SetVisibility(Page == EPage::Comfort ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    ListedSource = Browse;
    FindGame->Reset();
    UMythicUIManagerSubsystem::CancelTransition(DirectoryTools);
    DirectoryTools->SetVisibility(ESlateVisibility::Collapsed);
    FindGame->SetVisibility(ESlateVisibility::Collapsed);
    ReportGames(FText());
    BrowseResults.Reset();
    ListingNote = FText();
    GameList->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Escape);
    for (auto *List : {Records.Get(), GameList.Get()}) {
        List->ClearSelection();
        List->ClearListItems();
    }
    Note(Notice(), FText());
    JoinProblem = FText();
    Note(Connection, FText());
    Note(JourneyNote, FText());

    const auto *Session = GetDefault<UMythicSessionSettings>();
    const UMythicJourneyButton *Chapter = nullptr;
    switch (Page) {
        case EPage::Title:
            UpdateTitle();
            break;
        case EPage::Comfort:
            Chapter = OptionsBtn;
            JourneyTitle->SetText(LOCTEXT("Welcome", "Welcome"));
            PrepareComfort();
            break;
        case EPage::Characters: {
            Chapter = CharactersBtn;
            JourneyTitle->SetText(LOCTEXT("Characters", "Characters"));
            const FString Chosen = AfterRoster == EPage::Join && !VisitorId.IsEmpty()
                ? VisitorId : Saves()->GetLocalSelection(*GetOwningPlayer());
            for (const auto &Entry : Saves()->GetLocalCharacters(*GetOwningPlayer())) {
                const auto Kind = Entry.bIsDead ? ERecord::Fallen
                    : Chosen == Entry.CharacterID ? ERecord::Current : ERecord::Character;
                auto *Record = Add(Kind, Entry.CharacterID, FText::FromString(Entry.DisplayName), Summary(Entry));
                if (Entry.bIsDead) Record->bAvailable = false;
                else CheckRecord(*Record);
            }
            if (!Records->GetNumItems()) Note(JourneyNote, LOCTEXT("EmptyRoster", "Create your first character to begin."));
            else Select(BeforeCreation.IsEmpty() ? Chosen : BeforeCreation);
            break;
        }
        case EPage::Create:
            if (bEntered) Creator->BeginCreation(FMythicFirstAppearance::CreateUObject(this, &ThisClass::FinishCreation));
            break;
        case EPage::Host: {
            Chapter = HostBtn;
            JourneyTitle->SetText(LOCTEXT("Host", "Host"));
            const auto Characters = Saves()->GetLocalCharacters(*GetOwningPlayer());
            const FString Id = Saves()->GetLocalSelection(*GetOwningPlayer());
            const auto *SelectedCharacter = Characters.FindByPredicate([&Id](const auto &Row) { return Row.CharacterID == Id; });
            Note(JourneyNote, SelectedCharacter
                ? FText::Format(LOCTEXT("HostCharacter", "{0}  ·  {1}"), Session->StartingWorldName, FText::FromString(SelectedCharacter->DisplayName))
                : Session->StartingWorldName);
            const auto Choices = UMythicJourneySelector::HostChoices(bLocal);
            TArray<FText> Labels;
            for (EHost Choice : Choices) {
                switch (Choice) {
                    case EHost::Private: Labels.Add(LOCTEXT("Private", "Private")); break;
                    case EHost::Invitation: Labels.Add(LOCTEXT("Invitation", "Invite only")); break;
                    case EHost::Friends: Labels.Add(LOCTEXT("Friends", "Friends")); break;
                    case EHost::Public:
                        Labels.Add(bLocal ? LOCTEXT("LocalNetwork", "Local network") : LOCTEXT("Public", "Public"));
                        break;
                }
            }
            if (!Choices.Contains(Hosting)) Hosting = EHost::Private;
            AccessChoice->PopulateTextLabels(Labels);
            AccessChoice->SetSelectedItem(Choices.IndexOfByKey(Hosting));
            break;
        }
        case EPage::Join:
            Chapter = JoinBtn;
            JourneyTitle->SetText(bLocal ? LOCTEXT("LocalGames", "Local games") : LOCTEXT("Join", "Join"));
            RefreshVisitor();
            if (NeedsRosterRetry()) break;
            if (!bLocal) {
                AccessChoice->PopulateTextLabels({LOCTEXT("Open", "Open games"), LOCTEXT("Friends", "Friends"),
                    LOCTEXT("Servers", "Servers"), LOCTEXT("Code", "By code")});
                AccessChoice->SetSelectedItem(static_cast<int32>(Browse));
            }
            if (IsCodePage()) {
                NameField->Editor->SetHintText(LOCTEXT("SessionCode", "Join code"));
            } else {
                StartSearch();
            }
            break;
        case EPage::Credits:
            Chapter = CreditsBtn;
            JourneyTitle->SetText(LOCTEXT("Credits", "Credits"));
            break;
    }
    const bool bChooseAccess = Page == EPage::Host || (Page == EPage::Join && !bLocal && CanUseOnlinePlay());
    AccessControls->SetVisibility(bChooseAccess && !NeedsRosterRetry()
        ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    NameField->SetVisibility(IsCodePage() && !NeedsRosterRetry() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    if (Page != EPage::Create) BeforeCreation.Reset();
    if (Chapter) ShowPrint(*ChapterPrint, Chapter->Print);
    RefreshButtons();
    ClearFocusRestorationTarget();
    if (!Reason.IsEmpty()) Explain(Reason);
    if (UWidget *Focus = NativeGetDesiredFocusTarget()) Focus->SetUserFocus(GetOwningPlayer());
}

void UMythicTitleScreen::ShowHostHelp() {
    // Keep the commands in place while the player compares access policies.
    const bool bLocal = OnLocalNetwork();
    const auto Choices = UMythicJourneySelector::HostChoices(bLocal);
    const float Width = FMath::FloorToFloat(HostExplanations->GetCachedGeometry().GetLocalSize().X);
    float Height = 0.f;
    const auto Set = [this, Choices, Width, &Height](UCommonTextBlock *Line, EHost Choice, const FText &Words) {
        if (!Choices.Contains(Choice)) {
            Line->SetVisibility(ESlateVisibility::Collapsed);
            return;
        }
        Line->SetText(Words);
        Line->SetVisibility(ESlateVisibility::HitTestInvisible);
        if (Width > 0.f) {
            if (Line->GetWrapTextAt() != Width) Line->SetWrapTextAt(Width);
            Line->ForceLayoutPrepass();
            Height = FMath::Max(Height, float(Line->GetDesiredSize().Y));
        }
        if (Hosting != Choice) Line->SetVisibility(ESlateVisibility::Collapsed);
    };
    Set(PrivateHelp, EHost::Private, LOCTEXT("PrivateNote", "Only you. No online session."));
    Set(InviteHelp, EHost::Invitation, LOCTEXT("InvitationNote", "Invite a friend from Party."));
    Set(FriendsHelp, EHost::Friends, LOCTEXT("FriendsNote", "Friends can join through your profile."));
    Set(PublicHelp, EHost::Public, !bLocal ? LOCTEXT("PublicNote", "Anyone browsing can join.")
        : CanUseOnlinePlay() ? LOCTEXT("LocalWarning", "Anyone on this network can join. Leaving closes the game.")
        : LocalNetworkUnavailable());
    HostExplanations->SetMinDesiredHeight(Height);
    HostExplanations->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UMythicTitleScreen::RefreshButtons() {
    const bool bRoster = Page == EPage::Characters && Records->GetNumItems() > 0;
    Records->SetVisibility(bRoster ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    RecordWindow->SetVisibility(bRoster ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (bRoster) RecordWindow->FitRows(Records->GetNumItems());

    // Keep the search and paging hints still when the final letter hides every result.
    const bool bHasGames = Page == EPage::Join && GameList->GetNumItems() > 0;
    GameList->SetVisibility(bHasGames ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    GameWindow->SetVisibility(bHasGames || !BrowseResults.IsEmpty()
        ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (bHasGames) GameWindow->FitRows(FMath::Max(GameList->GetNumItems(), BrowseResults.Num()));
    if (Page == EPage::Title || Page == EPage::Create) {
        RefreshChoiceCue();
        return;
    }
    const auto *Item = Selected();
    const bool bCharacter = Page == EPage::Characters;
    const bool bFull = Records->GetNumItems() >= UMythicPersistenceSettings::Get().LocalCharacterSlots;
    FText Main;
    FText Secondary;
    ECommand PrimaryMark = ECommand::Play;
    ECommand OtherMark = ECommand::SignIn;
    bool bEnabled = true;
    const bool bRetry = NeedsRosterRetry();
    const bool bLocate = Page == EPage::Join && Item && Item == OffscreenGame.Get();
    const bool bLocked = Page == EPage::Join && Item && !bLocate && !Item->bAvailable && !Item->Detail.IsEmpty() && !bRetry;
    if (bRetry) {
        Note(JourneyNote, UMythicSaveGameSubsystem::RosterReadError());
        Main = LOCTEXT("RetryRoster", "Try again");
        PrimaryMark = ECommand::Refresh;
    } else switch (Page) {
        case EPage::Comfort:
            PrimaryMark = ECommand::Welcome;
            OtherMark = ECommand::Settings;
            Main = LOCTEXT("UseSettings", "Use these settings");
            Secondary = LOCTEXT("AllSettings", "All settings");
            break;
        case EPage::Characters:
            if (Item) {
                Main = AfterRoster != EPage::Title ? LOCTEXT("UseCharacter", "Use character") : LOCTEXT("Play", "Play");
                if (AfterRoster != EPage::Title) PrimaryMark = ECommand::Welcome;
                bEnabled = Item->bAvailable;
            }
            OtherMark = ECommand::Create;
            if (!bFull) Secondary = LOCTEXT("New", "New character");
            if (bFull) Note(JourneyNote, LOCTEXT("AllSlots", "All character slots are in use."));
            break;
        case EPage::Host:
            AccessChoice->ShowAccess(Hosting);
            ShowHostHelp();
            PrimaryMark = Hosting == EMythicHostAccess::Private ? ECommand::Play : ECommand::Host;
            Main = Hosting == EMythicHostAccess::Private ? LOCTEXT("PlayAlone", "Play privately")
                                                        : LOCTEXT("HostButton", "Start hosting");
            if (Hosting != EMythicHostAccess::Private && !CanUseOnlinePlay()) {
                bEnabled = false;
                if (OnLocalNetwork()) {
                    OtherMark = ECommand::Refresh;
                    Secondary = LOCTEXT("RetryRoster", "Try again");
                } else {
                    Secondary = LOCTEXT("SignIn", "Sign in");
                }
            } else {
                Secondary = LOCTEXT("ChooseCharacter", "Choose character");
            }
            break;
        case EPage::Join:
            ReadGameName();
            AccessChoice->ShowBrowse(Browse);
            PrimaryMark = IsCodePage() && !Item ? ECommand::Find : ECommand::Join;
            OtherMark = CanUseOnlinePlay() || OnLocalNetwork() ? ECommand::Refresh : ECommand::SignIn;
            if (bLocate) {
                Main = LOCTEXT("RevealGame", "Show selection");
                PrimaryMark = ECommand::Find;
            } else if (bLocked) {
                Refusal->SetText(Item->Detail);
            } else if (Item && (Item->Result || Item->FriendId)) {
                Main = VisitorId.IsEmpty() ? LOCTEXT("ChooseCharacter", "Choose character") : LOCTEXT("JoinButton", "Join game");
                bEnabled = Item->bAvailable && CanUseOnlinePlay();
                if (VisitorId.IsEmpty()) PrimaryMark = ECommand::Welcome;
            }
            if (IsCodePage()) {
                if (!Item && !bSearching) Main = LOCTEXT("Lookup", "Find game");
                const bool bHidden = NameField->Editor->GetIsPassword();
                Secondary = bHidden ? LOCTEXT("ShowCode", "Show code") : LOCTEXT("HideCode", "Hide code");
                OtherMark = bHidden ? ECommand::Reveal : ECommand::Conceal;
                Note(AccessNote, Item ? VisitNote : LOCTEXT("CodeHelp", "Use the host’s party code."));
            } else {
                if (OfferCode()) {
                    Main = LOCTEXT("UseCode", "Join by code");
                    PrimaryMark = ECommand::Code;
                }
                Note(AccessNote, VisitNote);
                Secondary = OtherMark == ECommand::Refresh ? LOCTEXT("Refresh", "Refresh") : LOCTEXT("SignIn", "Sign in");
            }
            break;
        default:
            break;
    }
    const bool bWasLocked = ClosedDoor->IsVisible();
    // Reserve the primary action before a reply so a click cannot move from Refresh to Join.
    const bool bReserve = Main.IsEmpty() && Page == EPage::Join && !IsCodePage() && CanUseOnlinePlay();
    JoinSpace->SetVisibility(bReserve ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Forward->SetChoice(Main, CommandPrints.FindRef(PrimaryMark), bEnabled);
    if (Main.IsEmpty()) {
        UMythicUIManagerSubsystem::CancelTransition(Forward);
        Forward->SetRenderOpacity(1.f);
    } else if (bWasLocked) {
        UMythicUIManagerSubsystem::CancelTransition(ClosedDoor);
        ClosedDoor->SetVisibility(ESlateVisibility::Collapsed);
        Forward->SetRenderOpacity(0.f);
        UMythicUIManagerSubsystem::Transition(Forward, ESlateVisibility::Visible);
    }
    UMythicUIManagerSubsystem::Transition(ClosedDoor, bLocked ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    RefreshChoiceCue();
    Alternate->AllowStep(!bSearching || IsCodePage());
    Alternate->SetChoice(Secondary, Page == EPage::Host && bEnabled ? CharactersBtn->Print.Get() : CommandPrints.FindRef(OtherMark).Get());
    const bool bChooseGuest = Page == EPage::Join && bCanChangeVisitor && !VisitorId.IsEmpty()
        && (!IsCodePage() || Item);
    if (bChooseGuest) Erase->SetChoice(LOCTEXT("ChooseCharacter", "Choose character"), CharactersBtn->Print);
    else Erase->SetChoice(bCharacter && Item && AfterRoster != EPage::Join ? LOCTEXT("Delete", "Delete character") : FText(), ErasePrint);
    if (Page == EPage::Join) {
        for (auto *Button : {Forward.Get(), Alternate.Get(), Erase.Get(), ReturnBtn.Get()}) {
            if (bHasGames) Button->SetNavigationRuleExplicit(EUINavigation::Right, GameList);
            else Button->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Escape);
        }
        if (bHasGames) {
            auto *Action = Forward->IsVisible() && Forward->GetIsEnabled() ? Forward.Get() : Alternate.Get();
            GameList->SetNavigationRuleExplicit(EUINavigation::Left, Action);
        }
    }
    const bool bFiltered = !BrowseResults.IsEmpty() && FindGame->IsFiltered();
    const FText Exit = bFiltered ? LOCTEXT("ClearFilter", "Clear search") : LOCTEXT("Back", "Back");
    FMythicUIStyle::SetCommand(ReturnBtn, Page == EPage::Comfort ? FText() : Exit);
}

bool UMythicTitleScreen::RevealHiddenRecord() {
    // A wheel scroll can leave the selected world or character outside the visible rows.
    auto *List = ActiveList();
    auto *Record = Selected();
    if (!Record || UMythicCollectionBar::IsInView(*List, Record)) return false;
    List->SetUserFocus(GetOwningPlayer());
    List->NavigateToIndex(List->GetIndexForItem(Record));
    return true;
}

void UMythicTitleScreen::Choose() {
    if (!IsActivated() || bWaiting || TurningTo || bChangingPage || !Forward->IsVisible()) return;
    if (!Forward->GetIsEnabled()) {
        UMythicInterfaceAudioSubsystem::Respond(this, ESound::Denied);
        return;
    }
    if (NeedsRosterRetry()) {
        Show(Page);
        if (NeedsRosterRetry()) UMythicInterfaceAudioSubsystem::Respond(this, ESound::Denied);
        return;
    }
    if ((Page == EPage::Characters || Page == EPage::Join) && RevealHiddenRecord()) return;
    if (Page == EPage::Join && OffscreenGame.IsValid() && Selected() == OffscreenGame.Get()) {
        QueueGameRead();
        return;
    }
    switch (Page) {
        case EPage::Comfort: {
            if (auto *Settings = UMythicUserSettings::Get()) Settings->CompleteComfort();
            Show(GetGameInstance<UMythicGameInstance>()->GetRequestedSession() ? EPage::Join : EPage::Title);
            break;
        }
        case EPage::Characters: {
            const auto *Item = Selected();
            if (Item && Item->bAvailable) OpenCharacter(Item->Id);
            break;
        }
        case EPage::Host: StartHost(); break;
        case EPage::Join:
            if (OfferCode()) {
                Browse = EMythicBrowse::Code;
                Show(EPage::Join);
                NameField->Editor->SetUserFocus(GetOwningPlayer());
            } else if (IsCodePage() && !Selected()) {
                ResolveCode();
            } else {
                StartJoin();
            }
            break;
        default: break;
    }
}

void UMythicTitleScreen::Other() {
    if (bSearching && !IsCodePage()) return;
    if (Page == EPage::Comfort) {
        OpenSettings();
    } else if (Page == EPage::Characters) {
        const auto *Entry = Selected();
        BeforeCreation = Entry ? Entry->Id : FString();
        AfterCreation = EPage::Characters;
        Show(EPage::Create);
    } else if (Page == EPage::Host && (Hosting == EMythicHostAccess::Private || CanUseOnlinePlay())) {
        AfterRoster = EPage::Host;
        Show(EPage::Characters);
    } else if (!CanUseOnlinePlay() && OnLocalNetwork()) {
        Show(Page);
    } else if (!CanUseOnlinePlay()) {
        if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
            Note(Notice(), LOCTEXT("SigningIn", "Signing in…"));
            Player->LoginToOnlineService();
        }
    } else if (IsCodePage()) {
        NameField->Editor->SetIsPassword(!NameField->Editor->GetIsPassword());
        RefreshButtons();
    } else if (Page == EPage::Join) {
        Show(EPage::Join);
    }
}

void UMythicTitleScreen::ConfirmErase() {
    const auto *Item = Selected();
    if (!Item || Page != EPage::Characters || AfterRoster == EPage::Join || RevealHiddenRecord()) return;
    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer());
    if (!Prompt) return;
    Prompt->Ask(FText::Format(LOCTEXT("EraseCharacter", "Delete {0}?"), Item->Name),
        LOCTEXT("EraseWarning", "This character and their belongings will be lost permanently. Your world and other characters will remain."),
        LOCTEXT("EraseConfirm", "Delete"), LOCTEXT("EraseCancel", "Keep"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this, Id = Item->Id](EMythicPromptAnswer Given) {
            if (Given != EMythicPromptAnswer::Confirmed || Page != EPage::Characters) return;
            const auto &Owner = *GetOwningPlayer();
            const bool bDeletingCurrent = Saves()->GetLocalSelection(Owner) == Id;
            const bool bDeleted = Saves()->DeleteLocalCharacter(Owner, Id);
            if (bDeleted && bDeletingCurrent) {
                // The profile's original slot may belong to an older game version.
                for (const UObject *Object : Records->GetListItems()) {
                    const auto *Other = CastChecked<UMythicJourneyVM>(Object);
                    if (Other->Id != Id && Other->bAvailable && Saves()->SelectLocalCharacter(Owner, Other->Id)) break;
                }
            }
            Show(EPage::Characters);
            if (!bDeleted) Explain(LOCTEXT("DeleteError", "Could not delete this character. Check your saves and try again."));
        }));
}

bool UMythicTitleScreen::NativeOnHandleBackAction() {
    if (bWaiting) {
        CancelJoin();
        return true;
    }
    if (TurningTo) {
        if (*TurningTo != EPage::Title && Page != EPage::Comfort) {
            TurningTo.Reset();
            if (Page == EPage::Join) UMythicUIManagerSubsystem::Transition(BrowserPane, ESlateVisibility::SelfHitTestInvisible);
            UMythicUIManagerSubsystem::Transition(ChapterBody(), ESlateVisibility::SelfHitTestInvisible);
            UMythicInterfaceAudioSubsystem::Respond(this, ESound::Back);
            RequestRefreshFocus();
        }
        return true;
    }
    if (!BrowseResults.IsEmpty() && FindGame->HandleBack()) return true;
    if (Page == EPage::Title) GetGameInstance<UMythicGameInstance>()->AskToQuit();
    else if (Page == EPage::Create) Creator->Close();
    else if (Page == EPage::Characters) Show(AfterRoster);
    else if (Page == EPage::Comfort) {
        if (auto *Row = Cast<UMythicSettingRowBase>(PageFocus.Get()); Row && Row->CancelNumberEdit()) return true;
        Choose();
    }
    else Show(EPage::Title);
    return true;
}

void UMythicTitleScreen::StartHost() {
    const auto Characters = Saves()->GetLocalCharacters(*GetOwningPlayer());
    const FString Id = Saves()->GetLocalSelection(*GetOwningPlayer());
    if (Characters.IsEmpty()) {
        AfterCreation = EPage::Host;
        Show(EPage::Create);
    } else if (Id.IsEmpty()) {
        AfterRoster = EPage::Host;
        Show(EPage::Characters);
    } else {
        OpenCharacter(Id);
    }
}

void UMythicTitleScreen::OpenWorld(const FString &Name) {
    auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
    if (!Sessions || !CanUseOnlinePlay()) {
        Explain(OnLocalNetwork() ? LocalNetworkUnavailable()
            : LOCTEXT("HostOffline", "Sign in to host, or choose Private to play offline."));
        RequestRefreshFocus();
        return;
    }
    auto *Request = Sessions->CreateOnlineHostSessionRequest();
    Request->MapID = UMythicGameInstance::GetPlayMapId();
    const auto *Settings = GetDefault<UMythicSessionSettings>();
    Request->MaxPlayerCount = Settings->CooperativeCapacity;
    Request->ModeNameForAdvertisement = Settings->StartingWorldName.ToString();
    if (OnLocalNetwork()) {
        if (Hosting != EHost::Public) {
            Hosting = EHost::Private;
            Show(EPage::Host);
            return;
        }
        if (!UMythicSaveGameSubsystem::LocalNameError(Name).IsEmpty()) {
            AfterRoster = EPage::Host;
            Show(EPage::Characters, LOCTEXT("HostNeedsName", "Choose a named character to host a game."));
            return;
        }
        Request->OnlineMode = ECommonSessionOnlineMode::LAN;
        Request->LocalHostName = Name;
    }
    Request->Visibility = Hosting == EMythicHostAccess::Public ? ECommonSessionVisibility::Public
        : Hosting == EMythicHostAccess::Friends ? ECommonSessionVisibility::Friends : ECommonSessionVisibility::Invitation;
    FText Problem;
    if (!Request->ValidateAndLogErrors(Problem)) {
        Explain(Problem);
        return;
    }
    SetPending(true, LOCTEXT("OpeningWorld", "Opening your world…"));
    if (Hosting == EMythicHostAccess::Friends) {
        if (const auto Directory = Online::GetFriendsInterface(GetWorld())) {
            Directory->ReadFriendsList(GetOwningLocalPlayer()->GetLocalPlayerIndex(), EFriendsLists::ToString(EFriendsLists::Default));
        }
    }
    Sessions->HostSession(GetOwningPlayer(), Request);
}

bool UMythicTitleScreen::IsCodePage() const {
    return Page == EPage::Join && Browse == EMythicBrowse::Code && !OnLocalNetwork() && CanUseOnlinePlay();
}

bool UMythicTitleScreen::OfferCode() const {
    return !OnLocalNetwork() && Browse != EMythicBrowse::Code && !bSearching && BrowseResults.IsEmpty()
        && GameList->GetNumItems() == 0 && CanUseOnlinePlay();
}

void UMythicTitleScreen::BeginWait() {
    GetWorld()->GetTimerManager().SetTimer(Wait, this, &ThisClass::Timeout,
        GetDefault<UMythicSessionSettings>()->ConnectionTimeoutSeconds, false);
}

void UMythicTitleScreen::Timeout() {
    ++OpenRevision;
    auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
    StopSearch();
    if (ActiveListing) ActiveListing->OnSearchFinished.RemoveAll(this);
    ActiveListing = nullptr;
    if (Sessions) Sessions->CancelPendingTravel();
    if (Page == EPage::Join) ReportGames(FText());
    else Note(JourneyNote, FText());
    HandleError(LOCTEXT("TimedOut", "No response. Check your connection and try again."));
    RefreshButtons();
}

void UMythicTitleScreen::StopSearch() {
    ++SearchGeneration;
    if (!bWaiting && GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Wait);
    if (FriendSearch.IsValid()) {
        if (const auto Service = Online::GetSessionInterface(GetWorld())) {
            Service->ClearOnFindFriendSessionCompleteDelegate_Handle(FriendUserIndex, FriendSearch);
        }
        FriendSearch.Reset();
    }
    bSearching = false;
}

void UMythicTitleScreen::StartSearch() {
    auto *Game = GetGameInstance<UMythicGameInstance>();
    auto *Sessions = Game->GetSubsystem<UCommonSessionSubsystem>();
    if (!Sessions || !CanUseOnlinePlay()) {
        ReportGames(OnLocalNetwork() ? LocalNetworkUnavailable()
            : LOCTEXT("NeedLogin", "Sign in to see invitations and open games. You can still play offline."));
        return;
    }
    if (auto *Invite = Game->GetRequestedSession(); Invite && !OnLocalNetwork() && Browse == EMythicBrowse::Open) {
        GameList->AddItem(GameEntry(*Invite, true));
        LastSession.Add(Browse, Invite->GetDescription());
        Select(LastSession.FindRef(Browse));
    }
    bSearching = true;
    BeginWait();
    if (Browse == EMythicBrowse::Friends) {
        ReportGames(LOCTEXT("FindingFriends", "Checking who is playing…"));
        const auto Friends = Online::GetFriendsInterface(GetWorld());
        const FString List = EFriendsLists::ToString(EFriendsLists::Default);
        const uint32 Revision = SearchGeneration;
        const int32 User = GetOwningLocalPlayer()->GetLocalPlayerIndex();
        const auto Complete = FOnReadFriendsListComplete::CreateWeakLambda(this,
            [this, Revision](int32 UserId, bool bSuccess, const FString &ListName, const FString &) {
                if (Revision != SearchGeneration || !IsActivated()) return;
                TArray<TSharedRef<FOnlineFriend>> People;
                const auto Directory = Online::GetFriendsInterface(GetWorld());
                if (!bSuccess || !Directory || !Directory->GetFriendsList(UserId, ListName, People)) {
                    SearchFinished(false, LOCTEXT("NoFriendsService", "Friends are unavailable right now. Try again or use a code."));
                    return;
                }
                TGuardValue<bool> Changing(bChangingPage, true);
                for (const auto &Person : People) {
                    const auto &Presence = Person->GetPresence();
                    if (!Presence.bIsPlayingThisGame || !Presence.bIsJoinable) continue;
                    const auto Id = Person->GetUserId();
                    auto *Entry = Add(ERecord::Friend, Id->ToString(), FText::FromString(Person->GetDisplayName()), FText());
                    Entry->FriendId = Id;
                }
                SearchFinished(true, FText());
            });
        if (!Friends || !Friends->ReadFriendsList(User, List, Complete)) {
            if (bSearching) SearchFinished(false, LOCTEXT("ReadUnavailable", "Could not read friends. Use a code or try again."));
        }
        return;
    }
    ReportGames(OnLocalNetwork() ? LOCTEXT("SearchingLocal", "Looking on this network…")
        : Browse == EMythicBrowse::Servers ? LOCTEXT("SearchingServers", "Looking for servers…")
                                          : LOCTEXT("Searching", "Looking for open games…"));
    RequestListings(SearchGeneration);
}

void UMythicTitleScreen::RequestListings(uint32 Revision) {
    if (Revision != SearchGeneration || ActiveListing || !IsActivated()) return;
    auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
    ActiveListing = Sessions->CreateOnlineSearchSessionRequest();
    const bool bLocal = OnLocalNetwork();
    ActiveListing->OnlineMode = bLocal ? ECommonSessionOnlineMode::LAN : ECommonSessionOnlineMode::Online;
    ActiveListing->bUseLobbies = !bLocal && Browse == EMythicBrowse::Open;
    ActiveListing->OnSearchFinished.AddUObject(this, &ThisClass::ListingsReady, Revision);
    Sessions->FindSessions(GetOwningPlayer(), ActiveListing);
}

void UMythicTitleScreen::ListingsReady(bool bSuccess, const FText &Error, uint32 Revision) {
    const auto *Listing = ActiveListing.Get();
    ActiveListing = nullptr;
    if (Revision == SearchGeneration) {
        SearchFinished(bSuccess, Error, Listing);
    } else if (bSearching && Browse != EMythicBrowse::Friends && !IsCodePage()) {
        // The platform releases its single search after this callback. Only the last tab still needs results.
        GetWorld()->GetTimerManager().SetTimerForNextTick(
            FTimerDelegate::CreateUObject(this, &ThisClass::RequestListings, SearchGeneration));
    }
}

void UMythicJourneyVM::ReadGame(UCommonSession_SearchResult &Game, bool bInvitation) {
    const auto &Session = Game.Result.Session;
    const auto &Config = Session.SessionSettings;
    Record = bInvitation ? ERecord::Invitation : Config.bIsDedicated ? ERecord::Server : ERecord::World;
    Result = &Game;
    Id = Game.GetDescription();
    const FString Owner = Game.GetHostDisplayName();
    const bool bUseHost = !Owner.IsEmpty() && (!Config.bIsLANMatch || UMythicSaveGameSubsystem::LocalNameError(Owner).IsEmpty());
    Name = bUseHost ? FText::FromString(Owner) : GetDefault<UMythicSessionSettings>()->StartingWorldName;

    Capacity = Config.NumPublicConnections + Config.NumPrivateConnections;
    const int32 Public = FMath::Max(0, Session.NumOpenPublicConnections);
    const int32 Open = Public + FMath::Max(0, Session.NumOpenPrivateConnections);
    Players = FMath::Max(0, Capacity - Open);
    // Reserved places contribute to the population, but an open search cannot offer them to strangers.
    Places = Capacity > 0 ? (bInvitation ? Open : Public) : INDEX_NONE;
    const int32 Ping = Game.GetPingInMs();
    Latency = Ping > 0 && Ping < MAX_QUERY_PING ? Ping : INDEX_NONE;
    const bool bBuildMatches = !Config.BuildUniqueId || Config.BuildUniqueId == GetBuildUniqueId();
    const bool bFull = !bInvitation && Places == 0;
    bAvailable = bBuildMatches && !bFull;
    if (!bBuildMatches) Detail = LOCTEXT("WrongVersion", "Different game version");
    else if (bFull) Detail = Open ? LOCTEXT("Reserved", "Invite only") : LOCTEXT("Full", "Full");
    else if (bInvitation) Detail = LOCTEXT("Invited", "Invitation");
    else Detail = FText();
}

UMythicJourneyVM *UMythicTitleScreen::GameEntry(UCommonSession_SearchResult &Result, bool bInvitation) {
    auto *Entry = NewObject<UMythicJourneyVM>(this);
    Entry->ReadGame(Result, bInvitation);
    return Entry;
}

void UMythicJourneyVM::SortGames(TArray<UObject *> &Games, EOrder Order) {
    Games.Sort([Order](const UObject &Left, const UObject &Right) {
        const auto &A = *CastChecked<UMythicJourneyVM>(&Left);
        const auto &B = *CastChecked<UMythicJourneyVM>(&Right);
        if ((A.Record == ERecord::Invitation) != (B.Record == ERecord::Invitation)) return A.Record == ERecord::Invitation;
        if (A.bAvailable != B.bAvailable) return A.bAvailable;
        if (Order == EOrder::Connection && A.Latency != B.Latency)
            return B.Latency == INDEX_NONE || (A.Latency != INDEX_NONE && A.Latency < B.Latency);
        if (Order == EOrder::Places && A.Places != B.Places) return A.Places > B.Places;
        // The suffix follows session order. Sorting its digits as text would put 10 before 2.
        const FText &First = A.SharedHostName.IsEmpty() ? A.Name : A.SharedHostName;
        const FText &Second = B.SharedHostName.IsEmpty() ? B.Name : B.SharedHostName;
        const int32 ByHost = First.CompareTo(Second);
        return ByHost ? ByHost < 0 : A.Id < B.Id;
    });
}

void UMythicTitleScreen::SearchFinished(bool bSuccess, const FText &Error,
    const UCommonSession_SearchSessionRequest *Listing) {
    if (!bSearching || Page != EPage::Join || !IsActivated()) return;
    TGuardValue<bool> Changing(bChangingPage, true);
    const bool bLocal = OnLocalNetwork();
    const auto *Invite = bLocal ? nullptr : GetGameInstance<UMythicGameInstance>()->GetRequestedSession();
    auto Entries = GameList->GetListItems();
    if (Listing && bSuccess) {
        Entries.Reserve(Entries.Num() + Listing->Results.Num());
        TSet<FString> Seen;
        Seen.Reserve(Listing->Results.Num());
        if (Invite && Browse == EMythicBrowse::Open) Seen.Add(Invite->GetDescription());
        for (UCommonSession_SearchResult *Result : Listing->Results) {
            if (!Result || Result->Result.Session.SessionSettings.bIsLANMatch != bLocal) continue;
            bool bDuplicate;
            Seen.Add(Result->GetDescription(), &bDuplicate);
            if (!bDuplicate) Entries.Add(GameEntry(*Result));
        }
        if (Listing->bIncomplete)
            ListingNote = LOCTEXT("PartialGames", "Some games may be missing.");
    }
    StopSearch();
    if (bSuccess && !IsCodePage()) {
        UMythicJourneyVM::DistinguishHosts(Entries);
        PrepareDirectory(MoveTemp(Entries));
    } else {
        Select(LastSession.FindRef(Browse));
    }
    const bool bEmpty = !GameList->GetNumItems() && BrowseResults.IsEmpty();
    FText Detail = ListingNote;
    if (bSuccess && bEmpty && Detail.IsEmpty()) {
        Detail = bLocal ? LOCTEXT("NoLocalGames", "No games found on this network.")
            : Browse == EMythicBrowse::Friends ? LOCTEXT("NoListedFriends", "No friends listed.")
            : Browse == EMythicBrowse::Servers ? LOCTEXT("NoListedServers", "No servers found.")
            : LOCTEXT("NoListedGames", "No open games.");
    }
    if (!bSuccess) {
        Detail = Error.IsEmpty() ? LOCTEXT("SearchProblem", "Search failed. Check your connection and refresh.") : Error;
        UMythicInterfaceAudioSubsystem::Respond(this, ESound::Denied);
    }
    if (BrowseResults.IsEmpty()) ReportGames(Detail);
    RefreshButtons();
    if (TurningTo || IsCodePage()) return;
    // A failed refresh can remove both the focused search field and its entire list.
    if (bEmpty && PageFocus != ReturnBtn.Get() && PageFocus != AccessChoice.Get() && !NeedsRosterRetry()) {
        PageFocus = Alternate.Get();
        Alternate->SetUserFocus(GetOwningPlayer());
    } else if (bLocal) {
        if (Selected() && PageFocus == Alternate.Get()) GameList->SetUserFocus(GetOwningPlayer());
        else RequestRefreshFocus();
    }
}

void UMythicTitleScreen::FitGameRows() {
    const float Width = GameList->GetCachedGeometry().GetLocalSize().X;
    for (auto *Row : GameList->GetDisplayedEntryWidgets()) CastChecked<UMythicGameRow>(Row)->FitColumns(Width);
    QueueGameRead();
}

void UMythicTitleScreen::QueueGameRead() {
    // Scroll, recycling and column layout can all move the same row before Slate arranges it.
    if (bGameReadQueued) return;
    bGameReadQueued = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this] {
        bGameReadQueued = false;
        if (Page != EPage::Join || TurningTo || bWaiting || bSearching) return;
        auto *Item = Selected();
        auto *Away = Item && FindGame->SelectionOffPage() ? Item : nullptr;
        if (OffscreenGame.Get() == Away) {
            ReadGameName();
            return;
        }
        OffscreenGame = Away;
        RefreshButtons();
    }));
}

void UMythicTitleScreen::ReadGameName() {
    if (Page != EPage::Join || TurningTo) return;
    auto *Entry = GameList->GetSelectedItem<UMythicJourneyVM>();
    const auto *Row = Entry ? GameList->GetEntryWidgetFromItem<UMythicGameRow>(Entry) : nullptr;
    if (!Entry || (Entry != OffscreenGame.Get() && (!Row || !Row->IsNameClipped()))) {
        UMythicUIManagerSubsystem::Transition(FullGameName, ESlateVisibility::Collapsed);
        return;
    }
    if (!FullGameName->GetText().IdenticalTo(Entry->Name)) {
        UMythicUIManagerSubsystem::CancelTransition(FullGameName);
        FullGameName->SetText(Entry->Name);
        FullGameName->SetRenderOpacity(0.f);
    }
    UMythicUIManagerSubsystem::Transition(FullGameName, ESlateVisibility::HitTestInvisible);
}

void UMythicTitleScreen::ReportGames(const FText &Feedback) {
    Note(SearchNote, Feedback);
    const bool bShow = !Feedback.IsEmpty() && !GameList->GetNumItems();
    UMythicUIManagerSubsystem::Transition(SearchMark, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicTitleScreen::RefreshOrder() {
    Orders.Reset();
    if (BrowseResults.ContainsByPredicate([](const auto &Entry) { return Entry->Latency != INDEX_NONE; })) Orders.Add(EOrder::Connection);
    if (BrowseResults.ContainsByPredicate([](const auto &Entry) { return Entry->Places != INDEX_NONE; })) Orders.Add(EOrder::Places);
    Orders.Add(EOrder::Name);
    if (!Orders.Contains(GameOrder)) GameOrder = Orders[0];
    OrderControls->SetVisibility(Orders.Num() > 1 && BrowseResults.Num() > 1
        ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    switch (GameOrder) {
        case EOrder::Connection: OrderLabel->SetText(LOCTEXT("BestPing", "Best connection")); break;
        case EOrder::Places: OrderLabel->SetText(LOCTEXT("MostRoom", "Most open places")); break;
        case EOrder::Name: OrderLabel->SetText(LOCTEXT("ByHost", "By name")); break;
    }
}

void UMythicTitleScreen::ChangeOrder(int32 Direction) {
    if (Page != EPage::Join || bSearching || TurningTo || bWaiting || !OrderControls->IsVisible()) return;
    const int32 Count = Orders.Num();
    if (Count < 2) return;
    const int32 Current = Orders.IndexOfByKey(GameOrder);
    GameOrder = Orders[(Current + Count + Direction) % Count];
    TGuardValue<bool> Changing(bChangingPage, true);
    TArray<UObject *> Entries;
    Entries.Reserve(BrowseResults.Num());
    for (UMythicJourneyVM *Entry : BrowseResults) Entries.Add(Entry);
    PrepareDirectory(MoveTemp(Entries));
    if (Selected() && !HasFocus(GameList, GetOwningPlayer())) GameList->SetUserFocus(GetOwningPlayer());
    UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change);
}

void UMythicTitleScreen::PrepareDirectory(TArray<UObject *> Entries) {
    if (Entries.Num() <= JoinRowsWithoutSearch) {
        // A hidden search field must not keep filtering later replies.
        if (!Entries.IsEmpty()) LastQuery.Remove(Browse);
        UMythicJourneyVM::SortGames(Entries, GameOrder);
        GameList->SetListItems(Entries);
        Select(LastSession.FindRef(Browse));
        return;
    }
    const bool bOpening = BrowseResults.IsEmpty();
    BrowseResults.Reset(Entries.Num());
    for (UObject *Object : Entries) BrowseResults.Add(CastChecked<UMythicJourneyVM>(Object));
    RefreshOrder();
    UMythicJourneyVM::SortGames(Entries, GameOrder);
    TArray<FMythicCollectionChoice> Searchable;
    Searchable.Reserve(Entries.Num());
    for (UObject *Object : Entries) Searchable.Emplace(Object, CastChecked<UMythicJourneyVM>(Object)->Name);
    if (bOpening) {
        FindGame->RestoreSearch(LastQuery.FindRef(Browse));
        FindGame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        UMythicUIManagerSubsystem::Transition(DirectoryTools, ESlateVisibility::SelfHitTestInvisible);
    }
    FindGame->Present(MoveTemp(Searchable));
    FilterDirectory();
}

void UMythicTitleScreen::FilterDirectory() {
    if (BrowseResults.IsEmpty() || Page != EPage::Join || TurningTo || bWaiting) return;
    TGuardValue<bool> Changing(bChangingPage, true);
    UObject *Keep = FindGame->PreviousChoice();
    const auto &Matches = FindGame->Matches();
    if (Matches.IsEmpty()) GameList->ClearSelection();
    GameList->SetListItems(Matches);
    if (!Keep) Keep = UMythicJourneyVM::Preferred(Matches, LastSession.FindRef(Browse));
    if (Keep) FindGame->Reveal(Keep);
    QueueGameRead();
    FText Feedback = ListingNote;
    if (Matches.IsEmpty()) {
        Feedback = ListingNote.IsEmpty() ? LOCTEXT("NoMatches", "No matches")
            : FText::Format(LOCTEXT("NoMatchesHere", "No matches. {0}"), ListingNote);
    }
    ReportGames(Feedback);
    RefreshButtons();
}

void UMythicTitleScreen::ResolveCode() {
    NameField->Editor->SetIsPassword(true);
    const auto Platform = Online::GetSessionInterface(GetWorld());
    const auto User = GetOwningLocalPlayer()->GetPreferredUniqueNetId().GetUniqueNetId();
    const FString Code = NameField->Editor->GetText().ToString().TrimStartAndEnd();
    const auto Id = Platform && !Code.IsEmpty() ? Platform->CreateSessionIdFromString(Code) : FUniqueNetIdPtr();
    if (!User || !Id || !Id->IsValid()) {
        RefreshButtons();
        Explain(LOCTEXT("InvalidCode", "Check the code and try again."));
        NameField->Editor->SetUserFocus(GetOwningPlayer());
        return;
    }
    bSearching = true;
    BeginWait();
    const uint32 Revision = SearchGeneration;
    const auto Found = FOnSingleSessionResultCompleteDelegate::CreateWeakLambda(this,
        [this, Revision](int32, bool bSuccess, const FOnlineSessionSearchResult &Match) {
            if (!bSearching || Revision != SearchGeneration || !IsActivated()) return;
            NameField->Editor->SetIsPassword(true);
            if (!bSuccess || !Match.IsValid()) {
                SearchFinished(false, LOCTEXT("CodeMissing", "That game is unavailable. Check the code or ask for a new invitation."));
                NameField->Editor->SetUserFocus(GetOwningPlayer());
                return;
            }
            auto *Result = NewObject<UCommonSession_SearchResult>(this);
            Result->Result = Match;
            GameList->AddItem(GameEntry(*Result));
            SearchFinished(true, FText());
            GameList->SetUserFocus(GetOwningPlayer());
        });
    Note(Notice(), FText());
    ReportGames(LOCTEXT("FindingCode", "Checking the code…"));
    RefreshButtons();
    NameField->Editor->SetUserFocus(GetOwningPlayer());
    if (!Platform->FindSessionById(*User, *Id, *User, Found) && bSearching) {
        SearchFinished(false, LOCTEXT("CodeUnsupported", "Code lookup is unavailable. Ask for an invitation."));
    }
}

void UMythicTitleScreen::NameCommitted(const FText &, ETextCommit::Type Method) {
    if (Method != ETextCommit::OnEnter || !IsCodePage() || !NameField->IsVisible()) return;
    if (Selected()) GameList->SetUserFocus(GetOwningPlayer());
    else Choose();
}

void UMythicTitleScreen::NameChanged(const FText &) {
    if (bChangingPage || bWaiting) return;
    Note(Notice(), FText());
    if (!IsCodePage()) return;
    StopSearch();
    GameList->ClearSelection();
    GameList->ClearListItems();
    ReportGames(FText());
    RefreshButtons();
}

void UMythicTitleScreen::FindFriend(const FUniqueNetId &Friend) {
    const auto Platform = Online::GetSessionInterface(GetWorld());
    if (!Platform || !CanUseOnlinePlay()) {
        HandleError(LOCTEXT("FriendOffline", "Sign in to join your friend."));
        return;
    }
    const uint32 Revision = SearchGeneration;
    SetPending(true, LOCTEXT("FindingGames", "Looking for games"));
    FriendUserIndex = GetOwningLocalPlayer()->GetLocalPlayerIndex();
    FriendSearch = Platform->AddOnFindFriendSessionCompleteDelegate_Handle(FriendUserIndex,
        FOnFindFriendSessionCompleteDelegate::CreateWeakLambda(this,
            [this, Revision](int32, bool bSuccess, const TArray<FOnlineSessionSearchResult> &Matches) {
                if (Revision != SearchGeneration || !bWaiting || !IsActivated()) return;
                StopSearch();
                const auto *Match = Matches.FindByPredicate([](const auto &Row) { return Row.IsValid(); });
                if (!bSuccess || !Match) {
                    HandleError(LOCTEXT("FriendLeft", "Your friend is no longer available. Refresh to try again."));
                    return;
                }
                auto *Result = NewObject<UCommonSession_SearchResult>(this);
                Result->Result = *Match;
                GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>()->JoinSession(GetOwningPlayer(), Result);
            }));
    if (!Platform->FindFriendSession(FriendUserIndex, Friend) && Revision == SearchGeneration) {
        StopSearch();
        HandleError(LOCTEXT("NoFriendSession", "Could not find that game. Ask your friend for an invitation."));
    }
}

void UMythicTitleScreen::RefreshVisitor() {
    bCanChangeVisitor = false;
    VisitNote = FText();
    if (!CanUseOnlinePlay()) return;
    const auto Roster = Saves()->GetLocalCharacters(*GetOwningPlayer());
    if (!Saves()->HasReadableRoster()) {
        VisitorId.Reset();
        VisitNote = UMythicSaveGameSubsystem::RosterReadError();
        return;
    }
    if (VisitorId.IsEmpty()) VisitorId = Saves()->GetLocalSelection(*GetOwningPlayer());
    const auto *Chosen = Roster.FindByPredicate([this](const auto &Row) {
        return !Row.bIsDead && Row.CharacterID == VisitorId;
    });
    if (!Chosen) {
        VisitorId.Reset();
        VisitNote = LOCTEXT("FirstVisitNew", "Each host saves your progress. Choose a name and look for your first visit.");
        return;
    }
    bCanChangeVisitor = Roster.Num() > 1 || Roster.Num() < UMythicPersistenceSettings::Get().LocalCharacterSlots;
    VisitNote = FText::Format(LOCTEXT("FirstVisit", "Each host saves your progress. On your first visit, you bring only {0}’s name and look."),
                              FText::FromString(Chosen->DisplayName));
}

void UMythicTitleScreen::StartJoin() {
    auto *Item = Selected();
    if (!CanUseOnlinePlay() || !Item || (!Item->Result && !Item->FriendId) || !Item->bAvailable) {
        Explain(LOCTEXT("Unavailable", "That game is unavailable. Refresh and choose an open game."));
        return;
    }
    LastSession.Add(Browse, Item->Id);
    StopSearch();
    if (VisitorId.IsEmpty()) {
        AfterRoster = EPage::Join;
        if (Saves()->GetLocalCharacters(*GetOwningPlayer()).IsEmpty()) {
            AfterCreation = EPage::Join;
            Show(EPage::Create);
        } else {
            Show(EPage::Characters);
        }
        return;
    }
    const uint32 Revision = ++OpenRevision;
    SetPending(true, LOCTEXT("Joining", "Joining game"));
    Saves()->CheckLocalCharacter(*GetOwningPlayer(), VisitorId, FMythicRosterChecked::CreateWeakLambda(this,
        [this, Revision, Target = TWeakObjectPtr<UMythicJourneyVM>(Item), Id = VisitorId](
            ERecordState State, const FMythicFirstVisit &Visit) {
            if (!bWaiting || Revision != OpenRevision || !IsActivated()) return;
            auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
            auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
            const auto *Entry = Target.Get();
            if (!Sessions || !Player || !CanUseOnlinePlay() || Page != EPage::Join || Id != VisitorId
                || !Entry || Entry != Selected() || !Entry->bAvailable || (!Entry->FriendId && !Entry->Result)) {
                HandleError(LOCTEXT("Unavailable", "That game is unavailable. Refresh and choose an open game."));
                return;
            }
            if (State != ERecordState::Ready || !UMythicSaveGameSubsystem::LocalNameError(Visit.DisplayName).IsEmpty()) {
                SetPending(false);
                AfterRoster = EPage::Join;
                Show(EPage::Characters, LOCTEXT("CharacterMissing", "Choose another character or create a new one."));
                return;
            }
            Player->PrepareVisit(Visit);
            if (Entry->FriendId) FindFriend(*Entry->FriendId);
            else Sessions->JoinSession(GetOwningPlayer(), Entry->Result);
        }));
}

void UMythicTitleScreen::CancelJoin() {
    if (!bWaiting || Page != EPage::Join || !BreakAway->GetIsEnabled()) return;
    // Invalidate the save check and friend lookup before the platform can reply to cancellation.
    ++OpenRevision;
    StopSearch();
    SetPending(false);
    if (auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>()) Sessions->CancelPendingTravel();
    if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Player->CancelVisit();
    PageFocus = GameList.Get();
    RefreshButtons();
    RequestRefreshFocus();
    UMythicInterfaceAudioSubsystem::Respond(this, ESound::Back);
}

bool UMythicTitleScreen::RetireListing(const FText &Reason) {
    auto *Entry = Selected();
    const bool bCode = IsCodePage();
    if (bCode) {
        GameList->ClearListItems();
        PageFocus = NameField->Editor.Get();
    } else {
        PageFocus = Alternate.Get();
    }
    const bool bKeepRow = Entry && !bCode;
    if (bKeepRow) {
        auto *Game = GetGameInstance<UMythicGameInstance>();
        if (Entry->Result && Entry->Result == Game->GetRequestedSession()) Game->SetRequestedSession(nullptr);
        // The last reply no longer describes this game. Keep its name and the reason together until refresh.
        Entry->bAvailable = false;
        Entry->Capacity = 0;
        Entry->Players = 0;
        Entry->Places = INDEX_NONE;
        Entry->Latency = INDEX_NONE;
        Entry->SetDetail(Reason);
        GameList->RegenerateAllEntries();
    }
    RefreshButtons();
    return bKeepRow;
}

void UMythicTitleScreen::SessionFinished(const FOnlineResultInformation &Result) {
    if (!bWaiting || !IsActivated()) return;
    if (!Result.bWasSuccessful) {
        HandleError(Result.ErrorText.IsEmpty() ?
            LOCTEXT("SessionProblem", "Could not connect. Check the game and try again.") : Result.ErrorText);
    } else {
        // The loading screen owns cancellation once travel begins.
        GetWorld()->GetTimerManager().ClearTimer(Wait);
        if (Page == EPage::Join) BreakAway->SetIsEnabled(false);
        GetGameInstance<UMythicGameInstance>()->SetRequestedSession(nullptr);
        Note(Notice(), FText());
        UMythicInterfaceAudioSubsystem::Respond(this, ESound::Open);
    }
}

void UMythicTitleScreen::ShowInvitation() {
    if (IsActivated() && !bWaiting && Page != EPage::Comfort && Page != EPage::Create) {
        AfterRoster = EPage::Title;
        Browse = EMythicBrowse::Open;
        Show(EPage::Join);
    }
}

void UMythicTitleScreen::HandleError(const FText &Reason, bool bAtJoin) {
    if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Player->CancelVisit();
    const bool bOnRecord = bWaiting && Page == EPage::Join && RetireListing(Reason);
    SetPending(false);
    // Identity callbacks can refresh the lamp while the player reads the reason beside Join.
    JoinProblem = bAtJoin ? Reason : FText();
    if (!bOnRecord) Note(bAtJoin ? Connection.Get() : Notice(), Reason);
    if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
        Audio->PlayTravelError();
    }
    RequestRefreshFocus();
}

#undef LOCTEXT_NAMESPACE
