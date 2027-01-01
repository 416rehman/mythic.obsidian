// Copyright Stellar Games. All Rights Reserved.

#include "UI/FrontEnd/MythicPartyScreen.h"

#include "CommonActionWidget.h"
#include "CommonButtonBase.h"
#include "ICommonInputModule.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "CommonRotator.h"
#include "CommonSessionSubsystem.h"
#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/ListView.h"
#include "Components/SizeBox.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Interfaces/OnlineExternalUIInterface.h"
#include "Interfaces/OnlineFriendsInterface.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystemUtils.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicSessionSettings.h"
#include "TimerManager.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "World/Camping/MythicTags_Camping.h"

#define LOCTEXT_NAMESPACE "MythicParty"

namespace {
bool ActiveSession(const FNamedOnlineSession *Lobby) {
    if (!Lobby || !Lobby->SessionInfo.IsValid() || !Lobby->SessionInfo->IsValid()) return false;
    const auto State = Lobby->SessionState;
    return State == EOnlineSessionState::Pending || State == EOnlineSessionState::Starting || State == EOnlineSessionState::InProgress;
}

bool AcceptsInvites(const FNamedOnlineSession *Lobby) {
    return ActiveSession(Lobby) && !Lobby->SessionSettings.bIsLANMatch
        && Lobby->SessionSettings.bAllowJoinInProgress && Lobby->SessionSettings.bAllowInvites;
}

FText PartyDetail(const AMythicPlayerState &Player, bool bLocal) {
    const auto *Status = Player.GetCombatComponent();
    TArray<FText> Parts;
    if (bLocal) Parts.Add(LOCTEXT("Self", "You"));
    const auto &Seat = Player.GetPartySeat();
    if (Seat.bHost) Parts.Add(Seat.bSetsRules ? LOCTEXT("Host", "Host") : LOCTEXT("HostLocked", "Host · Rules locked"));
    else if (Seat.bSetsRules) Parts.Add(LOCTEXT("Admin", "Administrator"));
    if (UMythicTagComponent::Has(Status, GAS_STATE_DEAD)) Parts.Add(LOCTEXT("Dead", "Fallen"));
    else if (UMythicTagComponent::Has(Status, GAS_STATE_DOWNED)) Parts.Add(LOCTEXT("Down", "Downed"));
    else if (UMythicTagComponent::Has(Status, TAG_Status_Sleeping)) Parts.Add(LOCTEXT("Sleep", "Asleep"));
    return FText::Join(LOCTEXT("Separator", "  ·  "), Parts);
}
}

void UMythicPartyScreen::NativeOnInitialized() {
    Super::NativeOnInitialized();
    PartyListBounds->SetMaxDesiredHeight(RosterHeight);
    const auto &Input = ICommonInputModule::GetSettings();
    FMythicActionRim::Attach(*ChooseSymbol);
    ChooseSymbol->SetEnhancedInputAction(Input.GetEnhancedInputClickAction());
    ReturnBtn->SetActionBarPromptOnly(false);
    ReturnBtn->SetGlyphEnhancedAction(Input.GetEnhancedInputBackAction());
    ReturnBtn->SetLabelOverride(LOCTEXT("Back", "Back"));
    InviteBtn->OnClicked().AddUObject(this, &ThisClass::Invite);
    ShowCodeBtn->OnClicked().AddUObject(this, &ThisClass::ToggleCode);
    CopyCodeBtn->OnClicked().AddUObject(this, &ThisClass::CopyCode);
    ReturnBtn->OnClicked().AddWeakLambda(this, [this]() { DeactivateWidget(); });
    AccessChoice->PopulateTextLabels({LOCTEXT("Invite", "Invite only"), LOCTEXT("Friends", "Friends"), LOCTEXT("Public", "Public")});
    AccessChoice->OnRotatedEvent.AddUObject(this, &ThisClass::ChangeAccess);
    AccessChoice->OnClicked().AddUObject(AccessChoice.Get(), &UCommonRotator::ShiftTextRight);
    AccessLeft->OnClicked.AddDynamic(AccessChoice.Get(), &UCommonRotator::ShiftTextLeft);
    AccessRight->OnClicked.AddDynamic(AccessChoice.Get(), &UCommonRotator::ShiftTextRight);
    Roster->OnItemSelectionChanged().AddWeakLambda(this, [this](UObject *Row) {
        if (!bRefreshing && Row) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    });
}

void UMythicPartyScreen::NativeOnActivated() {
    Super::NativeOnActivated();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    Focus.Reset();
    bShowCode = false;
    ResultText->SetVisibility(ESlateVisibility::Collapsed);
    Game = GetWorld()->GetGameState<AMythicGameState>();
    if (Game.IsValid()) Game->OnRosterChanged.AddUObject(this, &ThisClass::RebuildRoster);
    if (auto *Local = GetOwningPlayerState<AMythicPlayerState>()) {
        Local->OnSessionAdminChangedNative.AddWeakLambda(this, [this](bool) {
            ClearUpdate();
            SessionChanged(NAME_GameSession);
        });
    }
    if (const auto Service = Online::GetSessionInterface(GetWorld())) {
        LobbyChanged = Service->AddOnSessionSettingsUpdatedDelegate_Handle(FOnSessionSettingsUpdatedDelegate::CreateWeakLambda(
            this, [this](FName Name, const FOnlineSessionSettings &) { SessionChanged(Name); }));
        LobbyClosed = Service->AddOnDestroySessionCompleteDelegate_Handle(FOnDestroySessionCompleteDelegate::CreateWeakLambda(
            this, [this](FName Name, bool) { SessionChanged(Name); }));
    }
    RebuildRoster();
    const auto *Settings = UMythicUserSettings::Get();
    if (Unfold && (!Settings || !Settings->GetReducedInterfaceMotion())) PlayAnimation(Unfold);
    RequestRefreshFocus();
}

void UMythicPartyScreen::NativeOnDeactivated() {
    if (Game.IsValid()) Game->OnRosterChanged.RemoveAll(this);
    if (auto *Local = GetOwningPlayerState<AMythicPlayerState>()) Local->OnSessionAdminChangedNative.RemoveAll(this);
    ReleaseSubscriptions();
    if (const auto Service = Online::GetSessionInterface(GetWorld())) {
        Service->ClearOnSessionSettingsUpdatedDelegate_Handle(LobbyChanged);
        Service->ClearOnDestroySessionCompleteDelegate_Handle(LobbyClosed);
    }
    LobbyChanged.Reset();
    LobbyClosed.Reset();
    ClearUpdate();
    bShowCode = false;
    SessionCode.Reset();
    ResultText->SetText(FText());
    Roster->ClearListItems();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    Super::NativeOnDeactivated();
}

void UMythicPartyScreen::ReleaseSubscriptions() {
    for (const auto &Listener : Listeners) {
        if (Listener.IsValid()) UMythicTagComponent::OnAny(*Listener.Get()).RemoveAll(this);
    }
    Listeners.Reset();
}

void UMythicPartyScreen::HandleCondition(FGameplayTag Tag, int32 Count) {
    if (Tag == TAG_Status_Sleeping || Tag == GAS_STATE_DOWNED || Tag == GAS_STATE_DEAD) RebuildRoster();
}

void UMythicPartyScreen::RebuildRoster() {
    if (!Game.IsValid() || bRefreshing) return;
    TGuardValue<bool> Updating(bRefreshing, true);
    const auto *Local = GetOwningPlayerState<AMythicPlayerState>();
    auto *Chosen = Roster->GetSelectedItem();
    const int32 Previous = Roster->GetIndexForItem(Chosen);
    const bool bAtList = Roster->HasUserFocus(GetOwningPlayer()) || Roster->HasUserFocusedDescendants(GetOwningPlayer());
    TMap<FString, UMythicJourneyVM *> BySeat;
    for (auto *Object : Roster->GetListItems()) {
        auto *Entry = CastChecked<UMythicJourneyVM>(Object);
        BySeat.Add(Entry->Id, Entry);
    }

    ReleaseSubscriptions();
    TArray<UObject *> Items;
    UMythicJourneyVM *Self = nullptr;
    for (const auto &Player : Game->GetRoster()) {
        const auto &Seat = Player->GetPartySeat();
        const FString Key = LexToString(Seat.Number);
        auto *Entry = BySeat.FindRef(Key);
        if (!Entry) {
            Entry = NewObject<UMythicJourneyVM>(this);
            Entry->Id = Key;
        }
        const bool bSelf = Player.Get() == Local;
        if (bSelf) Self = Entry;
        Entry->Name = Player->GetRosterName();
        Entry->Record = Seat.bHost ? EMythicJourneyRecord::Host
            : Seat.bSetsRules ? EMythicJourneyRecord::Server
            : bSelf ? EMythicJourneyRecord::Local : EMythicJourneyRecord::Friend;
        Entry->SetDetail(PartyDetail(*Player, bSelf));
        Items.Add(Entry);
        if (auto *Row = Cast<UMythicJourneyRow>(Roster->GetEntryWidgetFromItem(Entry))) Row->ShowRecord(*Entry);
        if (auto *Combat = Player->GetCombatComponent()) {
            UMythicTagComponent::OnAny(*Combat).AddUObject(this, &ThisClass::HandleCondition);
            Listeners.Add(Combat);
        }
    }

    const bool bCanBrowse = Items.Num() > 1;
    Roster->SetSelectionMode(bCanBrowse ? ESelectionMode::Single : ESelectionMode::None);
    Roster->SetVisibility(bCanBrowse ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
    if (Items != Roster->GetListItems()) {
        Roster->SetListItems(Items);
        if (bCanBrowse) {
            const int32 Same = Items.IndexOfByKey(Chosen);
            const int32 Near = Previous != INDEX_NONE ? Previous : Items.IndexOfByKey(Self);
            const int32 Index = Same != INDEX_NONE ? Same : FMath::Clamp(Near, 0, Items.Num() - 1);
            auto *Selected = Items[Index];
            Roster->SetSelectedItem(Selected);
            Roster->RequestScrollItemIntoView(Selected);
        }
        if (bAtList) {
            Focus = bCanBrowse ? Roster.Get() : nullptr;
            RequestRefreshFocus();
        }
    }
    RefreshSession();
}

void UMythicPartyScreen::NativeOnFocusChanging(const FWeakWidgetPath &Previous, const FWidgetPath &Next, const FFocusEvent &Event) {
    Super::NativeOnFocusChanging(Previous, Next, Event);
    if (!IsActivated()) return;
    const auto *Local = GetOwningLocalPlayer();
    const auto User = Local ? Local->GetSlateUser() : nullptr;
    if (!User || static_cast<uint32>(User->GetUserIndex()) != Event.GetUser()) return;

    // Returning to the selected person fires no selection event.
    UWidget *Targets[] = {Roster, InviteBtn, ShowCodeBtn, CopyCodeBtn, ReturnBtn, AccessChoice};
    for (auto *Target : Targets) {
        if (Next.ContainsWidget(Target->GetCachedWidget().Get())) {
            Focus = Target;
            UpdateChooseHint();
            break;
        }
    }
}

void UMythicPartyScreen::UpdateChooseHint() {
    const bool bCanChoose = Focus.IsValid() && Focus.Get() != Roster && Focus.Get() != ReturnBtn;
    UMythicUIManagerSubsystem::Transition(ChooseHint, bCanChoose ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicPartyScreen::SessionChanged(FName SessionName) {
    if (SessionName != NAME_GameSession || !IsActivated()) return;
    bShowCode = false;
    ResultText->SetText(FText::GetEmpty());
    ResultText->SetVisibility(ESlateVisibility::Collapsed);
    RefreshSession();
    RequestRefreshFocus();
}

UWidget *UMythicPartyScreen::NativeGetDesiredFocusTarget() const {
    const bool bCanChange = AccessControls->IsVisible() && AccessControls->GetIsEnabled();
    if (auto *Last = Focus.Get(); Last && Last->IsVisible() && Last->GetIsEnabled()) {
        if (Last == Roster && Roster->GetNumItems() > 1) return Last;
        if (Last == AccessChoice && bCanChange) return Last;
        if (Last != Roster && Last != AccessChoice) return Last;
    }
    if (InviteBtn->IsVisible() && InviteBtn->GetIsEnabled()) return InviteBtn;
    if (bCanChange) return AccessChoice;
    if (ShowCodeBtn->IsVisible() && ShowCodeBtn->GetIsEnabled()) return ShowCodeBtn;
    if (Roster->GetNumItems() > 1) return Roster;
    return ReturnBtn;
}

void UMythicPartyScreen::RefreshSession() {
    const auto Service = Online::GetSessionInterface(GetWorld());
    const auto *Lobby = Service ? Service->GetNamedSession(NAME_GameSession) : nullptr;
    const auto *Player = GetOwningPlayerState<AMythicPlayerState>();
    const bool bActive = ActiveSession(Lobby);
    const bool bHosting = bActive && Lobby->bHosting && GetWorld()->GetNetMode() == NM_ListenServer;
    const bool bLocal = bActive && Lobby->SessionSettings.bIsLANMatch;
    const bool bAdmin = bHosting && !bLocal && Player && Player->IsSessionAdmin();
    const bool bInvite = !Update.IsValid() && AcceptsInvites(Lobby) && Online::GetExternalUIInterface(GetWorld()).IsValid();
    const bool bCode = bActive && !bLocal && !Update.IsValid() && Lobby->SessionSettings.bAllowJoinInProgress
        && UCommonSessionSubsystem::GetVisibility(Lobby->SessionSettings) == ECommonSessionVisibility::Public;
    const bool bWasVisible = bShowCode;
    SessionCode = bCode ? Lobby->GetSessionIdStr() : FString();
    bShowCode &= !SessionCode.IsEmpty();

    AccessControls->SetVisibility(bAdmin ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    AccessControls->SetIsEnabled(!Update.IsValid());
    if (bAdmin && !Update.IsValid()) {
        const auto AccessPolicy = UCommonSessionSubsystem::GetVisibility(Lobby->SessionSettings);
        AccessChoice->SetSelectedItem(static_cast<int32>(AccessPolicy));
        AccessChoice->ShowAccess(AccessPolicy == ECommonSessionVisibility::Invitation ? EMythicHostAccess::Invitation
            : AccessPolicy == ECommonSessionVisibility::Friends ? EMythicHostAccess::Friends : EMythicHostAccess::Public);
    }
    PartyNote->SetText(bLocal ? LOCTEXT("LocalNetwork", "Local network")
        : bAdmin ? LOCTEXT("Access", "Who can join?")
        : bActive ? LOCTEXT("InSession", "Online")
        : GetWorld()->GetNetMode() != NM_Standalone ? LOCTEXT("Direct", "Connected directly")
        : UCommonSessionSubsystem::UsesLocalNetwork(GetWorld()) ? LOCTEXT("Alone", "Private game")
        : LOCTEXT("Private", "Private game. Choose Host at the title screen to invite friends."));
    const bool bShowAccess = bAdmin || bLocal;
    AccessNote->SetVisibility(bShowAccess ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bLocal) {
        AccessNote->SetText(bHosting ? LOCTEXT("LocalHost", "Anyone on this network can join. Leaving closes the game.")
            : LOCTEXT("LocalGuest", "The game closes when the host leaves."));
    } else if (bAdmin) {
        AccessNote->SetText(Update.IsValid() ? LOCTEXT("Updating", "Updating access…")
                                             : LOCTEXT("Closes", "When you leave, this world closes."));
    }
    FMythicUIStyle::SetCommand(InviteBtn, bInvite ? LOCTEXT("InviteFriend", "Invite a friend") : FText());
    FMythicUIStyle::SetCommand(ShowCodeBtn, SessionCode.IsEmpty() ? FText()
        : bShowCode ? LOCTEXT("HideCode", "Hide join code") : LOCTEXT("RevealCode", "Show join code"));
    FMythicUIStyle::SetCommand(CopyCodeBtn, bShowCode ? LOCTEXT("CopyCode", "Copy code") : FText());
    UpdateChooseHint();
    if (bShowCode) {
        ResultText->SetText(FText::FromString(SessionCode));
        ResultText->SetVisibility(ESlateVisibility::HitTestInvisible);
    } else if (bWasVisible) {
        ResultText->SetText(FText::GetEmpty());
        ResultText->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicPartyScreen::Result(const FText &Text, bool bSuccess) {
    ResultText->SetText(Text);
    ResultText->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    UMythicInterfaceAudioSubsystem::Respond(this, bSuccess ? EMythicInterfaceSound::Receipt : EMythicInterfaceSound::Denied);
}

void UMythicPartyScreen::Invite() {
    const auto Overlay = Online::GetExternalUIInterface(GetWorld());
    const auto Service = Online::GetSessionInterface(GetWorld());
    const auto *Lobby = Service ? Service->GetNamedSession(NAME_GameSession) : nullptr;
    if (Overlay && !Update.IsValid() && AcceptsInvites(Lobby)
        && Overlay->ShowInviteUI(GetOwningLocalPlayer()->GetLocalPlayerIndex(), NAME_GameSession)) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    } else {
        bShowCode = false;
        RefreshSession();
        Result(LOCTEXT("NoOverlay", "Invitations are unavailable. Check your friends overlay."), false);
    }
}

void UMythicPartyScreen::ToggleCode() {
    bShowCode = !bShowCode;
    ResultText->SetText(FText::GetEmpty());
    ResultText->SetVisibility(ESlateVisibility::Collapsed);
    RefreshSession();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
}

void UMythicPartyScreen::CopyCode() {
    if (!bShowCode) return;
    const FString Shown = SessionCode;
    RefreshSession();
    if (!bShowCode || SessionCode != Shown) {
        SessionChanged(NAME_GameSession);
        return;
    }
    FPlatformApplicationMisc::ClipboardCopy(*SessionCode);
    bShowCode = false;
    RefreshSession();
    Result(LOCTEXT("Copied", "Join code copied"), true);
    Focus = ShowCodeBtn;
    RequestRefreshFocus();
}

void UMythicPartyScreen::ChangeAccess(int32 Value, bool) {
    const auto Service = Online::GetSessionInterface(GetWorld());
    const auto *Lobby = Service ? Service->GetNamedSession(NAME_GameSession) : nullptr;
    const auto *Player = GetOwningPlayerState<AMythicPlayerState>();
    if (!ActiveSession(Lobby) || Lobby->SessionSettings.bIsLANMatch || !Lobby->bHosting || !Player || !Player->IsSessionAdmin() || Update.IsValid()
        || GetWorld()->GetNetMode() != NM_ListenServer) {
        RefreshSession();
        return;
    }
    auto Settings = Lobby->SessionSettings;
    const auto AccessPolicy = static_cast<ECommonSessionVisibility>(Value);
    UCommonSessionSubsystem::SetVisibility(Settings, AccessPolicy);
    if (AccessPolicy == ECommonSessionVisibility::Friends) {
        if (const auto Directory = Online::GetFriendsInterface(GetWorld())) {
            Directory->ReadFriendsList(GetOwningLocalPlayer()->GetLocalPlayerIndex(), EFriendsLists::ToString(EFriendsLists::Default));
        }
    }
    bShowCode = false;
    ResultText->SetVisibility(ESlateVisibility::Collapsed);
    Update = Service->AddOnUpdateSessionCompleteDelegate_Handle(
        FOnUpdateSessionCompleteDelegate::CreateUObject(this, &ThisClass::AccessChanged));
    RefreshSession();
    GetWorld()->GetTimerManager().SetTimer(ResponseDeadline, FTimerDelegate::CreateWeakLambda(this,
        [this] { AccessChanged(NAME_GameSession, false); }), GetDefault<UMythicSessionSettings>()->ConnectionTimeoutSeconds, false);
    if (!Service->UpdateSession(NAME_GameSession, Settings, true) && Update.IsValid()) {
        AccessChanged(NAME_GameSession, false);
    }
}

void UMythicPartyScreen::ClearUpdate() {
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(ResponseDeadline);
    if (Update.IsValid()) {
        if (const auto Service = Online::GetSessionInterface(GetWorld())) {
            Service->ClearOnUpdateSessionCompleteDelegate_Handle(Update);
        }
        Update.Reset();
    }
}

void UMythicPartyScreen::AccessChanged(FName SessionName, bool bSuccess) {
    if (SessionName != NAME_GameSession || !Update.IsValid()) return;
    ClearUpdate();
    RefreshSession();
    Result(bSuccess ? LOCTEXT("Changed", "Access updated") : LOCTEXT("Denied", "Could not update access. Try again."), bSuccess);
    if (IsActivated()) RequestRefreshFocus();
}

#undef LOCTEXT_NAMESPACE
