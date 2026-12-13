

#include "MythicGameMode.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "Player/MythicSessionPartySubsystem.h"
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
#include "AbilitySystemInterface.h"
#include "AbilitySystemComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "PhysicsEngine/PhysicalAnimationComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicSessionSettings.h"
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
    if (!IsValid(Controller) || !HasAuthority() || Controller->GetWorld() != GetWorld()) {
        return;
    }
    CancelRespawn(Controller);
    const TWeakObjectPtr<AController> Player(Controller);
    const TWeakObjectPtr<APawn> Corpse(Controller->GetPawn().Get());
    const double Delay = GetDefault<UMythicCombatSettings>()->RespawnDelay;
    if (Delay <= 0.) {
        HandleRespawn(Player, Corpse);
        return;
    }
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (ensure(Clock)) {
        PendingRespawns.Add(Player, Clock->ScheduleAt(Clock->GetWorldTime() + Delay,
            FSimpleDelegate::CreateUObject(this, &ThisClass::HandleRespawn, Player, Corpse)));
    }
}

void AMythicGameMode::CancelRespawn(AController *Controller) {
    uint64 Handle;
    if (PendingRespawns.RemoveAndCopyValue(Controller, Handle)) {
        if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
            Clock->Cancel(Handle);
        }
    }
}

float AMythicGameMode::GetAutosaveTimeRemaining() const {
    const auto *Saves = GetSaveSubsystem();
    return Saves ? Saves->GetAutosaveTimeRemaining() : -1.0f;
}

void AMythicGameMode::HandleRespawn(TWeakObjectPtr<AController> Player, TWeakObjectPtr<APawn> Corpse) {
    PendingRespawns.Remove(Player);
    AController *Controller = Player.Get();
    if (!Controller || !HasAuthority()) {
        return;
    }

    APawn *OldPawn = Controller->GetPawn();
    if (OldPawn && OldPawn != Corpse.Get()) {
        return;
    }
    if (OldPawn) {
        Controller->UnPossess();
    }

    RestartPlayer(Controller);

    APawn *NewPawn = Controller->GetPawn();
    if (NewPawn && NewPawn != OldPawn) {
        if (IsValid(OldPawn)) {
            OldPawn->Destroy();
        }
        return;
    }

    UE_LOG(Myth, Error, TEXT("MythicGameMode: respawn for %s produced no pawn (missing PlayerStart?); reviving old pawn."),
           *GetNameSafe(Controller));
    if (IsValid(OldPawn)) {
        if (Controller->GetPawn() != OldPawn) {
            Controller->Possess(OldPawn);
        }
        if (IAbilitySystemInterface *ASI = Cast<IAbilitySystemInterface>(OldPawn)) {
            if (UAbilitySystemComponent *ASC = ASI->GetAbilitySystemComponent()) {
                if (const UMythicAttributeSet_Life *Life = ASC->GetSet<UMythicAttributeSet_Life>()) {
                    const_cast<UMythicAttributeSet_Life *>(Life)->ResetForRespawn();
                }
            }
        }
    }
}

void AMythicGameMode::Logout(AController *Exiting) {
    WaitingForWorld.RemoveSwap(Exiting);
    if (HasAuthority() && GetWorld()) if (auto* Parties=GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>())
        Parties->UnregisterController(Cast<AMythicPlayerController>(Exiting));
    if (HasAuthority() && Exiting) {
        if (auto *PS = Exiting->GetPlayerState<AMythicPlayerState>()) {
            PS->OnPersistentEntityIdentityReady().RemoveAll(this);
            if (auto *ASC = Cast<UMythicAbilitySystemComponent>(PS->GetAbilitySystemComponent())) {
                ASC->CancelAbilityWindows();
            }
        }
    }
    ConsumeGuestChallenge(Exiting);
    CancelRespawn(Exiting);

    if (HasAuthority() && Exiting && GetGameInstance()) {
        if (auto *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld())) {
            Loot->UpdateRecipient(*Exiting, false);
        }
    }

    if (HasAuthority()) {
        if (APlayerController *PC = Cast<APlayerController>(Exiting)) {
            if (PC->PlayerState) {
                if (UMythicSaveGameSubsystem *SaveSys = GetSaveSubsystem()) {
                    // A player whose load failed has nothing of its own to save. One whose character a newer login took
                    // writes it here a last time, and that login loads it once this write lands.
                    const FString Slot = SaveSys->ResolveCharacterSlotForPlayer(PC->PlayerState);
                    if (SaveSys->IsCharacterLoadedBy(Slot, PC->PlayerState)) {
                        SaveSys->SaveCharacter(PC->PlayerState, Slot);
                    }
                    SaveSys->ReleaseCharacter(Slot, PC->PlayerState);
                }
            }
        }
    }

    Super::Logout(Exiting);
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
    if (!HasAuthority() || !NewPlayer || !NewPlayer->PlayerState) {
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
    if (!SaveSys || !Connection || !Clock || !Nonce.IsValid() || NewPlayer->PlayerState->GetUniqueId().IsValid()) {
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
    if (Slot.IsEmpty() || !Player->PlayerState || Player->PlayerState->GetUniqueId().IsValid()) {
        FailCharacterLogin(Player, CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
        return;
    }
    LoadLoginCharacter(Player, Slot);
}

void AMythicGameMode::LoadLoginCharacter(AController *NewPlayer, const FString &Slot) {
    StampSessionAdmin(NewPlayer);
    if (auto *Parties = GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>()) {
        Parties->RegisterController(Cast<AMythicPlayerController>(NewPlayer));
    }
    if (UMythicSaveGameSubsystem *SaveSys = GetSaveSubsystem()) {
        // Newest login wins, so a connection that dropped without the server noticing cannot lock its account out
        // until it times out. The earlier connection keeps the character until its Logout writes it, and the load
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
        if (!UGameplayStatics::DoesSaveGameExist(Slot, 0)) {
            SaveSys->CreateNewCharacter(FString(), FString(), false, Slot);
        }

        // The authored PostLogin event can possess a pawn before the engine calls RestartPlayer.
        AMythicPlayerState *State = NewPlayer->GetPlayerState<AMythicPlayerState>();
        if (State && !State->GetPersistentEntityId().IsValid()) {
            State->OnPersistentEntityIdentityReady().AddWeakLambda(this,
                [this, State, Player = TWeakObjectPtr<AController>(NewPlayer)](const FMythicEntityId &) {
                    State->OnPersistentEntityIdentityReady().RemoveAll(this);
                    AController *Controller = Player.Get();
                    if (!Controller || Controller->PlayerState != State || State->IsOnlyASpectator()) {
                        return;
                    }
                    Super::OnPostLogin(Controller);
                    APlayerController *PC = Cast<APlayerController>(Player.Get());
                    if (PC && PC->PlayerState == State && !PC->GetPawn()) {
                        Super::HandleStartingNewPlayer_Implementation(PC);
                    }
                });
        } else if (State) {
            Super::OnPostLogin(NewPlayer);
        }
        SaveSys->RequestCharacterLoad(NewPlayer->PlayerState, Slot, FMythicCharacterLoadComplete::CreateWeakLambda(
            this, [this, Player = TWeakObjectPtr<APlayerController>(Cast<APlayerController>(NewPlayer)),
                   State = TWeakObjectPtr<APlayerState>(NewPlayer->PlayerState)](
                      const EMythicCharacterLoadResult Result) {
                if (!Player.IsValid() || !State.IsValid() || Player->PlayerState != State.Get()) return;
                if (Result != EMythicCharacterLoadResult::Loaded) {
                    FailCharacterLogin(Player.Get(), CharacterLoginFailureReason(Result));
                } else if (auto *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld())) {
                    Loot->UpdateRecipient(*Player.Get(), true);
                }
            }));
    } else {
        FailCharacterLogin(Cast<APlayerController>(NewPlayer), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
    }
}

void AMythicGameMode::RestartPlayer(AController *NewPlayer) {
    if (const auto *Save = GetWorld()->GetSubsystem<UMythicWorldSaveSubsystem>(); Save && !Save->IsReady()) return;
    APlayerController *Player = Cast<APlayerController>(NewPlayer);
    AMythicPlayerState *State = Player ? Player->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (Player && (!State || State->IsOnlyASpectator() || !State->GetPersistentEntityId().IsValid())) {
        return;
    }
    Super::RestartPlayer(NewPlayer);
}

void AMythicGameMode::PreLogin(const FString &Options, const FString &Address, const FUniqueNetIdRepl &UniqueId,
                               FString &ErrorMessage) {
    Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
#if UE_BUILD_SHIPPING
    if (ErrorMessage.IsEmpty() && !UniqueId.IsValid() && GetNetMode() == NM_DedicatedServer) {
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
        if (AMythicPlayerState *MythicState = Cast<AMythicPlayerState>(State)) {
            MythicState->OnPersistentEntityIdentityReady().RemoveAll(this);
        }
    }
    // A later part of the restore, such as inventory, can fail after possession.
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
                    Local->ShowSessionFailure(NSLOCTEXT("MythicGameMode", "LoginFailed", "Unable to join"), Reason);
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
    if (HasAuthority() && GetWorld()) if (auto* Parties=GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>())
        Parties->RegisterController(Cast<AMythicPlayerController>(Controller));
}

void AMythicGameMode::BeginPlay() {
    Super::BeginPlay();

    if (!HasAuthority()) {
        return;
    }

    AdminNetIds = GetDefault<UMythicSessionSettings>()->DedicatedServerAdminNetIds;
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

    auto* Parties=GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>();
    for (auto It=GetWorld()->GetPlayerControllerIterator();It;++It) {
        StampSessionAdmin(It->Get());
        if (Parties) Parties->RegisterController(Cast<AMythicPlayerController>(It->Get()));
    }
}

void AMythicGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        for (const auto &Pending : PendingRespawns) {
            Clock->Cancel(Pending.Value);
        }
        for (const auto &Pending : GuestChallenges) {
            Clock->Cancel(Pending.Value.Deadline);
        }
    }
    GuestChallenges.Reset();
    PendingRespawns.Reset();
    WaitingForWorld.Reset();
    Super::EndPlay(EndPlayReason);
}

UMythicSaveGameSubsystem *AMythicGameMode::GetSaveSubsystem() const {
    UGameInstance *GI = GetGameInstance();
    return GI ? GI->GetSubsystem<UMythicSaveGameSubsystem>() : nullptr;
}
