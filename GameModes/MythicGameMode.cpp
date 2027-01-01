#include "MythicGameMode.h"
#include "CommonSessionSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Interfaces/OnlineFriendsInterface.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystemUtils.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicPlayerController.h"

#include "Mythic.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicSessionSettings.h"
#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"

namespace {
    FText CharacterLoginFailureReason(const EMythicCharacterLoadResult Result) {
        return Result == EMythicCharacterLoadResult::AlreadyInPlay
            ? NSLOCTEXT("MythicGameMode", "CharacterAlreadyInPlay", "Your character is already in play on this server.")
            : NSLOCTEXT("MythicGameMode", "CharacterLoadFailed", "Your character could not be loaded. The server log has the details.");
    }

    FText CharacterTakenOverReason() {
        return NSLOCTEXT("MythicGameMode", "CharacterSignedInElsewhere", "Your character was signed in from another connection.");
    }
}

void AMythicGameMode::RequestRespawn(AController *Controller) {
    auto *Player = Cast<APlayerController>(Controller);
    if (!HasAuthority() || !IsValid(Player) || Player->GetWorld() != GetWorld() || PendingPlacements.Contains(Player)) return;
    APawn *Corpse = Player->GetPawn();
    auto *State = Player->GetPlayerState<AMythicPlayerState>();
    const auto *Life = IsValid(Corpse) ? UMythicLifeComponent::FindHealthComponent(Corpse) : nullptr;
    if (!State || !Life || !Life->IsDead()) return;
    FPlayerPlacement Request;
    Request.Player = Player;
    Request.Corpse = Corpse;
    Request.Death = Corpse->GetActorLocation();
    if (auto *Escrow = State->GetHarvestRewardEscrow()) {
        const FVector Ground = Corpse->GetActorLocation() - FVector::UpVector * Corpse->GetSimpleCollisionHalfHeight();
        Escrow->ReserveDeathStake(FTransform(Ground), &Request.Stake);
    }
    SchedulePlacement(Request, GetDefault<UMythicCombatSettings>()->RespawnDelay);
}

void AMythicGameMode::SchedulePlacement(const FPlayerPlacement &Request, double Delay) {
    if (Delay <= 0.) {
        PlacePlayer(Request);
        return;
    }
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (ensure(Clock)) {
        PendingPlacements.Add(Request.Player.Get(), Clock->ScheduleAt(Clock->GetWorldTime() + Delay,
            FSimpleDelegate::CreateUObject(this, &ThisClass::PlacePlayer, Request)));
    }
}

void AMythicGameMode::CancelPlacement(AController *Controller) {
    uint64 Handle;
    if (PendingPlacements.RemoveAndCopyValue(Controller, Handle)) {
        if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
            Clock->Cancel(Handle);
        }
    }
}

float AMythicGameMode::GetAutosaveTimeRemaining() const {
    const auto *Saves = GetSaveSubsystem();
    return Saves ? Saves->GetAutosaveTimeRemaining() : -1.0f;
}

void AMythicGameMode::PlacePlayer(FPlayerPlacement Request) {
    auto *Player = Request.Player.Get();
    PendingPlacements.Remove(Request.Player);
    auto *State = Player ? Player->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (!HasAuthority() || !State || MustSpectate(Player) || !State->GetPersistentEntityId().IsValid()
        || (Player->GetPawn() && Player->GetPawn() != Request.Corpse.Get())) return;

    FMythicPlayerSite Site;
    const bool bFound = MythicPlacement::FindPlayerSite(*Player, GetDefaultPawnClassForController(Player),
        Request.Death, Request.Attempt, Site);
    // Keep the corpse possessed if the site becomes occupied between the query and the spawn.
    APawn *NewPawn = bFound ? SpawnDefaultPawnAtTransform(Player, Site.Transform) : nullptr;
    if (IsValid(NewPawn)) {
        if (Player->GetPawn()) Player->UnPossess();
        Player->SetPawn(NewPawn);
        FinishRestartPlayer(Player, Site.Transform.Rotator());
        if (Player->GetPawn() == NewPawn) {
            if (auto *Character = Cast<AMythicCharacter>(NewPawn)) Character->SetArrivalBounds(Site, Request.Corpse.Get());
            else if (auto *Previous = Request.Corpse.Get()) Previous->Destroy();
            if (Site.Recovery && Request.Stake.IsValid()) {
                if (auto *Escrow = State->GetHarvestRewardEscrow()) {
                    Escrow->MoveDeathStake(Request.Stake, *Site.Recovery);
                }
            }
            State->FinishArrival();
            UE_LOG(Myth, Log, TEXT("Placement %s for %s at %s, anchor distance %.1f cm, attempt %u"),
                Request.Death ? TEXT("rise") : Site.MaxDistanceSq > 0. ? TEXT("join") : TEXT("arrival"),
                *GetNameSafe(Player), *Site.Transform.GetLocation().ToCompactString(),
                Site.MaxDistanceSq > 0. ? FVector::Dist2D(Site.Origin, NewPawn->GetActorLocation()) : 0., Request.Attempt + 1);
            return;
        }
        if (auto *Previous = Request.Corpse.Get()) Previous->Destroy();
    }

    if (Request.Attempt == 0) {
        UE_LOG(Myth, Log, TEXT("Placement for %s waiting for a reachable site"), *GetNameSafe(Player));
    }
    ++Request.Attempt;
    SchedulePlacement(Request, UMythicIdentitySettings::Get().ArrivalRetrySeconds);
}

void AMythicGameMode::Logout(AController *Exiting) {
    if (Exiting && Exiting->PlayerState && !Exiting->IsLocalController()) {
        if (auto *Sessions = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>()) {
            Sessions->ReleaseGuest(Exiting->PlayerState->GetUniqueId());
        }
    }
    WaitingForWorld.RemoveSwap(Exiting);
    if (HasAuthority() && GetWorld()) if (auto* Parties=GetWorld()->GetSubsystem<UMythicPartySubsystem>())
        Parties->UnregisterController(Cast<AMythicPlayerController>(Exiting));
    ConsumeGuestChallenge(Exiting);
    FPendingVisitor Pending;
    TakeFirstVisit(Exiting, Pending);
    CancelPlacement(Exiting);

    Super::Logout(Exiting);
}

void AMythicGameMode::PutAwayCharacter(const APlayerController &Leaving) {
    auto *State = Leaving.GetPlayerState<AMythicPlayerState>();
    if (!HasAuthority() || !State) return;
    if (auto *Skills = State->GetSkillComponent()) Skills->CancelWindows();
    auto *Saves = GetSaveSubsystem();
    if (!Saves) return;
    // A player whose load failed has nothing of its own to save. One whose character a newer login took
    // writes it here a last time, and that login loads it once this write lands.
    const FString Slot = Saves->ResolveCharacterSlotForPlayer(State);
    if (Saves->IsCharacterLoadedBy(Slot, State)) Saves->SaveCharacter(State, Slot);
    Saves->ReleaseCharacter(Slot, State);
}

void AMythicGameMode::SendPlayersHome(const EMythicWorldLeave Outcome) {
    UWorld *World = GetWorld();
    UNetDriver *Driver = World->GetNetDriver();
    // A server travel has already told its players where to go.
    if (!Driver || Driver->ClientConnections.IsEmpty() || !World->NextURL.IsEmpty()) return;

    const FText Closed = GetNetMode() == NM_ListenServer
        ? NSLOCTEXT("MythicGameMode", "HostLeft", "The host closed this world.")
        : NSLOCTEXT("MythicGameMode", "ServerClosed", "The server shut down.");
    FText Reason = Closed;
    if (Outcome != EMythicWorldLeave::NothingToSave) {
        const FText Progress = Outcome == EMythicWorldLeave::Failed
            ? NSLOCTEXT("MythicGameMode", "ClosedUnsaved", "It could not be saved. You return to its last save when you come back.")
            : NSLOCTEXT("MythicGameMode", "ClosedSaved", "Your progress here is saved.");
        Reason = FText::Format(NSLOCTEXT("MythicGameMode", "ClosedReason", "{0} {1}"), Closed, Progress);
    }
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        APlayerController *Player = It->Get();
        if (!Player || Player->IsLocalController()) continue;
        if (auto *Guest = Cast<AMythicPlayerController>(Player)) Guest->ClientWorldClosed(Reason);
        else Player->ClientReturnToMainMenuWithTextReason(Reason);
    }
    if (!World->bIsTearingDown) return;
    // The connections close before the driver would next send anything. Its send is complete only after the second call.
    Driver->TickFlush(World->GetDeltaSeconds());
    Driver->PostTickFlush();
}

bool AMythicGameMode::ResolveSessionAdmin(bool bLocalController, ENetMode NetMode, const FString &NetId,
                                          TConstArrayView<FString> AdminIds, bool bListenHostIsAdmin) {
    switch (NetMode) {
        case NM_Standalone:
            return bLocalController;
        case NM_ListenServer:
            return bLocalController && bListenHostIsAdmin;
        case NM_DedicatedServer:
            return !NetId.IsEmpty() && AdminIds.Contains(NetId);
        default:
            return false;
    }
}

void AMythicGameMode::StampSessionAdmin(AController *Controller) {
    if (!HasAuthority() || !Controller) {
        return;
    }
    AMythicPlayerState *PS = Controller->GetPlayerState<AMythicPlayerState>();
    if (!PS) {
        return;
    }
    FString NetId;
    const FUniqueNetIdRepl &UniqueId = PS->GetUniqueId();
    if (UniqueId.IsValid()) {
        NetId = UniqueId.ToString();
    }
    PS->AuthoritySetSessionAdmin(ResolveSessionAdmin(Controller->IsLocalController(), GetNetMode(), NetId, AdminNetIds,
                                                     GetDefault<UMythicSessionSettings>()->bListenHostIsAdmin));
}

void AMythicGameMode::StartPlay() {
    if (const auto *Save = GetWorld()->GetSubsystem<UMythicWorldSaveSubsystem>(); Save && !Save->IsReady()) {
        bStartPlayDeferred = Save->IsWaiting();
        return;
    }
    Super::StartPlay();
}

void AMythicGameMode::WorldRestoreFinished(bool bSuccess) {
    auto Waiting = MoveTemp(WaitingForWorld);
    for (const auto &Weak : Waiting) {
        auto *Controller = Weak.Get();
        if (!Controller || Controller->GetWorld() != GetWorld() || !Controller->PlayerState) continue;
        if (bSuccess) OnPostLogin(Controller);
        else FailCharacterLogin(Cast<APlayerController>(Controller), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
    }
    if (bStartPlayDeferred && bSuccess && !GetWorld()->bIsTearingDown) {
        bStartPlayDeferred = false;
        Super::StartPlay();
    }
}

void AMythicGameMode::OnPostLogin(AController *NewPlayer) {
    const bool bInMenu = !UMythicAuthorityWorldSubsystem::IsPlayMap(*GetWorld());
    if (bInMenu || !HasAuthority() || !NewPlayer || !NewPlayer->PlayerState) {
        Super::OnPostLogin(NewPlayer);
        return;
    }
    if (const auto *Save = GetWorld()->GetSubsystem<UMythicWorldSaveSubsystem>(); Save && !Save->IsReady()) {
        if (Save->IsWaiting()) WaitingForWorld.AddUnique(NewPlayer);
        else FailCharacterLogin(Cast<APlayerController>(NewPlayer), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
        return;
    }
    UMythicSaveGameSubsystem *SaveSys = GetSaveSubsystem();
    const FString Slot = SaveSys ? SaveSys->ResolveCharacterSlotForPlayer(NewPlayer->PlayerState) : FString();
    if (!Slot.IsEmpty()) {
        LoadLoginCharacter(NewPlayer, Slot);
        return;
    }

    AMythicPlayerController *Player = Cast<AMythicPlayerController>(NewPlayer);
    UNetConnection *Connection = Player ? Player->GetNetConnection() : nullptr;
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    const FGuid Nonce = FMythicGuestProof::Challenge();
    if (!SaveSys || !Connection || !Clock || !Nonce.IsValid()
        || UMythicSaveGameSubsystem::HasAccount(NewPlayer->PlayerState->GetUniqueId())) {
        FailCharacterLogin(Player, CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
        return;
    }
    if (!GuestChallenges.Contains(Player)) {
        const TWeakObjectPtr<AController> Pending(Player);
        const uint64 Deadline = Clock->ScheduleAt(Clock->GetWorldTime() + Connection->GetTimeoutValue(),
            FSimpleDelegate::CreateUObject(this, &ThisClass::ExpireGuestLogin, Pending));
        GuestChallenges.Add(Pending, FGuestChallenge{Nonce, Deadline});
        Player->ClientProveGuest(Nonce);
    }
}

void AMythicGameMode::ExpireGuestLogin(TWeakObjectPtr<AController> Player) {
    if (GuestChallenges.Remove(Player)) {
        FailCharacterLogin(Cast<APlayerController>(Player.Get()), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
    }
}

FGuid AMythicGameMode::ConsumeGuestChallenge(AController *Player) {
    FGuestChallenge Pending;
    if (!GuestChallenges.RemoveAndCopyValue(Player, Pending)) {
        return {};
    }
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->Cancel(Pending.Deadline);
    }
    return Pending.Nonce;
}

void AMythicGameMode::FinishGuestLogin(AMythicPlayerController *Player, const FMythicGuestProof &Proof) {
    const FGuid Nonce = ConsumeGuestChallenge(Player);
    if (!Nonce.IsValid()) {
        return;
    }
    const FString Slot = UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(Proof.Verify(Nonce));
    if (Slot.IsEmpty() || !Player->PlayerState || UMythicSaveGameSubsystem::HasAccount(Player->PlayerState->GetUniqueId())) {
        FailCharacterLogin(Player, CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
        return;
    }
    LoadLoginCharacter(Player, Slot);
}

void AMythicGameMode::LoadLoginCharacter(AController *NewPlayer, const FString &Slot) {
    auto *Player = Cast<AMythicPlayerController>(NewPlayer);
    auto *Connection = Player ? Player->GetNetConnection() : nullptr;
    if (!Connection || UGameplayStatics::DoesSaveGameExist(Slot, 0)) {
        AdmitCharacter(NewPlayer, Slot);
        return;
    }

    if (FirstVisits.Contains(Player)) return;
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) {
        FailCharacterLogin(Player, CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
        return;
    }
    const TWeakObjectPtr<AController> WeakPlayer(Player);
    const uint64 Deadline = Clock->ScheduleAt(Clock->GetWorldTime() + Connection->GetTimeoutValue(),
        FSimpleDelegate::CreateUObject(this, &ThisClass::ExpireFirstVisit, WeakPlayer));
    FirstVisits.Add(WeakPlayer, FPendingVisitor{Slot, Player->GetPlayerState<APlayerState>(), Deadline});
    Player->ClientRequestFirstVisit();
}

bool AMythicGameMode::TakeFirstVisit(AController *Player, FPendingVisitor &Pending) {
    if (!FirstVisits.RemoveAndCopyValue(Player, Pending)) return false;
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) Clock->Cancel(Pending.Deadline);
    return true;
}

void AMythicGameMode::ExpireFirstVisit(TWeakObjectPtr<AController> Player) {
    if (FirstVisits.Remove(Player)) {
        FailCharacterLogin(Cast<APlayerController>(Player.Get()), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
    }
}

void AMythicGameMode::FinishFirstVisit(AMythicPlayerController *Player, const FMythicFirstVisit *Visit) {
    FPendingVisitor Pending;
    if (!TakeFirstVisit(Player, Pending)) return;
    auto *Saves = GetSaveSubsystem();
    if (!Saves || !Pending.State.IsValid() || Pending.State.Get() != Player->PlayerState) {
        FailCharacterLogin(Player, CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
        return;
    }
    // Another login can have created the character while the answer was travelling.
    if (Visit && !UGameplayStatics::DoesSaveGameExist(Pending.Slot, 0)) {
        FText Error;
        if (!Saves->CreateVisitor(Pending.Slot, *Visit, Error)) {
            FailCharacterLogin(Player, Error.IsEmpty() ? CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed) : Error);
            return;
        }
    }
    AdmitCharacter(Player, Pending.Slot);
}

void AMythicGameMode::AdmitCharacter(AController *NewPlayer, const FString &Slot) {
    StampSessionAdmin(NewPlayer);
    if (auto *Parties = GetWorld()->GetSubsystem<UMythicPartySubsystem>()) {
        Parties->RegisterController(Cast<AMythicPlayerController>(NewPlayer));
    }
    if (UMythicSaveGameSubsystem *SaveSys = GetSaveSubsystem()) {
        // Newest login wins, so a connection that dropped without the server noticing cannot lock its account out
        // until it times out. The earlier connection keeps the character until it leaves and is saved, and the load
        // below waits for that write. It is removed now rather than next tick, so it plays on as briefly as possible.
        if (const AMythicPlayerState *Earlier = SaveSys->TakeCharacterFromEarlierLogin(Slot, NewPlayer->PlayerState)) {
            APlayerController *EarlierController = Earlier->GetPlayerController();
            UE_LOG(MythSaveLoad, Log, TEXT("MythicGameMode: %s signed in again; removing its earlier connection %s"),
                   *Slot, *GetNameSafe(EarlierController));
            if (!RemovePlayer(EarlierController, CharacterTakenOverReason())) {
                SaveSys->ReleaseCharacter(Slot, NewPlayer->PlayerState);
                FailCharacterLogin(Cast<APlayerController>(NewPlayer),
                                   CharacterLoginFailureReason(EMythicCharacterLoadResult::AlreadyInPlay));
                return;
            }
        }
        if (!UGameplayStatics::DoesSaveGameExist(Slot, 0)
            && SaveSys->CreateNewCharacter(FString(), FString(), false, Slot).IsEmpty()) {
            FailCharacterLogin(Cast<APlayerController>(NewPlayer), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
            return;
        }

        SaveSys->RequestCharacterLoad(NewPlayer->PlayerState, Slot, FMythicCharacterLoadComplete::CreateWeakLambda(
            this, [this, Player = TWeakObjectPtr<APlayerController>(Cast<APlayerController>(NewPlayer)),
                   State = TWeakObjectPtr<APlayerState>(NewPlayer->PlayerState)](
                      const EMythicCharacterLoadResult Result) {
                if (!Player.IsValid() || !State.IsValid() || Player->PlayerState != State.Get()) return;
                if (Result != EMythicCharacterLoadResult::Loaded) {
                    FailCharacterLogin(Player.Get(), CharacterLoginFailureReason(Result));
                    return;
                }
                // Identity arrives during deserialization. Possession must wait for inventory, grants and condition too.
                if (auto *Game = GetGameState<AMythicGameState>()) Game->AdmitPlayer(*Player.Get());
                Super::OnPostLogin(Player.Get());
                if (!Player.IsValid() || !State.IsValid() || Player->PlayerState != State.Get() || State->IsOnlyASpectator()) return;
                if (!Player->GetPawn()) Super::HandleStartingNewPlayer_Implementation(Player.Get());
            }));
    } else {
        FailCharacterLogin(Cast<APlayerController>(NewPlayer), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
    }
}

void AMythicGameMode::RestartPlayer(AController *NewPlayer) {
    if (const auto *Save = GetWorld()->GetSubsystem<UMythicWorldSaveSubsystem>(); Save && !Save->IsReady()) return;
    APlayerController *Player = Cast<APlayerController>(NewPlayer);
    if (!Player) {
        Super::RestartPlayer(NewPlayer);
        return;
    }
    const auto *State = Player->GetPlayerState<AMythicPlayerState>();
    if (!State || State->GetPersistentCharacterId().IsEmpty() || Player->GetPawn() || PendingPlacements.Contains(Player)) return;
    FPlayerPlacement Request;
    Request.Player = Player;
    PlacePlayer(Request);
}

void AMythicGameMode::PreLogin(const FString &Options, const FString &Address, const FUniqueNetIdRepl &UniqueId,
                               FString &ErrorMessage) {
    Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
    if (ErrorMessage.IsEmpty() && GetNetMode() == NM_ListenServer) {
        const auto Service = Online::GetSessionInterface(GetWorld());
        const auto *Lobby = Service ? Service->GetNamedSession(NAME_GameSession) : nullptr;
        if (Lobby && Lobby->bHosting && !Lobby->SessionSettings.bIsLANMatch) {
            const auto &Policy = Lobby->SessionSettings;
            const auto Access = UCommonSessionSubsystem::GetVisibility(Policy);
            const auto User = UniqueId.GetUniqueNetId();
            const bool bMember = User && (Policy.MemberSettings.Contains(User.ToSharedRef())
                || Service->IsPlayerInSession(NAME_GameSession, *User));
            bool bAllowed = User && Policy.bAllowJoinInProgress;
            if (Access == ECommonSessionVisibility::Friends) {
                const auto Directory = Online::GetFriendsInterface(GetWorld());
                const auto *Host = GetGameInstance()->GetFirstGamePlayer();
                bAllowed = bAllowed && Directory && Host && Directory->IsFriend(Host->GetLocalPlayerIndex(),
                    *User, EFriendsLists::ToString(EFriendsLists::Default));
            }
            if (Access != ECommonSessionVisibility::Public) bAllowed &= bMember;
            if (!bAllowed) {
                ErrorMessage = NSLOCTEXT("MythicGameMode", "ClosedParty", "This game is private. Check access with the host.").ToString();
            }
        }
    }
#if UE_BUILD_SHIPPING
    if (ErrorMessage.IsEmpty() && GetNetMode() == NM_DedicatedServer && !UMythicSaveGameSubsystem::HasAccount(UniqueId)) {
        ErrorMessage = NSLOCTEXT("MythicGameMode", "AccountRequired", "This server requires a signed-in account.").ToString();
    }
#endif
}

void AMythicGameMode::FailCharacterLogin(APlayerController *Player, const FText &Reason) {
    if (!Player) {
        return;
    }
    UE_LOG(MythSaveLoad, Error, TEXT("MythicGameMode: login refused for %s. %s"), *GetNameSafe(Player), *Reason.ToString());
    if (APlayerState *State = Player->PlayerState) {
        State->SetIsOnlyASpectator(true);
    }
    if (APawn *Pawn = Player->GetPawn()) {
        Player->UnPossess();
        Pawn->Destroy();
    }
    // A refusal can arrive inside PostLogin, and the engine still reads the new controller after it returns.
    GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(
        this, [this, WeakPlayer = TWeakObjectPtr<APlayerController>(Player), Reason]() {
            APlayerController *Controller = WeakPlayer.Get();
            if (!Controller) {
                return;
            }
            if (Controller->IsLocalController()) {
                if (AMythicPlayerController *Local = Cast<AMythicPlayerController>(Controller)) {
                    Local->ShowSessionNotice(NSLOCTEXT("MythicGameMode", "LoginFailed", "Unable to join"), Reason);
                }
            } else {
                RemovePlayer(Controller, Reason);
            }
        }));
}

bool AMythicGameMode::RemovePlayer(APlayerController *Player, const FText &Reason) {
    if (!Player || !GameSession || !Cast<UNetConnection>(Player->Player)) {
        return false;
    }
    Player->ClientReturnToMainMenuWithTextReason(Reason);
    return GameSession->KickPlayer(Player, Reason);
}

void AMythicGameMode::HandleSeamlessTravelPlayer(AController*& Controller) {
    Super::HandleSeamlessTravelPlayer(Controller);
    StampSessionAdmin(Controller);
    if (Controller) {
        if (auto *Game = GetGameState<AMythicGameState>()) Game->AdmitPlayer(*Controller);
    }
    if (HasAuthority() && GetWorld()) if (auto* Parties=GetWorld()->GetSubsystem<UMythicPartySubsystem>())
        Parties->RegisterController(Cast<AMythicPlayerController>(Controller));
}

void AMythicGameMode::BeginPlay() {
    Super::BeginPlay();

    if (!HasAuthority()) {
        return;
    }

    const auto *Settings = GetDefault<UMythicSessionSettings>();
    if (GetNetMode() == NM_ListenServer && GameSession) GameSession->MaxPlayers = Settings->CooperativeCapacity;
    AdminNetIds = Settings->DedicatedServerAdminNetIds;
    FString CommandLineIds;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicAdminNetIds="), CommandLineIds)) {
        TArray<FString> Parsed;
        CommandLineIds.ParseIntoArray(Parsed, TEXT(","), true);
        for (FString &Id : Parsed) {
            Id.TrimStartAndEndInline();
            if (!Id.IsEmpty()) {
                AdminNetIds.AddUnique(Id);
            }
        }
    }

    auto* Parties=GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    for (auto It=GetWorld()->GetPlayerControllerIterator();It;++It) {
        StampSessionAdmin(It->Get());
        if (Parties) Parties->RegisterController(Cast<AMythicPlayerController>(It->Get()));
    }
}

void AMythicGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        for (const auto &Pending : PendingPlacements) {
            Clock->Cancel(Pending.Value);
        }
        for (const auto &Pending : GuestChallenges) {
            Clock->Cancel(Pending.Value.Deadline);
        }
        for (const auto &Pending : FirstVisits) Clock->Cancel(Pending.Value.Deadline);
    }
    FirstVisits.Reset();
    GuestChallenges.Reset();
    PendingPlacements.Reset();
    WaitingForWorld.Reset();
    Super::EndPlay(EndPlayReason);
}

UMythicSaveGameSubsystem *AMythicGameMode::GetSaveSubsystem() const {
    UGameInstance *GI = GetGameInstance();
    return GI ? GI->GetSubsystem<UMythicSaveGameSubsystem>() : nullptr;
}
