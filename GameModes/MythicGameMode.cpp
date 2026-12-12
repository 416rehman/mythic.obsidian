

#include "MythicGameMode.h"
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
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"
#include "AbilitySystemInterface.h"
#include "AbilitySystemComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "EngineUtils.h"
#include "Components/SkeletalMeshComponent.h"
#include "Itemization/Loot/MythicWorldItem.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "PhysicsEngine/PhysicalAnimationComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicSessionSettings.h"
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

void AMythicGameMode::RequestRespawn(AController *Controller, float Delay) {
    if (!Controller || !HasAuthority()) {
        return;
    }

    if (FTimerHandle *Existing = RespawnTimers.Find(Controller)) {
        GetWorldTimerManager().ClearTimer(*Existing);
        RespawnTimers.Remove(Controller);
    }

    if (Delay <= 0.0f) {
        HandleRespawnTimer(Controller);
        return;
    }

    FTimerHandle &Handle = RespawnTimers.Add(Controller);
    FTimerDelegate Del = FTimerDelegate::CreateUObject(this, &AMythicGameMode::HandleRespawnTimer, Controller);
    GetWorldTimerManager().SetTimer(Handle, Del, Delay, false);
}

float AMythicGameMode::GetAutosaveTimeRemaining() const {
    if (const UWorld *W = GetWorld()) {
        return W->GetTimerManager().GetTimerRemaining(AutosaveTimerHandle);
    }
    return -1.0f;
}

void AMythicGameMode::HandleRespawnTimer(AController *Controller) {
    RespawnTimers.Remove(Controller);

    if (!Controller || !HasAuthority()) {
        return;
    }

    APawn *OldPawn = Controller->GetPawn();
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
    if (FTimerHandle *Existing = RespawnTimers.Find(Exiting)) {
        GetWorldTimerManager().ClearTimer(*Existing);
        RespawnTimers.Remove(Exiting);
    }

    if (HasAuthority() && GetWorld() && Exiting) {
        for (TActorIterator<AMythicWorldItem> It(GetWorld()); It; ++It) {
            AMythicWorldItem *WorldItem = *It;
            if (WorldItem && WorldItem->GetTargetRecipient() == Exiting) {
                WorldItem->SetOwner(nullptr);
                WorldItem->bOnlyRelevantToOwner = false;
                WorldItem->SetTargetRecipient(nullptr);
                WorldItem->FlushNetDormancy();
            }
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

void AMythicGameMode::OnPostLogin(AController *NewPlayer) {
    if (!HasAuthority() || !NewPlayer || !NewPlayer->PlayerState) {
        Super::OnPostLogin(NewPlayer);
        return;
    }
    StampSessionAdmin(NewPlayer);
    // Register before starting the asynchronous load; persistent-key readiness reconciles at successful load completion.
    if (auto* Parties=GetWorld()->GetSubsystem<UMythicSessionPartySubsystem>())
        Parties->RegisterController(Cast<AMythicPlayerController>(NewPlayer));
    if (UMythicSaveGameSubsystem *SaveSys = GetSaveSubsystem()) {
        const FString Slot = SaveSys->ResolveCharacterSlotForPlayer(NewPlayer->PlayerState);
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
                if (Result != EMythicCharacterLoadResult::Loaded && Player.IsValid() && State.IsValid()
                    && Player->PlayerState == State.Get()) {
                    FailCharacterLogin(Player.Get(), CharacterLoginFailureReason(Result));
                }
            }));
    } else {
        FailCharacterLogin(Cast<APlayerController>(NewPlayer), CharacterLoginFailureReason(EMythicCharacterLoadResult::Failed));
    }
}

void AMythicGameMode::RestartPlayer(AController *NewPlayer) {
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
    // Guest characters are shared by every connection without an account, so a public server would hand one
    // stranger's character to the next.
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

    if (UMythicSaveGameSubsystem::TryResolveAuthorityWorldSlot(
            AuthorityWorldSaveSlot)) {
        GetWorldTimerManager().SetTimer(
            AutosaveTimerHandle, this,
            &AMythicGameMode::HandleAutosaveTimer,
            AutosaveIntervalSeconds, true);
    }
}

void AMythicGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    GetWorldTimerManager().ClearTimer(AutosaveTimerHandle);

    Super::EndPlay(EndPlayReason);
}

void AMythicGameMode::HandleAutosaveTimer() {
    if (!HasAuthority()) {
        return;
    }
    UMythicSaveGameSubsystem *SaveSys = GetSaveSubsystem();
    if (!SaveSys) {
        return;
    }

    if (AuthorityWorldSaveSlot.IsEmpty()) {
        return;
    }
    SaveSys->SaveWorld(AuthorityWorldSaveSlot);

    if (GameState) {
        for (APlayerState *PS : GameState->PlayerArray) {
            if (PS) {
                SaveSys->SaveCharacter(PS, SaveSys->ResolveCharacterSlotForPlayer(PS));
            }
        }
    }
}

UMythicSaveGameSubsystem *AMythicGameMode::GetSaveSubsystem() const {
    UGameInstance *GI = GetGameInstance();
    return GI ? GI->GetSubsystem<UMythicSaveGameSubsystem>() : nullptr;
}
