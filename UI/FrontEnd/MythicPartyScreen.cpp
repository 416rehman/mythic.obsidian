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
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "World/Camping/MythicTags_Camping.h"

#define LOCTEXT_NAMESPACE "MythicParty"

namespace {
FText PartyDetail(const AMythicPlayerState &Player, bool bLocal, bool bHost) {
    const auto *Status = Player.GetCombatComponent();
    TArray<FText> Parts;
    if (bLocal) Parts.Add(LOCTEXT("Self", "You"));
    if (bHost) Parts.Add(LOCTEXT("Host", "Host"));
    if (UMythicTagComponent::Has(Status, GAS_STATE_DEAD)) Parts.Add(LOCTEXT("Dead", "Fallen"));
    else if (UMythicTagComponent::Has(Status, GAS_STATE_DOWNED)) Parts.Add(LOCTEXT("Down", "Downed"));
    else if (UMythicTagComponent::Has(Status, TAG_Status_Sleeping)) Parts.Add(LOCTEXT("Sleep", "Asleep"));
    return FText::Join(LOCTEXT("Separator", "  ·  "), Parts);
}
}

void UMythicPartyScreen::NativeOnInitialized() {
    Super::NativeOnInitialized();
    const auto &Input = ICommonInputModule::GetSettings();
    FMythicActionRim::Attach(*ChooseSymbol);
    ChooseSymbol->SetEnhancedInputAction(Input.GetEnhancedInputClickAction());
    ReturnBtn->SetActionBarPromptOnly(false);
    ReturnBtn->SetGlyphEnhancedAction(Input.GetEnhancedInputBackAction());
    ReturnBtn->SetLabelOverride(LOCTEXT("Back", "Back"));
    UCommonButtonBase *Actions[] = {InviteBtn, ShowCodeBtn, CopyCodeBtn, ReturnBtn, AccessChoice};
    for (auto *Button : Actions) {
        Button->OnFocusReceived().AddWeakLambda(this, [this, Button] { Focus = Button; });
    }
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
        if (!bRefreshing && Row) {
            Focus = Roster;
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
        }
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
    RebuildRoster();
    RefreshSession();
    const auto *Settings = UMythicUserSettings::Get();
    if (Unfold && (!Settings || !Settings->GetReducedInterfaceMotion())) PlayAnimation(Unfold);
    RequestRefreshFocus();
}

void UMythicPartyScreen::NativeOnDeactivated() {
    if (Game.IsValid()) Game->OnRosterChanged.RemoveAll(this);
    ReleaseSubscriptions();
    ClearUpdate();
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
    const auto *Chosen = Cast<UMythicJourneyVM>(Roster->GetSelectedItem());
    const FString Keep = Chosen ? Chosen->Id : FString();
    const auto *Local = GetOwningPlayerState<AMythicPlayerState>();
    const auto Platform = Online::GetSessionInterface(GetWorld());
    const auto *Lobby = Platform ? Platform->GetNamedSession(NAME_GameSession) : nullptr;
    Roster->ClearSelection();
    Roster->ClearListItems();
    ReleaseSubscriptions();
    UMythicJourneyVM *Selected = nullptr;
    for (APlayerState *State : Game->PlayerArray) {
        auto *Player = Cast<AMythicPlayerState>(State);
        if (!IsValid(Player) || Player->IsOnlyASpectator() || Player->IsInactive()) continue;
        auto *Entry = NewObject<UMythicJourneyVM>(this);
        Entry->Id = LexToString(Player->GetPlayerId());
        const FString Name = Player->GetPlayerName();
        Entry->Name = Name.IsEmpty() ? GetDefault<UMythicSessionSettings>()->UnnamedPlayerName : FText::FromString(Name);
        const bool bHost = Lobby && Lobby->OwningUserId.IsValid() && Player->GetUniqueId().IsValid()
            && *Lobby->OwningUserId == *Player->GetUniqueId();
        Entry->Record = bHost ? EMythicJourneyRecord::Host
            : Player == Local ? EMythicJourneyRecord::Local : EMythicJourneyRecord::Friend;
        Entry->Detail = PartyDetail(*Player, Player == Local, bHost);
        Roster->AddItem(Entry);
        if (!Selected || Entry->Id == Keep) Selected = Entry;
        if (auto *Combat = Player->GetCombatComponent()) {
            UMythicTagComponent::OnAny(*Combat).AddUObject(this, &ThisClass::HandleCondition);
            Listeners.Add(Combat);
        }
    }
    const bool bCanBrowse = Roster->GetNumItems() > 1;
    Roster->SetSelectionMode(bCanBrowse ? ESelectionMode::Single : ESelectionMode::None);
    Roster->SetVisibility(bCanBrowse ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
    PartyListBounds->SetHeightOverride(FMath::Min(RosterHeight, MemberHeight * Roster->GetNumItems()));
    if (Selected && bCanBrowse) {
        Roster->SetSelectedItem(Selected);
        Roster->RequestScrollItemIntoView(Selected);
    }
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
    const bool bHosting = Lobby && Lobby->bHosting && GetWorld()->GetNetMode() == NM_ListenServer;
    const bool bAdmin = bHosting && Player && Player->IsSessionAdmin();
    const bool bActive = Lobby && Lobby->SessionInfo.IsValid();
    const bool bJoinable = bActive && Lobby->SessionSettings.bAllowJoinInProgress;
    const bool bInvite = bJoinable && Lobby->SessionSettings.bAllowInvites
        && Online::GetExternalUIInterface(GetWorld()).IsValid();
    const bool bCode = bJoinable && Lobby->SessionSettings.bShouldAdvertise;
    SessionCode = bCode ? Lobby->GetSessionIdStr() : FString();
    bShowCode &= !SessionCode.IsEmpty();

    AccessControls->SetVisibility(bAdmin ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    AccessControls->SetIsEnabled(!Update.IsValid());
    if (bAdmin) {
        const auto AccessPolicy = UCommonSessionSubsystem::GetVisibility(Lobby->SessionSettings);
        AccessChoice->SetSelectedItem(static_cast<int32>(AccessPolicy));
        AccessChoice->ShowAccess(AccessPolicy == ECommonSessionVisibility::Invitation ? EMythicHostAccess::Invitation
            : AccessPolicy == ECommonSessionVisibility::Friends ? EMythicHostAccess::Friends : EMythicHostAccess::Public);
    }
    PartyNote->SetText(bAdmin ? LOCTEXT("Access", "Who can join?") :
        bActive ? LOCTEXT("InSession", "Online") :
        GetWorld()->GetNetMode() == NM_Standalone ? LOCTEXT("Private", "Private game. Choose Host at the title screen to invite friends.")
                                                : LOCTEXT("Direct", "Connected directly"));
    AccessNote->SetVisibility(bAdmin ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bAdmin) {
        AccessNote->SetText(Update.IsValid() ? LOCTEXT("Updating", "Updating access…")
                                             : LOCTEXT("Closes", "When you leave, this world closes."));
    }
    FMythicUIStyle::SetCommand(InviteBtn, bInvite ? LOCTEXT("InviteFriend", "Invite a friend") : FText());
    FMythicUIStyle::SetCommand(ShowCodeBtn, SessionCode.IsEmpty() ? FText()
        : bShowCode ? LOCTEXT("HideCode", "Hide join code") : LOCTEXT("RevealCode", "Show join code"));
    FMythicUIStyle::SetCommand(CopyCodeBtn, bShowCode ? LOCTEXT("CopyCode", "Copy code") : FText());
    const bool bActions = bInvite || bAdmin || bShowCode || !SessionCode.IsEmpty();
    ChooseHint->SetVisibility(bActions ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (bShowCode) {
        ResultText->SetText(FText::FromString(SessionCode));
        ResultText->SetVisibility(ESlateVisibility::HitTestInvisible);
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
    if (Overlay && Lobby && Lobby->SessionSettings.bAllowInvites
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
    ResultText->SetVisibility(ESlateVisibility::Collapsed);
    RefreshSession();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
}

void UMythicPartyScreen::CopyCode() {
    if (!bShowCode || SessionCode.IsEmpty()) return;
    FPlatformApplicationMisc::ClipboardCopy(*SessionCode);
    Result(LOCTEXT("Copied", "Join code copied"), true);
}

void UMythicPartyScreen::ChangeAccess(int32 Value, bool) {
    const auto Service = Online::GetSessionInterface(GetWorld());
    const auto *Lobby = Service ? Service->GetNamedSession(NAME_GameSession) : nullptr;
    const auto *Player = GetOwningPlayerState<AMythicPlayerState>();
    if (!Lobby || !Lobby->bHosting || !Player || !Player->IsSessionAdmin() || Update.IsValid()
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
    AccessControls->SetIsEnabled(false);
    AccessNote->SetText(LOCTEXT("Updating", "Updating access…"));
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
