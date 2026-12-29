// Copyright Stellar Games. All Rights Reserved.

#include "UI/FrontEnd/MythicTitleScreen.h"

#include "Blueprint/WidgetTree.h"
#include "CommonActionWidget.h"
#include "CommonButtonBase.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "CommonRotator.h"
#include "Components/Button.h"
#include "CommonSessionSubsystem.h"
#include "CommonTextBlock.h"
#include "CommonUIExtensions.h"
#include "CommonUserTypes.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/VerticalBox.h"
#include "Engine/LocalPlayer.h"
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
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Settings/MythicSettingsScreenBase.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicTitle"

namespace {
using EPage = EMythicJourneyPage;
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
    ShowPrint(*Pictogram, Print);
}

void UMythicJourneySelector::ShowAccess(EMythicHostAccess Policy) {
    ShowPrint(*Pictogram, Policies.FindRef(Policy));
}

void UMythicJourneySelector::ShowBrowse(EMythicBrowse Source) {
    ShowPrint(*Pictogram, Sources.FindRef(Source));
}

void UMythicJourneyRow::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    const auto *Entry = CastChecked<UMythicJourneyVM>(Object);
    NameText->SetText(Entry->Name);
    Note(DetailText, Entry->Detail);
}

void UMythicTitleScreen::NativeOnInitialized() {
    Super::NativeOnInitialized();
    FMythicActionRim::BindNavigation(*ChooseSymbol, *DismissSymbol);

    const auto Bind = [this](UCommonButtonBase *Button, auto Callback) {
        Button->OnFocusReceived().AddUObject(this, &ThisClass::Remember, static_cast<UWidget *>(Button));
        Button->OnClicked().AddWeakLambda(this, [this, Button, Callback] {
            if (!IsActivated() || bWaiting) return;
            Remember(Button);
            Callback();
        });
    };
    Bind(ContinueBtn, [this] { Continue(); });
    Bind(CharactersBtn, [this] { Show(EPage::Characters); });
    Bind(HostBtn, [this] { Show(EPage::Host); });
    Bind(JoinBtn, [this] { Show(EPage::Join); });
    Bind(OptionsBtn, [this] { OpenSettings(); });
    Bind(CreditsBtn, [this] { Show(EPage::Credits); });
    Bind(QuitBtn, [this] { GetGameInstance<UMythicGameInstance>()->AskToQuit(); });
    Bind(Forward, [this] { Choose(); });
    Bind(Alternate, [this] { Other(); });
    Bind(Erase, [this] { ConfirmErase(); });
    Bind(ReturnBtn, [this] { NativeOnHandleBackAction(); });
    AccessChoice->OnFocusReceived().AddUObject(this, &ThisClass::Remember, static_cast<UWidget *>(AccessChoice));
    AccessChoice->OnRotatedEvent.AddWeakLambda(this, [this](int32 Index, bool) {
        if (Page == EPage::Join) {
            Browse = static_cast<EMythicBrowse>(Index);
            Show(EPage::Join);
            return;
        }
        Hosting = static_cast<EMythicHostAccess>(Index);
        Remember(AccessChoice);
        Note(Message, FText());
        RefreshButtons();
        UMythicInterfaceAudioSubsystem::Respond(this, ESound::Change);
    });
    AccessChoice->OnClicked().AddUObject(AccessChoice.Get(), &UCommonRotator::ShiftTextRight);
    AccessLeft->OnClicked.AddDynamic(AccessChoice.Get(), &UCommonRotator::ShiftTextLeft);
    AccessRight->OnClicked.AddDynamic(AccessChoice.Get(), &UCommonRotator::ShiftTextRight);
    CharacterName->OnTextChanged.AddDynamic(this, &ThisClass::NameChanged);
    Records->OnItemSelectionChanged().AddUObject(this, &ThisClass::OnSelection);
    Records->OnItemClicked().AddUObject(this, &ThisClass::OnItemChosen);
}

void UMythicTitleScreen::Remember(UWidget *Widget) {
    if (Page == EPage::Title) TitleFocus = Widget;
    else PageFocus = Widget;
}

UWidget *UMythicTitleScreen::NativeGetDesiredFocusTarget() const {
    if (Page != EPage::Title && HasFocus(CharacterName, GetOwningPlayer())) return CharacterName;
    if (Page != EPage::Title && HasFocus(Records, GetOwningPlayer())) return Records;
    UWidget *Last = Page == EPage::Title ? TitleFocus.Get() : PageFocus.Get();
    if (Last && Last->IsVisible() && Last->GetIsEnabled()) return Last;
    if (Page == EPage::Title) return ContinueBtn;
    if (Page == EPage::Comfort && ComfortRows->HasAnyChildren()) return ComfortRows->GetChildAt(0);
    if (Page == EPage::Create) return CharacterName;
    if (Page == EPage::Host || (Page == EPage::Join && AccessControls->IsVisible()
        && !GetGameInstance<UMythicGameInstance>()->GetRequestedSession())) return AccessChoice;
    if (Records->GetNumItems() && Records->GetIsEnabled()) return Records;
    for (auto *Button : {Forward.Get(), Alternate.Get(), ReturnBtn.Get()}) {
        if (Button->IsVisible() && Button->GetIsEnabled()) return Button;
    }
    return nullptr;
}

void UMythicTitleScreen::NativeOnActivated() {
    Super::NativeOnActivated();
    auto *Game = GetGameInstance<UMythicGameInstance>();
    Game->OnInvitation.AddUObject(this, &ThisClass::ShowInvitation);
    Game->OnJourneyError.AddUObject(this, &ThisClass::HandleError);
    if (const auto Sessions = Game->GetSubsystem<UCommonSessionSubsystem>()) {
        Sessions->OnCreateSessionCompleteEvent.AddUObject(this, &ThisClass::SessionFinished);
        Sessions->OnJoinSessionCompleteEvent.AddUObject(this, &ThisClass::SessionFinished);
    }
    if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
        Player->OnLoginResult.AddWeakLambda(this, [this](bool bSucceeded) {
            if (!IsActivated()) return;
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

    if (bFirstActivation) {
        bFirstActivation = false;
        const auto *Settings = UMythicUserSettings::Get();
        Show(Settings && !Settings->HasSeenComfort() ? EPage::Comfort : EPage::Title);
    } else {
        if (Page == EPage::Comfort) PrepareComfort();
        UpdateTitle();
        RefreshButtons();
    }
    if (Game->GetRequestedSession() && Page != EPage::Comfort) ShowInvitation();
    if (FText Error = Game->TakeJourneyError(); !Error.IsEmpty()) HandleError(Error);
    RequestRefreshFocus();
}

void UMythicTitleScreen::NativeOnDeactivated() {
    StopSearch();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Wait);
    if (auto *Game = GetGameInstance<UMythicGameInstance>()) {
        Game->OnInvitation.RemoveAll(this);
        Game->OnJourneyError.RemoveAll(this);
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

void UMythicTitleScreen::RefreshIdentity() {
    if (Page == EPage::Characters || Page == EPage::Join) {
        Show(Page);
    } else {
        Note(Message, FText());
        UpdateTitle();
        RefreshButtons();
    }
}

void UMythicTitleScreen::PrepareComfort() {
    const auto *Screen = SettingsScreen ? Cast<UMythicSettingsScreenBase>(SettingsScreen->GetDefaultObject()) : nullptr;
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    if (!Catalog) return;

    if (!ComfortRows->HasAnyChildren()) {
        for (FName Key : ComfortOptions) {
            const auto *Def = Catalog->Settings.FindByPredicate([Key](const auto &Setting) {
                return Setting.Source == EMythicSettingSource::Property && Setting.SourceName == Key;
            });
            if (!Def || !UMythicSettingAccess::IsSettingAvailable(*Def)) continue;
            if (!ComfortControl) continue;
            auto *Row = WidgetTree->ConstructWidget<UMythicSettingRowBase>(ComfortControl);
            Row->SetDefinition(*Def, nullptr);
            Row->OnAdjustment.BindUObject(this, &ThisClass::ApplyComfort);
            ComfortRows->AddChild(Row);
        }
    }
    // Editable fields and button children must never become separate stops during first launch.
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
    UMythicSettingAccess::CommitStaged();
    if (auto *Settings = UMythicUserSettings::Get()) Settings->ApplyComfort();
}

void UMythicTitleScreen::UpdateTitle() {
    const auto Characters = Saves()->GetLocalCharacters(*GetOwningPlayer());
    const FString Id = Saves()->GetLocalSelection(*GetOwningPlayer());
    const auto *Chosen = Characters.FindByPredicate([&Id](const auto &Row) { return Row.CharacterID == Id; });
    Note(LastCharacter, Chosen ? FText::Format(LOCTEXT("ReturnTo", "{0}  ·  {1}"),
        FText::FromString(Chosen->DisplayName), Chosen->bIsDead ? LOCTEXT("Fallen", "Fallen")
            : FText::Format(LOCTEXT("CharacterLevel", "Level {0}"), FText::AsNumber(Chosen->Level))) : FText());
    if (Page != EPage::Title) return;
    const auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer());
    const bool bSigningIn = Player && Player->IsSigningIn();
    const bool bOnline = !bSigningIn && CanUseOnlinePlay();
    Note(Connection, bSigningIn ? LOCTEXT("SigningIn", "Signing in…")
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
    const auto Characters = Saves()->GetLocalCharacters(*GetOwningPlayer());
    const FString Chosen = Saves()->GetLocalSelection(*GetOwningPlayer());
    if (Characters.IsEmpty()) {
        AfterCreation = EPage::Title;
        Show(EPage::Create);
        return;
    }
    if (Chosen.IsEmpty() || !Saves()->SelectLocalCharacter(*GetOwningPlayer(), Chosen)) {
        Show(EPage::Characters);
        Explain(LOCTEXT("NoLastSave", "Choose an available character to continue."));
        return;
    }
    SetPending(true);
    GetGameInstance<UMythicGameInstance>()->ContinueGame();
}

void UMythicTitleScreen::SetPending(bool bPending, const FText &Progress) {
    bWaiting = bPending;
    if (bPending) BeginWait();
    else GetWorld()->GetTimerManager().ClearTimer(Wait);
    Commands->SetVisibility(bPending ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Choices->SetIsEnabled(!bPending);
    Journey->SetIsEnabled(!bPending);
    Note(Message, Progress);
}

void UMythicTitleScreen::Explain(const FText &Reason) {
    Note(Message, Reason);
    if (!Reason.IsEmpty()) UMythicInterfaceAudioSubsystem::Respond(this, ESound::Denied);
}

UMythicJourneyVM *UMythicTitleScreen::Add(const FString &Id, const FText &Name, const FText &Detail) {
    auto *Entry = NewObject<UMythicJourneyVM>(this);
    Entry->Id = Id;
    Entry->Name = Name;
    Entry->Detail = Detail;
    Records->AddItem(Entry);
    return Entry;
}

UMythicJourneyVM *UMythicTitleScreen::Selected() const {
    UObject *Item = Records->GetSelectedItem();
    return Item && Records->GetIndexForItem(Item) != INDEX_NONE ? Cast<UMythicJourneyVM>(Item) : nullptr;
}

void UMythicTitleScreen::Select(const FString &Id) {
    if (!Records->GetNumItems()) return;
    UObject *Item = Records->GetItemAt(0);
    for (UObject *Candidate : Records->GetListItems()) {
        if (CastChecked<UMythicJourneyVM>(Candidate)->Id == Id) {
            Item = Candidate;
            break;
        }
    }
    Records->SetSelectedItem(Item);
    Records->RequestScrollItemIntoView(Item);
}

void UMythicTitleScreen::OnSelection(UObject *Object) {
    if (bChangingPage || !Object || Records->GetIndexForItem(Object) == INDEX_NONE) return;
    const auto *Item = CastChecked<UMythicJourneyVM>(Object);
    if (Page == EPage::Join) LastSession = Item->Id;
    Remember(Records);
    RefreshButtons();
    UMythicInterfaceAudioSubsystem::Respond(this, ESound::Focus);
}

void UMythicTitleScreen::OnItemChosen(UObject *Object) {
    if (!Object || bChangingPage || bWaiting || Records->GetIndexForItem(Object) == INDEX_NONE) return;
    Records->SetSelectedItem(Object);
    Remember(Records);
    RefreshButtons();
}

void UMythicTitleScreen::Show(EPage Target) {
    if (bWaiting) return;
    TGuardValue<bool> Changing(bChangingPage, true);
    StopSearch();
    PageFocus.Reset();
    const bool bEntered = Page != Target;
    if (bEntered && Page == EPage::Comfort) {
        for (auto *Button : {Forward.Get(), Alternate.Get()}) {
            for (auto Direction : {EUINavigation::Up, EUINavigation::Down, EUINavigation::Next, EUINavigation::Previous}) {
                Button->SetNavigationRuleBase(Direction, EUINavigationRule::Escape);
            }
        }
    }
    Page = Target;
    const bool bTitle = Page == EPage::Title;
    DismissLabel->SetText(bTitle ? LOCTEXT("Quit", "Quit") : LOCTEXT("Back", "Back"));
    DismissCue->SetVisibility(Page == EPage::Comfort ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Choices->SetVisibility(bTitle ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    Journey->SetVisibility(bTitle ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
    CharacterName->SetVisibility((Page == EPage::Create || IsCodePage()) ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    AccessControls->SetVisibility((Page == EPage::Host || (Page == EPage::Join && CanUseOnlinePlay())) ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    Note(AccessNote, FText());
    ComfortRows->SetVisibility(Page == EPage::Comfort ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    Records->ClearSelection();
    Records->ClearListItems();
    Note(Message, FText());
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
            Note(JourneyNote, LOCTEXT("ComfortNote", "Adjust now or later in Settings."));
            PrepareComfort();
            break;
        case EPage::Characters: {
            Chapter = CharactersBtn;
            JourneyTitle->SetText(LOCTEXT("Characters", "Characters"));
            for (const auto &Entry : Saves()->GetLocalCharacters(*GetOwningPlayer())) {
                Add(Entry.CharacterID, FText::FromString(Entry.DisplayName), Summary(Entry))->bAvailable = !Entry.bIsDead;
            }
            if (!Records->GetNumItems()) Note(JourneyNote, LOCTEXT("EmptyRoster", "Create your first character to begin."));
            else Select(Saves()->GetLocalSelection(*GetOwningPlayer()));
            break;
        }
        case EPage::Create:
            Chapter = CharactersBtn;
            JourneyTitle->SetText(LOCTEXT("Create", "New character"));
            CharacterName->SetHintText(LOCTEXT("Name", "Your name"));
            Note(JourneyNote, LOCTEXT("CreateNote", "Choose a name. You can change your appearance from Character in the world."));
            if (bEntered) CharacterName->SetText(FText());
            break;
        case EPage::Host: {
            Chapter = HostBtn;
            JourneyTitle->SetText(LOCTEXT("Host", "Host"));
            Note(JourneyNote, Session->StartingWorldName);
            AccessChoice->PopulateTextLabels({
                LOCTEXT("Private", "Private"), LOCTEXT("Invitation", "Invite only"),
                LOCTEXT("Friends", "Friends"), LOCTEXT("Public", "Public")
            });
            AccessChoice->SetSelectedItem(static_cast<int32>(Hosting));
            break;
        }
        case EPage::Join:
            Chapter = JoinBtn;
            JourneyTitle->SetText(LOCTEXT("Join", "Join"));
            AccessChoice->PopulateTextLabels({LOCTEXT("Open", "Open games"), LOCTEXT("Friends", "Friends"),
                LOCTEXT("Servers", "Servers"), LOCTEXT("Code", "By code")});
            AccessChoice->SetSelectedItem(static_cast<int32>(Browse));
            if (IsCodePage()) {
                CharacterName->SetHintText(LOCTEXT("SessionCode", "Join code"));
                CharacterName->SetText(FText());
                Note(AccessNote, LOCTEXT("CodeHelp", "Enter a code from the host’s Party menu."));
            } else {
                StartSearch();
            }
            break;
        case EPage::Credits:
            Chapter = CreditsBtn;
            JourneyTitle->SetText(LOCTEXT("Credits", "Credits"));
            Note(JourneyNote, LOCTEXT("CreditsNote", "Mythic\nStellar Games\n\nMade with Unreal Engine\nEpic Games"));
            break;
    }
    if (Chapter) ShowPrint(*ChapterPrint, Chapter->Print);
    RefreshButtons();
    ClearFocusRestorationTarget();
    if (bEntered) {
        const auto *Preferences = UMythicUserSettings::Get();
        if (Turn && (!Preferences || !Preferences->GetReducedInterfaceMotion())) PlayAnimation(Turn);
        UMythicInterfaceAudioSubsystem::Respond(this, bTitle ? ESound::Back : ESound::Page);
    }
    if (UWidget *Focus = NativeGetDesiredFocusTarget()) Focus->SetUserFocus(GetOwningPlayer());
}

void UMythicTitleScreen::RefreshButtons() {
    if (Page == EPage::Title) return;
    const auto *Item = Selected();
    const bool bCharacter = Page == EPage::Characters;
    const bool bFull = Records->GetNumItems() >= UMythicPersistenceSettings::Get().LocalCharacterSlots;
    FText Main;
    FText Secondary;
    bool bEnabled = true;
    switch (Page) {
        case EPage::Comfort:
            Main = LOCTEXT("UseSettings", "Use these settings");
            Secondary = LOCTEXT("AllSettings", "All settings");
            break;
        case EPage::Characters:
            if (Item) {
                Main = LOCTEXT("Play", "Play");
                bEnabled = Item->bAvailable;
            }
            if (!bFull) Secondary = LOCTEXT("New", "New character");
            if (bFull) Note(JourneyNote, LOCTEXT("AllSlots", "All character slots are in use."));
            break;
        case EPage::Create:
            Main = LOCTEXT("CreateButton", "Create character");
            break;
        case EPage::Host:
            AccessChoice->ShowAccess(Hosting);
            switch (Hosting) {
                case EMythicHostAccess::Private:
                    Note(AccessNote, LOCTEXT("PrivateNote", "Only you. No online session."));
                    break;
                case EMythicHostAccess::Invitation:
                    Note(AccessNote, LOCTEXT("InvitationNote", "Invite a friend from Party."));
                    break;
                case EMythicHostAccess::Friends:
                    Note(AccessNote, LOCTEXT("FriendsNote", "Friends can join through your profile."));
                    break;
                case EMythicHostAccess::Public:
                    Note(AccessNote, LOCTEXT("PublicNote", "Anyone browsing can join."));
                    break;
            }
            Main = Hosting == EMythicHostAccess::Private ? LOCTEXT("PlayAlone", "Play privately")
                                                        : LOCTEXT("HostButton", "Start hosting");
            if (Hosting != EMythicHostAccess::Private && !CanUseOnlinePlay()) {
                bEnabled = false;
                Secondary = LOCTEXT("SignIn", "Sign in");
            }
            break;
        case EPage::Join:
            AccessChoice->ShowBrowse(Browse);
            if (Item && (Item->Result || Item->FriendId)) {
                Main = LOCTEXT("JoinButton", "Join game");
                bEnabled = Item->bAvailable && CanUseOnlinePlay();
            }
            if (IsCodePage() && !Item && !bSearching) Main = LOCTEXT("Lookup", "Find game");
            if (!bSearching && !IsCodePage()) Secondary = CanUseOnlinePlay() ? LOCTEXT("Refresh", "Refresh") : LOCTEXT("SignIn", "Sign in");
            break;
        default:
            break;
    }
    Records->SetVisibility(Records->GetNumItems() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    FMythicUIStyle::SetCommand(Forward, Main, bEnabled);
    FMythicUIStyle::SetCommand(Alternate, Secondary);
    FMythicUIStyle::SetCommand(Erase, bCharacter && Item ? LOCTEXT("Delete", "Delete character") : FText());
    FMythicUIStyle::SetCommand(ReturnBtn, Page == EPage::Comfort ? FText() : LOCTEXT("Back", "Back"));
}

void UMythicTitleScreen::Choose() {
    if (!Forward->IsVisible() || !Forward->GetIsEnabled()) return;
    switch (Page) {
        case EPage::Comfort: {
            if (auto *Settings = UMythicUserSettings::Get()) Settings->CompleteComfort();
            Show(EPage::Title);
            if (GetGameInstance<UMythicGameInstance>()->GetRequestedSession()) ShowInvitation();
            break;
        }
        case EPage::Characters: {
            const auto *Item = Selected();
            if (Item && Saves()->SelectLocalCharacter(*GetOwningPlayer(), Item->Id)) {
                Continue();
            } else {
                Show(EPage::Characters);
                Explain(LOCTEXT("CharacterMissing", "That character is unavailable. Choose another."));
            }
            break;
        }
        case EPage::Create: {
            FText Error;
            if (!Saves()->CreateLocalCharacter(*GetOwningPlayer(), CharacterName->GetText().ToString(), Error)) {
                Explain(Error);
                CharacterName->SetUserFocus(GetOwningPlayer());
                return;
            }
            UMythicInterfaceAudioSubsystem::Respond(this, ESound::Receipt);
            if (AfterCreation == EPage::Title) Continue();
            else Show(AfterCreation);
            break;
        }
        case EPage::Host: StartHost(); break;
        case EPage::Join:
            if (IsCodePage() && !Selected()) ResolveCode();
            else if (const auto *Entry = Selected(); Entry && Entry->FriendId) FindFriend(*Entry->FriendId);
            else StartJoin();
            break;
        default: break;
    }
}

void UMythicTitleScreen::Other() {
    if (Page == EPage::Comfort) {
        OpenSettings();
    } else if (Page == EPage::Characters) {
        AfterCreation = EPage::Characters;
        Show(EPage::Create);
    } else if (!CanUseOnlinePlay()) {
        if (auto *Player = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) {
            Note(Message, LOCTEXT("SigningIn", "Signing in…"));
            Player->LoginToOnlineService();
        }
    } else if (Page == EPage::Join) {
        Show(EPage::Join);
    }
}

void UMythicTitleScreen::ConfirmErase() {
    const auto *Item = Selected();
    if (!Item || Page != EPage::Characters) return;
    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer());
    if (!Prompt) return;
    Prompt->Ask(FText::Format(LOCTEXT("EraseCharacter", "Delete {0}?"), Item->Name),
        LOCTEXT("EraseWarning", "This character and their belongings will be lost permanently. Your world and other characters will remain."),
        LOCTEXT("EraseConfirm", "Delete"), LOCTEXT("EraseCancel", "Keep"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this, Id = Item->Id](EMythicPromptAnswer Given) {
            if (Given != EMythicPromptAnswer::Confirmed || Page != EPage::Characters) return;
            const bool bDeleted = Saves()->DeleteLocalCharacter(*GetOwningPlayer(), Id);
            Show(EPage::Characters);
            if (!bDeleted) Explain(LOCTEXT("DeleteError", "Could not delete this character. Check your saves and try again."));
        }));
}

bool UMythicTitleScreen::NativeOnHandleBackAction() {
    if (bWaiting) return true;
    if (Page == EPage::Title) GetGameInstance<UMythicGameInstance>()->AskToQuit();
    else if (Page == EPage::Create) Show(AfterCreation);
    else if (Page == EPage::Comfort) Choose();
    else Show(EPage::Title);
    return true;
}

void UMythicTitleScreen::StartHost() {
    if (Hosting == EMythicHostAccess::Private) {
        Continue();
        return;
    }
    auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
    if (!Sessions || !CanUseOnlinePlay()) {
        Explain(LOCTEXT("HostOffline", "Sign in to host, or choose Private to play offline."));
        return;
    }
    const FString Id = Saves()->GetLocalSelection(*GetOwningPlayer());
    if (Id.IsEmpty()) {
        AfterCreation = EPage::Host;
        Show(EPage::Create);
        return;
    }
    if (!Saves()->SelectLocalCharacter(*GetOwningPlayer(), Id)) {
        Explain(LOCTEXT("HostNoCharacter", "Select an available character before hosting."));
        return;
    }
    auto *Request = Sessions->CreateOnlineHostSessionRequest();
    Request->MapID = UMythicGameInstance::GetPlayMapId();
    const auto *Settings = GetDefault<UMythicSessionSettings>();
    Request->MaxPlayerCount = Settings->CooperativeCapacity;
    Request->ModeNameForAdvertisement = Settings->StartingWorldName.ToString();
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
    return Page == EPage::Join && Browse == EMythicBrowse::Code && CanUseOnlinePlay();
}

void UMythicTitleScreen::BeginWait() {
    GetWorld()->GetTimerManager().SetTimer(Wait, this, &ThisClass::Timeout,
        GetDefault<UMythicSessionSettings>()->ConnectionTimeoutSeconds, false);
}

void UMythicTitleScreen::Timeout() {
    auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
    if (Sessions) Sessions->CancelPendingTravel();
    StopSearch();
    Note(JourneyNote, FText());
    HandleError(LOCTEXT("TimedOut", "No response. Check your connection and try again."));
    RefreshButtons();
}

void UMythicTitleScreen::StopSearch() {
    ++SearchGeneration;
    if (!bWaiting && GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Wait);
    if (Search) Search->OnSearchFinished.RemoveAll(this);
    Search = nullptr;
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
        Note(JourneyNote, LOCTEXT("NeedLogin", "Sign in to see invitations and open games. You can still play offline."));
        return;
    }
    if (auto *Invite = Game->GetRequestedSession(); Invite && Browse == EMythicBrowse::Open) {
        ShowResult(Invite, true);
        LastSession = Invite->GetDescription();
        Select(LastSession);
    }
    bSearching = true;
    BeginWait();
    if (Browse == EMythicBrowse::Friends) {
        Note(JourneyNote, LOCTEXT("FindingFriends", "Checking who is playing…"));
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
                    auto *Entry = Add(Id->ToString(), FText::FromString(Person->GetDisplayName()), LOCTEXT("Joinable", "Playing now"));
                    Entry->FriendId = Id;
                }
                SearchFinished(true, FText());
            });
        if (!Friends || !Friends->ReadFriendsList(User, List, Complete)) {
            if (bSearching) SearchFinished(false, LOCTEXT("ReadUnavailable", "Could not read friends. Use a code or try again."));
        }
        return;
    }
    Note(JourneyNote, Browse == EMythicBrowse::Servers ? LOCTEXT("SearchingServers", "Looking for servers…")
                                                      : LOCTEXT("Searching", "Looking for open games…"));
    Search = Sessions->CreateOnlineSearchSessionRequest();
    Search->bUseLobbies = Browse != EMythicBrowse::Servers;
    Search->OnSearchFinished.AddUObject(this, &ThisClass::SearchFinished);
    Sessions->FindSessions(GetOwningPlayer(), Search);
}

void UMythicTitleScreen::ShowResult(UCommonSession_SearchResult *Result, bool bInvitation) {
    if (!Result) return;
    const FString Id = Result->GetDescription();
    const FString Owner = Result->GetHostDisplayName();
    const auto &Session = Result->Result.Session;
    const auto &Config = Session.SessionSettings;
    const int32 Open = FMath::Max(0, Session.NumOpenPublicConnections + Session.NumOpenPrivateConnections);
    const int32 Capacity = Config.NumPublicConnections + Config.NumPrivateConnections;
    const bool bBuildMatches = !Config.BuildUniqueId || Config.BuildUniqueId == GetBuildUniqueId();
    const bool bFull = !bInvitation && Capacity > 0 && Open == 0;
    const FText Name = Owner.IsEmpty() ? GetDefault<UMythicSessionSettings>()->StartingWorldName : FText::FromString(Owner);
    FText Detail;
    if (!bBuildMatches) Detail = LOCTEXT("WrongVersion", "Different game version");
    else if (bFull) Detail = LOCTEXT("Full", "Full");
    else if (bInvitation) Detail = LOCTEXT("Invited", "Invitation");
    else if (Capacity > 0) {
        Detail = FText::Format(LOCTEXT("Players", "{0} / {1} playing"),
            FText::AsNumber(FMath::Max(0, Capacity - Open)), FText::AsNumber(Capacity));
        const int32 Ping = Result->GetPingInMs();
        if (Ping > 0 && Ping < MAX_QUERY_PING) {
            Detail = FText::Format(LOCTEXT("Latency", "{0}  ·  {1} ms"), Detail, FText::AsNumber(Ping));
        }
    }
    auto *Item = Add(Id, Name, Detail);
    Item->Result = Result;
    Item->bAvailable = bBuildMatches && !bFull;
}

void UMythicTitleScreen::SearchFinished(bool bSuccess, const FText &Error) {
    if (!bSearching || Page != EPage::Join || !IsActivated()) return;
    TGuardValue<bool> Changing(bChangingPage, true);
    const auto *Invite = GetGameInstance<UMythicGameInstance>()->GetRequestedSession();
    if (Search && bSuccess) {
        TSet<FString> Seen;
        if (Invite && Browse == EMythicBrowse::Open) Seen.Add(Invite->GetDescription());
        for (UCommonSession_SearchResult *Result : Search->Results) {
            if (!Result) continue;
            bool bDuplicate;
            Seen.Add(Result->GetDescription(), &bDuplicate);
            if (!bDuplicate) ShowResult(Result);
        }
    }
    StopSearch();
    Select(LastSession);
    FText Detail;
    if (bSuccess && !Records->GetNumItems()) {
        Detail = Browse == EMythicBrowse::Friends ? LOCTEXT("NobodyOnline", "No friends are available to join.")
            : Browse == EMythicBrowse::Servers ? LOCTEXT("NoServers", "No servers are available.")
            : LOCTEXT("NoGames", "No open games. Refresh or accept a friend's invitation.");
    }
    Note(JourneyNote, Detail);
    if (!bSuccess) Explain(Error.IsEmpty() ? LOCTEXT("SearchProblem", "Search failed. Check your connection and refresh.") : Error);
    RefreshButtons();
}

void UMythicTitleScreen::ResolveCode() {
    const auto Platform = Online::GetSessionInterface(GetWorld());
    const auto User = GetOwningLocalPlayer()->GetPreferredUniqueNetId().GetUniqueNetId();
    const FString Code = CharacterName->GetText().ToString().TrimStartAndEnd();
    const auto Id = Platform && !Code.IsEmpty() ? Platform->CreateSessionIdFromString(Code) : FUniqueNetIdPtr();
    if (!User || !Id || !Id->IsValid()) {
        Explain(LOCTEXT("InvalidCode", "Check the code and try again."));
        CharacterName->SetUserFocus(GetOwningPlayer());
        return;
    }
    bSearching = true;
    BeginWait();
    const uint32 Revision = SearchGeneration;
    const auto Found = FOnSingleSessionResultCompleteDelegate::CreateWeakLambda(this,
        [this, Revision](int32, bool bSuccess, const FOnlineSessionSearchResult &Match) {
            if (!bSearching || Revision != SearchGeneration || !IsActivated()) return;
            if (!bSuccess || !Match.IsValid()) {
                SearchFinished(false, LOCTEXT("CodeMissing", "That game is unavailable. Check the code or ask for a new invitation."));
                CharacterName->SetUserFocus(GetOwningPlayer());
                return;
            }
            auto *Result = NewObject<UCommonSession_SearchResult>(this);
            Result->Result = Match;
            ShowResult(Result);
            SearchFinished(true, FText());
            Records->SetUserFocus(GetOwningPlayer());
        });
    Note(Message, FText());
    Note(JourneyNote, LOCTEXT("FindingCode", "Checking the code…"));
    RefreshButtons();
    CharacterName->SetUserFocus(GetOwningPlayer());
    if (!Platform->FindSessionById(*User, *Id, *User, Found) && bSearching) {
        SearchFinished(false, LOCTEXT("CodeUnsupported", "Code lookup is unavailable. Ask for an invitation."));
    }
}

void UMythicTitleScreen::NameChanged(const FText &) {
    if (bChangingPage || bWaiting) return;
    Note(Message, FText());
    if (!IsCodePage()) return;
    StopSearch();
    Records->ClearSelection();
    Records->ClearListItems();
    Note(JourneyNote, FText());
    RefreshButtons();
}

void UMythicTitleScreen::FindFriend(const FUniqueNetId &Friend) {
    const auto Platform = Online::GetSessionInterface(GetWorld());
    if (!Platform || !CanUseOnlinePlay()) {
        Explain(LOCTEXT("FriendOffline", "Sign in to join your friend."));
        return;
    }
    const uint32 Revision = SearchGeneration;
    SetPending(true, LOCTEXT("FindingGames", "Looking for games…"));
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

void UMythicTitleScreen::StartJoin() {
    auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
    auto *Item = Selected();
    if (!Sessions || !CanUseOnlinePlay() || !Item || !Item->Result || !Item->bAvailable) {
        Explain(LOCTEXT("Unavailable", "That game is unavailable. Refresh and choose an open game."));
        return;
    }
    SetPending(true, LOCTEXT("Joining", "Joining game…"));
    Sessions->JoinSession(GetOwningPlayer(), Item->Result);
}

void UMythicTitleScreen::SessionFinished(const FOnlineResultInformation &Result) {
    if (!bWaiting || !IsActivated()) return;
    if (!Result.bWasSuccessful) {
        HandleError(Result.ErrorText.IsEmpty() ?
            LOCTEXT("SessionProblem", "Could not connect. Check the game and try again.") : Result.ErrorText);
    } else {
        GetGameInstance<UMythicGameInstance>()->SetRequestedSession(nullptr);
        Note(Message, FText());
        UMythicInterfaceAudioSubsystem::Respond(this, ESound::Open);
    }
}

void UMythicTitleScreen::ShowInvitation() {
    if (IsActivated() && !bWaiting && Page != EPage::Comfort && Page != EPage::Create) {
        Browse = EMythicBrowse::Open;
        Show(EPage::Join);
    }
}

void UMythicTitleScreen::HandleError(const FText &Reason) {
    SetPending(false);
    Explain(Reason);
    RequestRefreshFocus();
}

#undef LOCTEXT_NAMESPACE
