#include "MythicSaveGameSubsystem.h"
#include "Mythic/Subsystem/SaveSystem/MythicSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "Async/Async.h"
#include "PlatformFeatures.h"
#include "SaveGameSystem.h"
#include "Serialization/MemoryWriter.h"

#include "Mythic/Mythic.h"
#include "Mythic/GameModes/GameState/MythicGameState.h"
#include "Mythic/Player/MythicPlayerState.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "Mythic/Itemization/Inventory/MythicInventoryComponent.h"
#include "Mythic/Player/Proficiency/ProficiencyComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "World/Digging/MythicDiggingSubsystem.h"
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "World/Harvesting/MythicHarvestReceiptLedgerComponent.h"
#include "World/Harvesting/MythicHarvestRewardEscrowComponent.h"
#include "World/Harvesting/MythicHarvestSettings.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Serialization/MemoryReader.h"
#include "Settings/MythicSessionSettings.h"

namespace {
    void ReadSlotAsync(const FString &Slot, FAsyncLoadGameFromSlotDelegate Complete) {
        ISaveGameSystem *System = IPlatformFeaturesModule::Get().GetSaveGameSystem();
        if (!System) {
            Complete.ExecuteIfBound(Slot, 0, nullptr);
            return;
        }
        System->LoadGameIfExistsAsync(false, *Slot, FPlatformMisc::GetPlatformUserForUserIndex(0),
            [Complete](const FString &Name, FPlatformUserId, bool bLoaded, const TArray<uint8> &Bytes) {
                check(IsInGameThread());
                if (Complete.IsBound()) Complete.ExecuteIfBound(Name, 0, bLoaded ? UMythicSaveGame::ReadFrame(Bytes) : nullptr);
            });
    }

    FString ManifestSlotName() {
        return UMythicSaveGameManifest::StaticClass()->GetName();
    }

    UMythicSaveGameManifest *ReadManifest() {
        if (UMythicSaveGameManifest *Saved = Cast<UMythicSaveGameManifest>(UGameplayStatics::LoadGameFromSlot(ManifestSlotName(), 0))) {
            return Saved;
        }
        return Cast<UMythicSaveGameManifest>(UGameplayStatics::CreateSaveGameObject(UMythicSaveGameManifest::StaticClass()));
    }

    const TCHAR *DescribeClaimRefusal(const FMythicCharacterSlotClaims::EClaimResult Result) {
        switch (Result) {
            case FMythicCharacterSlotClaims::EClaimResult::AlreadyLoading:
                return TEXT("a load of this character is already in flight");
            case FMythicCharacterSlotClaims::EClaimResult::HeldByAnotherPlayer:
                return TEXT("another player is playing this character");
            case FMythicCharacterSlotClaims::EClaimResult::PlayerHoldsAnotherCharacter:
                return TEXT("this player already plays a different character");
            default:
                return TEXT("claimed");
        }
    }
}

FMythicCharacterSlotClaims::EClaimResult FMythicCharacterSlotClaims::BeginLoad(const FString &SafeSlotName,
                                                                               const AActor *Player) {
    for (TMap<FString, FClaim>::TIterator It = Claims.CreateIterator(); It; ++It) {
        const AActor *Holder = It.Value().Player.Get();
        if (!Holder && !It.Value().bLoading && !It.Value().HandedOverFrom.IsValid()) {
            It.RemoveCurrent();
        }
        else if (Holder && Holder == Player && It.Key() != SafeSlotName) {
            return EClaimResult::PlayerHoldsAnotherCharacter;
        }
    }

    FClaim &Claim = Claims.FindOrAdd(SafeSlotName);
    if (Claim.bLoading) {
        return EClaimResult::AlreadyLoading;
    }
    if ((Claim.Player.IsValid() && Claim.Player.Get() != Player) || (Player && Claim.HandedOverFrom.Get() == Player)) {
        return EClaimResult::HeldByAnotherPlayer;
    }
    Claim.Player = Player;
    Claim.bLoading = true;
    return EClaimResult::Claimed;
}

void FMythicCharacterSlotClaims::EndLoad(const FString &SafeSlotName, const bool bLoaded) {
    FClaim *Claim = Claims.Find(SafeSlotName);
    if (!Claim) {
        return;
    }
    Claim->bLoading = false;
    Claim->bLoaded |= bLoaded;
    if (!Claim->bLoaded) {
        DropHolder(SafeSlotName, *Claim);
    }
}

void FMythicCharacterSlotClaims::DropHolder(const FString &SafeSlotName, FClaim &Claim) {
    // A failed handover leaves the earlier player in play with its original claim.
    if (Claim.HandedOverFrom.IsValid()) {
        Claim.Player = Claim.HandedOverFrom;
        Claim.HandedOverFrom.Reset();
        Claim.bLoaded = true;
    }
    else {
        Claims.Remove(SafeSlotName);
    }
}

bool FMythicCharacterSlotClaims::IsHeldByAnother(const FString &SafeSlotName, const AActor *Player) const {
    const FClaim *Claim = Claims.Find(SafeSlotName);
    if (!Claim) {
        return false;
    }
    if (const AActor *Holder = Claim->Player.Get()) {
        return Holder != Player;
    }
    // A load in flight still owns the slot after its player leaves; its completion releases it.
    const AActor *HandedOverFrom = Claim->HandedOverFrom.Get();
    return Claim->bLoading || (HandedOverFrom && HandedOverFrom != Player);
}

bool FMythicCharacterSlotClaims::IsLoadedBy(const FString &SafeSlotName, const AActor *Player) const {
    const FClaim *Claim = Claims.Find(SafeSlotName);
    if (!Player || !Claim) {
        return false;
    }
    return Claim->HandedOverFrom.Get() == Player
        || (Claim->bLoaded && !Claim->bLoading && Claim->Player.Get() == Player);
}

bool FMythicCharacterSlotClaims::IsLoadingFor(const AActor *Player) const {
    if (!Player) {
        return false;
    }
    for (const TPair<FString, FClaim> &Claim : Claims) {
        if (Claim.Value.bLoading && Claim.Value.Player.Get() == Player) {
            return true;
        }
    }
    return false;
}

FString FMythicCharacterSlotClaims::FindSlotHeldBy(const AActor *Player) const {
    if (!Player) {
        return FString();
    }
    for (const TPair<FString, FClaim> &Claim : Claims) {
        if (Claim.Value.Player.Get() == Player) {
            return Claim.Key;
        }
    }
    return FString();
}

const AActor *FMythicCharacterSlotClaims::FindLoadedHolder(const FString &SafeSlotName) const {
    const FClaim *Claim = Claims.Find(SafeSlotName);
    return Claim && Claim->bLoaded && !Claim->bLoading ? Claim->Player.Get() : nullptr;
}

bool FMythicCharacterSlotClaims::HandOver(const FString &SafeSlotName, const AActor *NewPlayer) {
    const AActor *Holder = FindLoadedHolder(SafeSlotName);
    if (!NewPlayer || !Holder || Holder == NewPlayer || !FindSlotHeldBy(NewPlayer).IsEmpty()) {
        return false;
    }
    FClaim &Claim = Claims.FindChecked(SafeSlotName);
    Claim.HandedOverFrom = Holder;
    Claim.Player = NewPlayer;
    Claim.bLoaded = false;
    return true;
}

bool FMythicCharacterSlotClaims::IsHandingOver(const FString &SafeSlotName) const {
    const FClaim *Claim = Claims.Find(SafeSlotName);
    return Claim && Claim->HandedOverFrom.IsValid();
}

void FMythicCharacterSlotClaims::Release(const FString &SafeSlotName, const AActor *Player) {
    FClaim *Claim = Claims.Find(SafeSlotName);
    if (!Claim || !Player) {
        return;
    }
    if (Claim->HandedOverFrom.Get() == Player) {
        Claim->HandedOverFrom.Reset();
        if (!Claim->Player.IsValid() && !Claim->bLoading) {
            Claims.Remove(SafeSlotName);
        }
    }
    else if (Claim->Player.Get() == Player && !Claim->bLoading) {
        DropHolder(SafeSlotName, *Claim);
    }
}

FString UMythicSaveGameSubsystem::SanitizeSlotName(const FString &Input) {
    FString Safe = Input;

    Safe.ReplaceInline(TEXT(".."), TEXT(""));
    Safe.ReplaceInline(TEXT("/"), TEXT("_"));
    Safe.ReplaceInline(TEXT("\\"), TEXT("_"));
    Safe.ReplaceInline(TEXT(":"), TEXT("_"));
    Safe.ReplaceInline(TEXT("*"), TEXT("_"));
    Safe.ReplaceInline(TEXT("?"), TEXT("_"));
    Safe.ReplaceInline(TEXT("\""), TEXT("_"));
    Safe.ReplaceInline(TEXT("<"), TEXT("_"));
    Safe.ReplaceInline(TEXT(">"), TEXT("_"));
    Safe.ReplaceInline(TEXT("|"), TEXT("_"));

    if (Safe.Len() > 64) {
        Safe = Safe.Left(64);
    }

    if (Safe.IsEmpty()) {
        Safe = TEXT("InvalidSlot");
    }

    return Safe;
}

void UMythicSaveGameSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    LevelAddedToWorldHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(
        this, &UMythicSaveGameSubsystem::HandleLevelAddedToWorld);
}

void UMythicSaveGameSubsystem::Deinitialize() {
    // At shutdown the game-thread continuations may never run. Hand completed bytes to the platform before teardown.
    TArray<FString> Slots;
    PendingSeals.GenerateKeyArray(Slots);
    for (const FString &Slot : Slots) {
        const UE::Tasks::FTask Worker = PendingSeals.FindChecked(Slot).Worker;
        Worker.Wait();
        SubmitSealedSlot(Slot);
    }
    FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedToWorldHandle);
    LevelAddedToWorldHandle.Reset();
    DeferredPlacedActorRestores.Empty();

    Super::Deinitialize();
}

void UMythicSaveGameSubsystem::HandleLevelAddedToWorld(ULevel *Level, UWorld *World) {
    if (DeferredPlacedActorRestores.IsEmpty() || !Level || World != GetWorld()) {
        return;
    }

    FSerializedWorldActorHelper::RestoreDeferredPlacedActors(Level, DeferredPlacedActorRestores);
}

bool UMythicSaveGameSubsystem::WriteSlot(UMythicSaveGame &Save, const FString &Slot) {
    TArray<uint8> Bytes;
    return Save.CaptureArchive(Bytes) && UMythicSaveGame::SealFrame(Bytes, Save.WorldData.LivingWorldBlob)
        && UGameplayStatics::SaveDataToSlot(Bytes, Slot, 0);
}

UMythicSaveGame *UMythicSaveGameSubsystem::ReadSlot(const FString &Slot) {
    TArray<uint8> Bytes;
    return UGameplayStatics::LoadDataFromSlot(Bytes, Slot, 0) ? UMythicSaveGame::ReadFrame(Bytes) : nullptr;
}

FGuid UMythicSaveGameSubsystem::ReadSavedLedgerEpoch(const FString &SafeSlotName) {
    const auto *Save = UGameplayStatics::DoesSaveGameExist(SafeSlotName, 0) ? ReadSlot(SafeSlotName) : nullptr;
    return Save ? Save->CharacterData.HarvestReceiptLedger.LedgerEpoch : FGuid();
}

void UMythicSaveGameSubsystem::StartSlotWrite(UMythicSaveGame &Save, const FString &Slot) {
    check(IsInGameThread());
    check(!InFlightSaveSlots.Contains(Slot));
    InFlightSaveSlots.Add(Slot);
    auto Bytes = MakeShared<TArray<uint8>>();
    if (!Save.CaptureArchive(*Bytes)) {
        HandleAsyncSaveFinished(Slot, 0, false);
        return;
    }
    // Once the archive owns its bytes, move the matching evidence directly into the pending receipt.
    if (auto *CharacterSave = InFlightCharacterSaves.Find(Slot)) {
        CharacterSave->CapturedAppearance = MoveTemp(Save.CharacterData.AppearanceStamp);
        CharacterSave->CapturedHarvestReceipts = MoveTemp(Save.CharacterData.HarvestReceiptLedger);
        CharacterSave->CapturedHarvestItemEscrow = MoveTemp(Save.CharacterData.HarvestItemEscrow);
    } else {
        InFlightWorldRewardOutboxSnapshots.Add(Slot, MoveTemp(Save.WorldData.HarvestRewardOutbox));
    }
    auto &Pending = PendingSeals.Add(Slot);
    Pending.Bytes = Bytes;
    Pending.Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION,
        [Bytes, Blob = MoveTemp(Save.WorldData.LivingWorldBlob), Weak = TWeakObjectPtr<ThisClass>(this), Slot]() {
            if (!UMythicSaveGame::SealFrame(*Bytes, Blob)) Bytes->Reset();
            AsyncTask(ENamedThreads::GameThread, [Weak, Slot]() {
                if (auto *Owner = Weak.Get()) Owner->SubmitSealedSlot(Slot);
            });
        });
}

void UMythicSaveGameSubsystem::SubmitSealedSlot(const FString &Slot) {
    check(IsInGameThread());
    FSlotSeal Pending;
    if (!PendingSeals.RemoveAndCopyValue(Slot, Pending)) return;
    ISaveGameSystem *System = IPlatformFeaturesModule::Get().GetSaveGameSystem();
    if (!System || Pending.Bytes->IsEmpty()) {
        HandleAsyncSaveFinished(Slot, 0, false);
        return;
    }
    System->SaveGameAsync(false, *Slot, FPlatformMisc::GetPlatformUserForUserIndex(0), Pending.Bytes.ToSharedRef(),
        [Weak = TWeakObjectPtr<ThisClass>(this)](const FString &Name, FPlatformUserId, bool bSuccess) {
            check(IsInGameThread());
            if (auto *Owner = Weak.Get()) Owner->HandleAsyncSaveFinished(Name, 0, bSuccess);
        });
}

void UMythicSaveGameSubsystem::SaveCharacter(AActor *SourceActor, const FString &CharacterID) {
    QueueCharacterSave(SourceActor, CharacterID,
                       FMythicDurableCharacterSaveComplete(), true);
}

bool UMythicSaveGameSubsystem::RequestDurableCharacterSave(
    AActor *SourceActor, const FString &CharacterID,
    FMythicDurableCharacterSaveComplete Completion,
    FGuid &OutOperationId) {
    return QueueCharacterSave(SourceActor, CharacterID, MoveTemp(Completion),
                              false, &OutOperationId);
}

bool UMythicSaveGameSubsystem::QueueCharacterSave(
    AActor *SourceActor, const FString &CharacterID,
    FMythicDurableCharacterSaveComplete Completion,
    const bool bBroadcastPresentationEvents,
    FGuid *OutOperationId) {
    if (OutOperationId) OutOperationId->Invalidate();
    auto RefuseSave = [&CharacterID, &Completion]() {
        FMythicDurableCharacterSaveResult Result;
        Result.RoutingCharacterId = CharacterID;
        Completion.ExecuteIfBound(Result);
        return false;
    };
    if (!SourceActor || CharacterID.IsEmpty()) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SaveCharacter: Invalid SourceActor or CharacterID"));
        if (bBroadcastPresentationEvents) {
            OnSaveGameActionFinished.Broadcast(CharacterID, false);
        }
        return RefuseSave();
    }

    // These refusals name a slot the caller may not write, so they are not broadcast: the slot's holder would read
    // them as its own save failing.
    const AMythicPlayerState *Player = FSerializedCharacterData::ResolveCharacterPlayer(SourceActor);
    if (!Player) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SaveCharacter: %s is not a player's PlayerState or controller, so it carries no character identity"),
               *GetNameSafe(SourceActor));
        return RefuseSave();
    }
    const FString SafeSlotName = SanitizeSlotName(CharacterID);
    if (!CharacterSlotClaims.IsLoadedBy(SafeSlotName, Player)) {
        UE_LOG(MythSaveLoad, Warning,
               TEXT("SaveCharacter: %s does not hold loaded character %s, so it may not write it"),
               *GetNameSafe(SourceActor), *SafeSlotName);
        return RefuseSave();
    }

    // Captured at the request, not when the write starts: a save queued behind an in-flight write must outlive its
    // player, and Logout destroys the PlayerState straight after asking for one.
    FSerializedCharacterData Payload;
    if (!FSerializedCharacterData::Serialize(SourceActor, Payload)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SaveCharacter: Failed to serialize character data"));
        if (bBroadcastPresentationEvents) {
            OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        }
        return RefuseSave();
    }
    Payload.CharacterID = SafeSlotName;

    FQueuedCharacterSave &Queued =
        QueuedCharacterSaves.FindOrAdd(SafeSlotName);
    if (!Queued.OperationId.IsValid()) {
        do {
            Queued.OperationId = FGuid::NewGuid();
        } while (!Queued.OperationId.IsValid());
    }
    if (OutOperationId) *OutOperationId = Queued.OperationId;
    Queued.Payload = MoveTemp(Payload);
    if (Completion.IsBound()) {
        Queued.Completions.Add(MoveTemp(Completion));
    }
    Queued.bBroadcastPresentationEvents |= bBroadcastPresentationEvents;
    if (InFlightSaveSlots.Contains(SafeSlotName)) {
        return true;
    }
    StartNextQueuedCharacterSave(SafeSlotName);
    return InFlightSaveSlots.Contains(SafeSlotName);
}

void UMythicSaveGameSubsystem::StartNextQueuedCharacterSave(
    const FString &SafeSlotName) {
    FQueuedCharacterSave Request;
    if (!QueuedCharacterSaves.RemoveAndCopyValue(SafeSlotName, Request)) {
        return;
    }
    StartCharacterSave(SafeSlotName, MoveTemp(Request));
}

bool UMythicSaveGameSubsystem::StartCharacterSave(
    const FString &SafeSlotName, FQueuedCharacterSave &&Request) {
    const FGuid OperationId = Request.OperationId;
    if (!OperationId.IsValid()) {
        return false;
    }
    auto FailRequest = [this, &SafeSlotName, OperationId](
                           FQueuedCharacterSave &FailedRequest) {
        FMythicDurableCharacterSaveResult Result;
        Result.OperationId = OperationId;
        Result.RoutingCharacterId = SafeSlotName;
        for (FMythicDurableCharacterSaveComplete &Completion :
             FailedRequest.Completions) {
            Completion.ExecuteIfBound(Result);
        }
        if (FailedRequest.bBroadcastPresentationEvents) {
            OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        }
    };

    if (Request.bBroadcastPresentationEvents) {
        OnSaveGameActionStarted.Broadcast(SafeSlotName);
    }

    UMythicSaveGame *SaveObj = Cast<UMythicSaveGame>(
        UGameplayStatics::CreateSaveGameObject(
            UMythicSaveGame::StaticClass()));
    if (!SaveObj) {
        FailRequest(Request);
        return false;
    }
    SaveObj->CharacterData = MoveTemp(Request.Payload);
    SaveObj->SaveSlotName = SafeSlotName;
    SaveObj->CreationTime = FDateTime::Now();

    FInFlightCharacterSave InFlight;
    InFlight.OperationId = OperationId;
    InFlight.Completions = MoveTemp(Request.Completions);
    InFlight.bBroadcastPresentationEvents =
        Request.bBroadcastPresentationEvents;
    InFlightCharacterSaves.Add(SafeSlotName, MoveTemp(InFlight));

    StartSlotWrite(*SaveObj, SafeSlotName);
    return true;
}

void UMythicSaveGameSubsystem::LoadCharacter(AActor *TargetActor, const FString &CharacterID) {
    RequestCharacterLoad(TargetActor, CharacterID, FMythicCharacterLoadComplete());
}

bool UMythicSaveGameSubsystem::RequestCharacterLoad(AActor *TargetActor, const FString &CharacterID,
                                                    FMythicCharacterLoadComplete Completion) {
    if (!IsValid(TargetActor) || !TargetActor->HasAuthority() || CharacterID.IsEmpty()) {
        UE_LOG(MythSaveLoad, Error, TEXT("LoadCharacter: expected an authority target and a character slot"));
        OnSaveGameActionFinished.Broadcast(CharacterID, false);
        Completion.ExecuteIfBound(EMythicCharacterLoadResult::Failed);
        return false;
    }
    AMythicPlayerState *Player = FSerializedCharacterData::ResolveCharacterPlayer(TargetActor);
    if (!Player) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("LoadCharacter: %s is not a player's PlayerState or controller, so it carries no character identity"),
               *GetNameSafe(TargetActor));
        Completion.ExecuteIfBound(EMythicCharacterLoadResult::Failed);
        return false;
    }

    const FString SafeSlotName = SanitizeSlotName(CharacterID);
    // A load still waiting for a player whose world has ended never starts, and would hold the character forever.
    if (const FPendingCharacterLoad *Abandoned = PendingCharacterLoads.Find(SafeSlotName);
        Abandoned && !Abandoned->bReading && !Abandoned->TargetActor.IsValid()) {
        FinishCharacterLoad(SafeSlotName, EMythicCharacterLoadResult::Failed);
    }
    const FMythicCharacterSlotClaims::EClaimResult Claim = CharacterSlotClaims.BeginLoad(SafeSlotName, Player);
    if (Claim != FMythicCharacterSlotClaims::EClaimResult::Claimed) {
        // Not broadcast: the slot's events belong to the load or player that holds it.
        UE_LOG(MythSaveLoad, Error, TEXT("LoadCharacter: refused %s for %s: %s"),
               *SafeSlotName, *GetNameSafe(TargetActor), DescribeClaimRefusal(Claim));
        Completion.ExecuteIfBound(EMythicCharacterLoadResult::AlreadyInPlay);
        return false;
    }

    FPendingCharacterLoad &Pending = PendingCharacterLoads.Add(SafeSlotName);
    Pending.TargetActor = TargetActor;
    Pending.Completion = MoveTemp(Completion);
    if (!Player->GetPersistentEntityId().IsValid()) {
        // Another game instance can change the manifest. Hide the machine name while the character loads.
        CharacterManifest = ReadManifest();
        const FMythicCharacterMetadata *Row = CharacterManifest
            ? CharacterManifest->CharacterSlots.Find(SafeSlotName) : nullptr;
        Player->SetPlayerName(Row && !Row->DisplayName.IsEmpty() ? Row->DisplayName
            : GetDefault<UMythicSessionSettings>()->UnnamedPlayerName.ToString());
    }
    OnSaveGameActionStarted.Broadcast(SafeSlotName);

    if (!UGameplayStatics::DoesSaveGameExist(SafeSlotName, 0)) {
        UE_LOG(MythSaveLoad, Log, TEXT("LoadCharacter: Save slot %s does not exist (first run for this character)"), *SafeSlotName);
        FinishCharacterLoad(SafeSlotName, EMythicCharacterLoadResult::Failed);
        return false;
    }
    StartCharacterLoadWhenReady(SafeSlotName);
    return true;
}

void UMythicSaveGameSubsystem::StartCharacterLoadWhenReady(const FString &SafeSlotName) {
    // A player who just left, or one this character was taken from, may still be writing it; reading it now would see a
    // partial or stale save. The last write landing or that player's release starts the load.
    const FPendingCharacterLoad *Pending = PendingCharacterLoads.Find(SafeSlotName);
    if (Pending && !Pending->bReading && !InFlightSaveSlots.Contains(SafeSlotName)
        && !CharacterSlotClaims.IsHandingOver(SafeSlotName)) {
        StartCharacterLoad(SafeSlotName);
    }
}

void UMythicSaveGameSubsystem::StartCharacterLoad(const FString &SafeSlotName) {
    PendingCharacterLoads.FindChecked(SafeSlotName).bReading = true;
    FAsyncLoadGameFromSlotDelegate LoadedDelegate;
    LoadedDelegate.BindUObject(this, &UMythicSaveGameSubsystem::HandleAsyncLoadFinished);

    ReadSlotAsync(SafeSlotName, LoadedDelegate);
}

void UMythicSaveGameSubsystem::FinishCharacterLoad(const FString &SlotName, const EMythicCharacterLoadResult Result) {
    FPendingCharacterLoad Pending;
    PendingCharacterLoads.RemoveAndCopyValue(SlotName, Pending);
    const bool bLoaded = Result == EMythicCharacterLoadResult::Loaded;
    CharacterSlotClaims.EndLoad(SlotName, bLoaded);
    OnSaveGameActionFinished.Broadcast(SlotName, bLoaded);
    Pending.Completion.ExecuteIfBound(Result);
}

bool UMythicSaveGameSubsystem::ReplaceUnusableCharacter(const FString &SlotName, const FString &Reason,
                                                        const FGuid &UnusableLedgerEpoch) {
    FPendingCharacterLoad &Pending = PendingCharacterLoads.FindChecked(SlotName);
    if (Pending.bReplaced) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncLoadFinished: the new character written to %s is unusable too: %s"),
               *SlotName, *Reason);
        return false;
    }

    const UMythicSaveGameManifest *Manifest = GetManifest();
    const FMythicCharacterMetadata *Kept = Manifest ? Manifest->CharacterSlots.Find(SlotName) : nullptr;
    FMythicCharacterMetadata Character;
    UMythicSaveGame *Replacement = MakeNewCharacter(SlotName, Kept ? Kept->DisplayName : FString(),
                                                    Kept ? Kept->ClassName : FString(), Kept && Kept->bIsHardcore,
                                                    Character);
    if (!Replacement) {
        return false;
    }

    UE_LOG(MythSaveLoad, Error, TEXT("AsyncLoadFinished: discarding %s and replacing it with a new character: %s"),
           *SlotName, *Reason);
    if (!WriteNewCharacter(*Replacement, Character, UnusableLedgerEpoch)) {
        return false;
    }
    Pending.bReplaced = true;
    StartCharacterLoad(SlotName);
    return true;
}

void UMythicSaveGameSubsystem::HandleAsyncSaveFinished(const FString &SlotName, const int32 UserIndex, bool bSuccess) {
    InFlightSaveSlots.Remove(SlotName);
    UE_LOG(MythSaveLoad, Log, TEXT("Async Save Finished for %s: %s"), *SlotName, bSuccess ? TEXT("Success") : TEXT("Failed"));
    FInFlightCharacterSave CharacterSave;
    if (InFlightCharacterSaves.RemoveAndCopyValue(SlotName,
                                                   CharacterSave)) {
        FMythicDurableCharacterSaveResult Result;
        Result.OperationId = CharacterSave.OperationId;
        Result.RoutingCharacterId = SlotName;
        Result.bSuccess = bSuccess;
        if (bSuccess) {
            Result.CapturedAppearance = MoveTemp(CharacterSave.CapturedAppearance);
            Result.CapturedHarvestReceipts = MoveTemp(CharacterSave.CapturedHarvestReceipts);
            Result.CapturedHarvestItemEscrow = MoveTemp(CharacterSave.CapturedHarvestItemEscrow);
        }
        for (FMythicDurableCharacterSaveComplete &Completion :
             CharacterSave.Completions) {
            Completion.ExecuteIfBound(Result);
        }
        if (CharacterSave.bBroadcastPresentationEvents) {
            OnSaveGameActionFinished.Broadcast(SlotName, bSuccess);
        }
        StartNextQueuedCharacterSave(SlotName);
        StartCharacterLoadWhenReady(SlotName);
        return;
    }
    FMythicHarvestRewardOutboxSaveV1 DurableWorldOutbox;
    if (InFlightWorldRewardOutboxSnapshots.RemoveAndCopyValue(
            SlotName, DurableWorldOutbox) && bSuccess) {
        UWorld *World = GetWorld();
        UMythicHarvestRewardOutboxSubsystem *Outbox = World
            ? World->GetSubsystem<
                UMythicHarvestRewardOutboxSubsystem>() : nullptr;
        FName Diagnostic;
        if (!Outbox
            || !Outbox->MarkWorldSnapshotDurable(
                DurableWorldOutbox, Diagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("Durable world harvest-outbox boundary rejected for %s: %s"),
                   *SlotName, *Diagnostic.ToString());
        }
    }
    if (PendingWorldLoadSlots.Remove(SlotName)) {
        if (bSuccess) StartWorldRead(SlotName);
        else OnSaveGameActionFinished.Broadcast(SlotName, false);
    }
    OnSaveGameActionFinished.Broadcast(SlotName, bSuccess);
    StartNextQueuedCharacterSave(SlotName);
}

void UMythicSaveGameSubsystem::HandleAsyncLoadFinished(const FString &SlotName, const int32 UserIndex, USaveGame *LoadedSaveGame) {
    const FPendingCharacterLoad *Pending = PendingCharacterLoads.Find(SlotName);
    AActor *TargetActor = Pending ? Pending->TargetActor.Get() : nullptr;

    if (!TargetActor) {
        UE_LOG(MythSaveLoad, Warning, TEXT("AsyncLoadFinished: Target Actor for %s is no longer valid or was cancelled"), *SlotName);
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }

    UMythicSaveGame *SaveObj = Cast<UMythicSaveGame>(LoadedSaveGame);
    if (!SaveObj) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncLoadFinished: missing or invalid character frame for %s"), *SlotName);
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }

    // A verified frame can carry a different character schema. Never overwrite one from a newer build.
    const int32 SavedVersion = SaveObj->CharacterData.DataVersion;
    const FGuid SavedLedgerEpoch = SaveObj->CharacterData.HarvestReceiptLedger.LedgerEpoch;
    if (SavedVersion > CurrentCharacterSaveVersion) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("AsyncLoadFinished: %s was written by a newer build (schema %d, this build reads %d); the save is left as it is"),
               *SlotName, SavedVersion, CurrentCharacterSaveVersion);
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }
    if (SavedVersion < CurrentCharacterSaveVersion) {
        const FString Reason = FString::Printf(TEXT("schema %d, current %d"), SavedVersion, CurrentCharacterSaveVersion);
        if (!ReplaceUnusableCharacter(SlotName, Reason, SavedLedgerEpoch)) {
            FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        }
        return;
    }

    // Copying a file preserves its checksum and identity, but must not grant a second claim.
    if (SaveObj->SaveSlotName != SlotName || SaveObj->CharacterData.CharacterID != SlotName) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncLoadFinished: character does not belong to slot %s"), *SlotName);
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }

    FString ValidationError;
    if (!ValidateCharacterSchema(SaveObj->CharacterData, ValidationError)) {
        if (!ReplaceUnusableCharacter(SlotName, ValidationError, SavedLedgerEpoch)) {
            FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        }
        return;
    }
    // A save a replacement or deletion should have removed, left on disk by a crash or a failed write.
    if (IsRetiredHarvestLineage(SlotName, SavedLedgerEpoch)) {
        if (!ReplaceUnusableCharacter(SlotName, TEXT("its harvest lineage was retired"), SavedLedgerEpoch)) {
            FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        }
        return;
    }
    if (!ValidateCharacterData(SaveObj->CharacterData, ValidationError)) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncLoadFinished: Invalid character data for %s: %s"), *SlotName, *ValidationError);
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }

    SaveObj->FixupData();

    UWorld *ActiveWorld = TargetActor->GetWorld();
    UMythicHarvestRewardOutboxSubsystem *ActiveHarvestOutbox =
        ActiveWorld
        ? ActiveWorld->GetSubsystem<
            UMythicHarvestRewardOutboxSubsystem>() : nullptr;
    FName CharacterFenceDiagnostic;
    if (ActiveHarvestOutbox
        && !ActiveHarvestOutbox->ValidateCharacterReceiptSnapshot(
            SlotName, SaveObj->CharacterData.HarvestReceiptLedger,
            SaveObj->CharacterData.HarvestItemEscrow,
            CharacterFenceDiagnostic)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("AsyncLoadFinished: character/world harvest fence rejected %s (%s)"),
               *SlotName, *CharacterFenceDiagnostic.ToString());
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }

    if (!FSerializedCharacterData::Deserialize(TargetActor, SaveObj->CharacterData)) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncLoadFinished: Failed to deserialize"));
        FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
        return;
    }

    // Persistence readiness below can ask for a durable save of this character straight away.
    CharacterSlotClaims.EndLoad(SlotName, true);

    if (AMythicPlayerState *MythPS = FSerializedCharacterData::ResolveCharacterPlayer(TargetActor)) {
        MythPS->SetPersistentCharacterId(SlotName);
    }
    if (ActiveHarvestOutbox
        && !ActiveHarvestOutbox->ObserveDurableCharacterReceiptSnapshot(
            SlotName, SaveObj->CharacterData.HarvestReceiptLedger,
            SaveObj->CharacterData.HarvestItemEscrow,
            CharacterFenceDiagnostic)) {
        UE_LOG(MythSaveLoad, Fatal,
               TEXT("AsyncLoadFinished: a preflighted character harvest fence failed installation for %s (%s)"),
               *SlotName, *CharacterFenceDiagnostic.ToString());
    }

    UE_LOG(MythSaveLoad, Log, TEXT("AsyncLoadFinished: Successfully loaded %s"), *SlotName);
    FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Loaded);
}


TArray<FString> UMythicSaveGameSubsystem::GetLocalSaveFiles() const {
    TArray<FString> Result;
    FindSaveGames(Result);
    return Result;
}

FString UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(const FString &AccountId) {
    return SanitizeSlotName(FString::Printf(TEXT("Character_%s"), *AccountId));
}

FString UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(const int32 GuestOrdinal) {
    return FString::Printf(TEXT("GuestCharacter_%d"), GuestOrdinal);
}

FString UMythicSaveGameSubsystem::ResolveCharacterSlot(const APlayerState *PlayerState,
                                                       const FMythicCharacterSlotClaims &Claims) {
    if (!PlayerState) {
        return FString();
    }
    if (const AMythicPlayerState *MythicPlayerState = Cast<AMythicPlayerState>(PlayerState)) {
        const FString &LoadedSlot = MythicPlayerState->GetPersistentCharacterId();
        if (!LoadedSlot.IsEmpty()) {
            return LoadedSlot;
        }
    }
    const FString HeldSlot = Claims.FindSlotHeldBy(PlayerState);
    if (!HeldSlot.IsEmpty()) {
        return HeldSlot;
    }
    const FUniqueNetIdRepl &NetId = PlayerState->GetUniqueId();
    if (NetId.IsValid()) {
        return ResolveAccountCharacterSlot(NetId.ToString());
    }
    int32 GuestOrdinal = 0;
    while (Claims.IsHeldByAnother(ResolveGuestCharacterSlot(GuestOrdinal), PlayerState)) {
        ++GuestOrdinal;
    }
    return ResolveGuestCharacterSlot(GuestOrdinal);
}

FString UMythicSaveGameSubsystem::ResolveCharacterSlotForPlayer(const APlayerState *PlayerState) const {
    return ResolveCharacterSlot(PlayerState, CharacterSlotClaims);
}

bool UMythicSaveGameSubsystem::IsCharacterLoadPending(const AActor *Player) const {
    return CharacterSlotClaims.IsLoadingFor(FSerializedCharacterData::ResolveCharacterPlayer(Player));
}

bool UMythicSaveGameSubsystem::IsCharacterLoadedBy(const FString &CharacterID, const AActor *Player) const {
    return CharacterSlotClaims.IsLoadedBy(SanitizeSlotName(CharacterID),
                                          FSerializedCharacterData::ResolveCharacterPlayer(Player));
}

const AMythicPlayerState *UMythicSaveGameSubsystem::TakeCharacterFromEarlierLogin(const FString &CharacterID,
                                                                                  const AActor *NewPlayer) {
    const FString SafeSlotName = SanitizeSlotName(CharacterID);
    const AMythicPlayerState *Earlier = Cast<AMythicPlayerState>(CharacterSlotClaims.FindLoadedHolder(SafeSlotName));
    const APlayerController *EarlierController = Earlier ? Earlier->GetPlayerController() : nullptr;
    if (!EarlierController || EarlierController->IsLocalController()
        || !CharacterSlotClaims.HandOver(SafeSlotName, FSerializedCharacterData::ResolveCharacterPlayer(NewPlayer))) {
        return nullptr;
    }
    UE_LOG(MythSaveLoad, Log, TEXT("TakeCharacterFromEarlierLogin: %s goes to %s once %s leaves"),
           *SafeSlotName, *GetNameSafe(NewPlayer), *GetNameSafe(Earlier));
    return Earlier;
}

void UMythicSaveGameSubsystem::ReleaseCharacter(const FString &CharacterID, const AActor *Player) {
    const FString SafeSlotName = SanitizeSlotName(CharacterID);
    CharacterSlotClaims.Release(SafeSlotName, FSerializedCharacterData::ResolveCharacterPlayer(Player));
    StartCharacterLoadWhenReady(SafeSlotName);
}

bool UMythicSaveGameSubsystem::TryResolveAuthorityWorldSlot(
    FString &OutSlotName) {
    OutSlotName.Reset();
    FString ExplicitSlot;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicWorldSlot="),
                      ExplicitSlot)) {
        ExplicitSlot.TrimStartAndEndInline();
        if (ExplicitSlot.IsEmpty()) {
            return false;
        }
        OutSlotName = SanitizeSlotName(ExplicitSlot);
#if UE_BUILD_SHIPPING
        if (OutSlotName.Equals(DebugWorldSlot,
                               ESearchCase::IgnoreCase)) {
            OutSlotName.Reset();
            return false;
        }
#endif
        return true;
    }

#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(), TEXT("MythicUseDebugWorld"))) {
        OutSlotName = DebugWorldSlot;
        return true;
    }
#endif
    return false;
}


bool UMythicSaveGameSubsystem::SerializeCharacterToStruct(AActor *SourceActor, FSerializedCharacterData &OutData) {
    return FSerializedCharacterData::Serialize(SourceActor, OutData);
}

bool UMythicSaveGameSubsystem::DeserializeCharacterFromStruct(AActor *TargetActor, const FSerializedCharacterData &InData) {
    return FSerializedCharacterData::Deserialize(TargetActor, InData);
}

bool UMythicSaveGameSubsystem::ValidateCharacterSchema(const FSerializedCharacterData &InData, FString &OutError) {
    if (InData.DataVersion != CurrentCharacterSaveVersion) {
        OutError = FString::Printf(TEXT("Data version %d does not match current unreleased schema %d"),
                                   InData.DataVersion, CurrentCharacterSaveVersion);
        return false;
    }
    if (!InData.PlayerEntityId.IsValid()
        || InData.PlayerEntityId.GetDomain()
               != EMythicEntityDomain::PlayerCharacter) {
        OutError = TEXT("Missing or invalid canonical PlayerCharacter identity");
        return false;
    }
    return true;
}

bool UMythicSaveGameSubsystem::ValidateCharacterData(const FSerializedCharacterData &InData, FString &OutError) {
    if (!ValidateCharacterSchema(InData, OutError)) {
        return false;
    }

    FName ReceiptDiagnostic;
    const UMythicHarvestSettings *HarvestSettings =
        GetDefault<UMythicHarvestSettings>();
    const int32 MaximumReceiptRows = HarvestSettings
        ? HarvestSettings->RewardReceiptMaximumRows
        : FMythicHarvestReceiptLedgerSaveV1::AbsoluteMaximumRows;
    if (!FMythicHarvestReceiptLedgerSaveV1::Validate(
            InData.HarvestReceiptLedger, ReceiptDiagnostic,
            MaximumReceiptRows)) {
        OutError = FString::Printf(
            TEXT("Invalid harvest receipt ledger: %s"),
            *ReceiptDiagnostic.ToString());
        return false;
    }

    FName EscrowDiagnostic;
    const int32 MaximumEscrowRows = HarvestSettings
        ? HarvestSettings->RewardItemEscrowMaximumRows
        : FMythicHarvestItemEscrowSaveV1::AbsoluteMaximumRows;
    if (!FMythicHarvestItemEscrowSaveV1::Validate(
            InData.HarvestItemEscrow, EscrowDiagnostic,
            MaximumEscrowRows)
        || !FMythicHarvestItemEscrowSaveV1::ValidateReceiptBinding(
            InData.HarvestItemEscrow, InData.HarvestReceiptLedger,
            EscrowDiagnostic)) {
        OutError = FString::Printf(
            TEXT("Invalid harvest item escrow: %s"),
            *EscrowDiagnostic.ToString());
        return false;
    }

    if (InData.CharacterName.Len() > 64) {
        OutError = TEXT("Character name too long (max 64 chars)");
        return false;
    }

    int32 TotalSlots = 0;
    for (const FSerializedInventoryData &InvData : InData.Inventories) {
        TotalSlots += InvData.Slots.Num();
    }
    if (TotalSlots > 1000) {
        OutError = TEXT("Too many total inventory slots (max 1000)");
        return false;
    }

    return true;
}


void UMythicSaveGameSubsystem::SaveWorld(const FString &SlotName) {
    if (SlotName.IsEmpty()) {
        UE_LOG(MythSaveLoad, Error, TEXT("SaveWorld: SlotName is empty"));
        OnSaveGameActionFinished.Broadcast(SlotName, false);
        return;
    }

    const FString SafeSlotName = SanitizeSlotName(SlotName);

    if (InFlightSaveSlots.Contains(SafeSlotName) || PendingWorldLoadSlots.Contains(SafeSlotName)) {
        UE_LOG(MythSaveLoad, Warning, TEXT("SaveWorld: slot '%s' has an operation in flight"), *SafeSlotName);
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    OnSaveGameActionStarted.Broadcast(SafeSlotName);

    UWorld *World = GetWorld();
    if (!World) {
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    FSerializedWorldData WorldData;

    UMythicHarvestWorldSubsystem *HarvestWorld =
        World->GetSubsystem<UMythicHarvestWorldSubsystem>();
    UMythicHarvestRewardOutboxSubsystem *HarvestOutbox =
        World->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>();
    FName HarvestDiagnostic;
    if (!HarvestWorld || !HarvestOutbox
        || !HarvestWorld->BeginSaveCapture(HarvestDiagnostic)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SaveWorld: could not gate a consistent harvest/world snapshot (%s)"),
               *HarvestDiagnostic.ToString());
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }
    ON_SCOPE_EXIT {
        HarvestWorld->EndSaveCapture();
    };

    if (!HarvestWorld->BuildSaveSnapshot(WorldData.HarvestWorld,
                                          HarvestDiagnostic)
        || !HarvestOutbox->BuildSaveSnapshot(
            WorldData.HarvestWorld.WorldEpoch,
            WorldData.HarvestRewardOutbox, HarvestDiagnostic)
        || WorldData.HarvestRewardOutbox.WorldEpoch
            != WorldData.HarvestWorld.WorldEpoch) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SaveWorld: harvest snapshot failed (%s)"),
               *HarvestDiagnostic.ToString());
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    if (!FSerializedWorldActorHelper::SerializeAll(World,
                                                   DeferredPlacedActorRestores,
                                                   WorldData.SavedActors)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SaveWorld: saved world actor capture failed"));
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    if (UMythicLivingWorldSubsystem *LWS = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
        FMemoryWriter LWWriter(WorldData.LivingWorldBlob);
        LWS->SaveLivingWorld(LWWriter);
        if (LWWriter.IsError()) {
            UE_LOG(MythSaveLoad, Error, TEXT("SaveWorld: Living World capture failed"));
            OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
            return;
        }
    }

    if (const UMythicPOIDiscoverySubsystem *POI = GetGameInstance()->GetSubsystem<UMythicPOIDiscoverySubsystem>()) {
        TArray<TPair<int32, FMythicPOIRegistryEntry>> Entries;
        POI->GetUnlockedPOIsForSave(Entries);
        WorldData.UnlockedPOIs.Reset();
        WorldData.UnlockedPOIs.Reserve(Entries.Num());
        for (const TPair<int32, FMythicPOIRegistryEntry> &Pair : Entries) {
            FSerializedPOIUnlock Row;
            Row.POIId = Pair.Key;
            Row.Anchor = Pair.Value.Anchor;
            Row.POITag = Pair.Value.Tag;
            Row.DisplayName = Pair.Value.Name;
            Row.Radius = Pair.Value.Radius;
            WorldData.UnlockedPOIs.Add(MoveTemp(Row));
        }
    }
    if (const UMythicDiggingSubsystem *Digging = GetGameInstance()->GetSubsystem<UMythicDiggingSubsystem>()) {
        Digging->GetConsumedSiteIds(WorldData.ConsumedDigSiteIds);
    }
    if (const UWorld *FlagWorld = GetWorld()) {
        if (const UMythicWorldStateSubsystem *WorldState = FlagWorld->GetSubsystem<UMythicWorldStateSubsystem>()) {
            WorldData.WorldFlags = WorldState->GetWorldFlags();
        }
        if (const AMythicGameState *GS = FlagWorld->GetGameState<AMythicGameState>()) {
            WorldData.SessionRules = GS->GetPersistentSessionRules();
        }
    }

    UMythicSaveGame *SaveObj = Cast<UMythicSaveGame>(UGameplayStatics::CreateSaveGameObject(UMythicSaveGame::StaticClass()));
    if (!SaveObj) {
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    SaveObj->WorldData = MoveTemp(WorldData);
    SaveObj->SaveSlotName = SafeSlotName;
    SaveObj->CreationTime = FDateTime::Now();

    StartSlotWrite(*SaveObj, SafeSlotName);
}

void UMythicSaveGameSubsystem::LoadWorld(const FString &SlotName) {
    if (SlotName.IsEmpty()) {
        UE_LOG(MythSaveLoad, Error, TEXT("LoadWorld: SlotName is empty"));
        OnSaveGameActionFinished.Broadcast(SlotName, false);
        return;
    }

    const FString SafeSlotName = SanitizeSlotName(SlotName);
    OnSaveGameActionStarted.Broadcast(SafeSlotName);
    // A read issued during the worker seal must not overtake that slot's platform write.
    if (InFlightWorldRewardOutboxSnapshots.Contains(SafeSlotName) && PendingWorldLoadSlots.IsEmpty()) {
        PendingWorldLoadSlots.Add(SafeSlotName);
        return;
    }
    StartWorldRead(SafeSlotName);
}

void UMythicSaveGameSubsystem::StartWorldRead(const FString &SafeSlotName) {
    if (!UGameplayStatics::DoesSaveGameExist(SafeSlotName, 0)) {
        UE_LOG(MythSaveLoad, Warning, TEXT("LoadWorld: Slot %s does not exist"), *SafeSlotName);
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    if (!PendingWorldLoadSlots.IsEmpty()) {
        UE_LOG(MythSaveLoad, Warning,
               TEXT("LoadWorld: another world restore is already pending"));
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    UWorld *World = GetWorld();
    UMythicHarvestWorldSubsystem *HarvestWorld = World
        ? World->GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
    FName HarvestDiagnostic;
    if (!HarvestWorld
        || !HarvestWorld->BeginSaveRestore(HarvestDiagnostic)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("LoadWorld: could not gate harvest state (%s)"),
               *HarvestDiagnostic.ToString());
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    FAsyncLoadGameFromSlotDelegate LoadedDelegate;
    LoadedDelegate.BindUObject(this, &UMythicSaveGameSubsystem::HandleAsyncWorldLoadFinished);

    PendingWorldLoadSlots.Add(SafeSlotName);
    ReadSlotAsync(SafeSlotName, LoadedDelegate);
}

void UMythicSaveGameSubsystem::HandleAsyncWorldLoadFinished(const FString &SlotName, const int32 UserIndex, USaveGame *LoadedSaveGame) {
    PendingWorldLoadSlots.Remove(SlotName);
    UWorld *World = GetWorld();
    UMythicHarvestWorldSubsystem *HarvestWorld = World
        ? World->GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
    auto AbortHarvestRestore = [HarvestWorld]() {
        if (HarvestWorld) {
            HarvestWorld->AbortSaveRestore();
        }
    };

    UMythicSaveGame *SaveObj = Cast<UMythicSaveGame>(LoadedSaveGame);
    if (!SaveObj) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncWorldLoadFinished: missing or invalid world frame for %s"), *SlotName);
        AbortHarvestRestore();
        OnSaveGameActionFinished.Broadcast(SlotName, false);
        return;
    }

    SaveObj->FixupData();

    if (World) {
        StripRetiredHarvestLineages(SaveObj->WorldData.HarvestRewardOutbox);
        const FSerializedWorldData &Data = SaveObj->WorldData;

        UMythicHarvestRewardOutboxSubsystem *HarvestOutbox =
            World->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>();
        FName HarvestDiagnostic;
        if (!HarvestWorld || !HarvestOutbox
            || !FMythicHarvestWorldSaveV1::Validate(
                Data.HarvestWorld, HarvestDiagnostic)
            || !UMythicHarvestRewardOutboxSubsystem::ValidateSaveSnapshot(
                Data.HarvestRewardOutbox, HarvestDiagnostic)
            || Data.HarvestRewardOutbox.WorldEpoch
                != Data.HarvestWorld.WorldEpoch) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("AsyncWorldLoadFinished: invalid harvest snapshot (%s)"),
                   *HarvestDiagnostic.ToString());
            AbortHarvestRestore();
            OnSaveGameActionFinished.Broadcast(SlotName, false);
            return;
        }

        if (const AGameStateBase *GameState = World->GetGameState()) {
            for (APlayerState *PlayerState : GameState->PlayerArray) {
                const AMythicPlayerState *MythicPlayerState =
                    Cast<AMythicPlayerState>(PlayerState);
                const UMythicHarvestReceiptLedgerComponent *Ledger =
                    MythicPlayerState
                    ? MythicPlayerState->GetHarvestReceiptLedger() : nullptr;
                if (Ledger
                    && !Ledger->ValidateWorldSnapshotMinimum(
                        Data.HarvestRewardOutbox.WorldEpoch,
                        Data.HarvestRewardOutbox.SnapshotSequence,
                        HarvestDiagnostic)) {
                    UE_LOG(MythSaveLoad, Error,
                           TEXT("AsyncWorldLoadFinished: world snapshot predates compacted player receipts (%s)"),
                           *HarvestDiagnostic.ToString());
                    AbortHarvestRestore();
                    OnSaveGameActionFinished.Broadcast(SlotName, false);
                    return;
                }
                if (Ledger && MythicPlayerState
                    && !MythicPlayerState->GetPersistentCharacterId().IsEmpty()) {
                    const UMythicHarvestRewardEscrowComponent *Escrow =
                        MythicPlayerState->GetHarvestRewardEscrow();
                    FMythicHarvestReceiptLedgerSaveV1 CharacterSnapshot;
                    FMythicHarvestItemEscrowSaveV1 EscrowSnapshot;
                    if (!Escrow) {
                        HarvestDiagnostic = TEXT("MissingHarvestRewardEscrowComponent");
                    }
                    if (!Escrow
                        || !Ledger->BuildSaveSnapshot(
                            CharacterSnapshot, HarvestDiagnostic)
                        || !Escrow->BuildSaveSnapshot(
                            EscrowSnapshot, HarvestDiagnostic)
                        || !UMythicHarvestRewardOutboxSubsystem::
                            ValidateCharacterReceiptSnapshotAgainstWorld(
                                Data.HarvestRewardOutbox,
                                MythicPlayerState->
                                    GetPersistentCharacterId(),
                                CharacterSnapshot,
                                EscrowSnapshot,
                                HarvestDiagnostic)) {
                        UE_LOG(MythSaveLoad, Error,
                               TEXT("AsyncWorldLoadFinished: candidate world/character harvest fence rejected (%s)"),
                               *HarvestDiagnostic.ToString());
                        AbortHarvestRestore();
                        OnSaveGameActionFinished.Broadcast(
                            SlotName, false);
                        return;
                    }
                }
            }
        }

        if (!HarvestWorld->PreflightSaveRestore(
                Data.HarvestWorld, Data.HarvestRewardOutbox,
                HarvestDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("AsyncWorldLoadFinished: harvest transaction preflight failed (%s)"),
                   *HarvestDiagnostic.ToString());
            AbortHarvestRestore();
            OnSaveGameActionFinished.Broadcast(SlotName, false);
            return;
        }
        FSerializedWorldActorHelper ActorRestore;
        if (!ActorRestore.PreflightDeserialize(
                World, Data.SavedActors, HarvestDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("AsyncWorldLoadFinished: saved world actor preflight failed (%s)"),
                   *HarvestDiagnostic.ToString());
            AbortHarvestRestore();
            OnSaveGameActionFinished.Broadcast(SlotName, false);
            return;
        }
        UMythicLivingWorldSubsystem *LivingWorld = GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>();
        if (!Data.LivingWorldBlob.IsEmpty()
            && !LivingWorld->PreflightLoadLivingWorld(Data.LivingWorldBlob, HarvestDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("AsyncWorldLoadFinished: living world preflight failed (%s)"),
                   *HarvestDiagnostic.ToString());
            AbortHarvestRestore();
            OnSaveGameActionFinished.Broadcast(SlotName, false);
            return;
        }
        if (!HarvestOutbox->RestoreSaveSnapshot(
                Data.HarvestRewardOutbox, HarvestDiagnostic)) {
            UE_LOG(MythSaveLoad, Fatal,
                   TEXT("AsyncWorldLoadFinished: a validated/preflighted durable harvest outbox failed installation (%s)"),
                   *HarvestDiagnostic.ToString());
        }
        if (!HarvestWorld->RestoreSaveSnapshot(
                Data.HarvestWorld, HarvestDiagnostic)) {
            UE_LOG(MythSaveLoad, Fatal,
                   TEXT("AsyncWorldLoadFinished: a preflighted harvest world restore failed after its durable outbox was installed (%s)"),
                   *HarvestDiagnostic.ToString());
        }

        if (!ActorRestore.DeserializeAll(DeferredPlacedActorRestores)) {
            UE_LOG(MythSaveLoad, Fatal,
                   TEXT("AsyncWorldLoadFinished: a preflighted saved world actor domain failed installation"));
        }

        if (!Data.LivingWorldBlob.IsEmpty()) {
            FMemoryReader LWReader(Data.LivingWorldBlob, true);
            LivingWorld->LoadLivingWorld(LWReader);
            if (LWReader.IsError()) {
                UE_LOG(MythSaveLoad, Fatal,
                       TEXT("AsyncWorldLoadFinished: a preflighted living world failed installation"));
            }
        }

        if (Data.UnlockedPOIs.Num() > 0) {
            if (UMythicPOIDiscoverySubsystem *POI = GetGameInstance()->GetSubsystem<UMythicPOIDiscoverySubsystem>()) {
                for (const FSerializedPOIUnlock &Row : Data.UnlockedPOIs) {
                    POI->ServerUnlockPOI(Row.POIId, Row.Anchor, Row.POITag, Row.DisplayName, Row.Radius);
                }
            }
        }
        if (Data.ConsumedDigSiteIds.Num() > 0) {
            if (UMythicDiggingSubsystem *Digging = GetGameInstance()->GetSubsystem<UMythicDiggingSubsystem>()) {
                Digging->LoadConsumedSiteIds(Data.ConsumedDigSiteIds);
            }
        }
        if (!Data.WorldFlags.IsEmpty()) {
            if (UMythicWorldStateSubsystem *WorldState = World->GetSubsystem<UMythicWorldStateSubsystem>()) {
                for (const FGameplayTag &Flag : Data.WorldFlags) {
                    WorldState->ServerSetFlag(Flag);
                }
            }
        }
        if (!Data.SessionRules.IsEmpty()) {
            if (AMythicGameState *GS = World->GetGameState<AMythicGameState>()) {
                GS->AuthorityRestoreSessionRules(Data.SessionRules);
            }
        }

        if (!HarvestWorld->CompleteSaveRestore(HarvestDiagnostic)) {
            UE_LOG(MythSaveLoad, Fatal,
                   TEXT("AsyncWorldLoadFinished: a fully applied world could not release the harvest restore barrier (%s)"),
                   *HarvestDiagnostic.ToString());
        }
    }
    else {
        AbortHarvestRestore();
        OnSaveGameActionFinished.Broadcast(SlotName, false);
        return;
    }

    UE_LOG(MythSaveLoad, Log, TEXT("AsyncWorldLoadFinished: Success for %s"), *SlotName);
    OnSaveGameActionFinished.Broadcast(SlotName, true);
}


void UMythicSaveGameSubsystem::FindSaveGames(TArray<FString> &OutSaveFiles) const {
    const FString SavesFolder = FPaths::ProjectSavedDir() / TEXT("SaveGames");
    const FString Extension = TEXT("*.sav");

    IFileManager::Get().FindFiles(OutSaveFiles, *(SavesFolder / Extension), true, false);

    for (FString &File : OutSaveFiles) {
        File = FPaths::GetBaseFilename(File);
    }
}


TArray<FMythicCharacterMetadata> UMythicSaveGameSubsystem::GetCharacterList() {
    TArray<FMythicCharacterMetadata> Result;

    // Read again: another game instance in this process may have changed the list.
    CharacterManifest = ReadManifest();
    if (CharacterManifest) {
        CharacterManifest->CharacterSlots.GenerateValueArray(Result);
    }

    Result.Sort([](const FMythicCharacterMetadata &A, const FMythicCharacterMetadata &B) {
        return A.LastPlayed > B.LastPlayed;
    });

    return Result;
}

FString UMythicSaveGameSubsystem::CreateNewCharacter(const FString &DisplayName, const FString &ClassName, bool bHardcore, const FString &ExplicitCharacterID) {
    const FString NewSlotName = ExplicitCharacterID.IsEmpty() ? FGuid::NewGuid().ToString() : SanitizeSlotName(ExplicitCharacterID);

    FMythicCharacterMetadata NewChar;
    UMythicSaveGame *NewSave = MakeNewCharacter(NewSlotName, DisplayName, ClassName, bHardcore, NewChar);
    return NewSave && WriteNewCharacter(*NewSave, NewChar, ReadSavedLedgerEpoch(NewSlotName)) ? NewSlotName : FString();
}

UMythicSaveGame *UMythicSaveGameSubsystem::MakeNewCharacter(const FString &SafeSlotName, const FString &DisplayName,
                                                            const FString &ClassName, const bool bHardcore,
                                                            FMythicCharacterMetadata &OutCharacter) {
    OutCharacter = FMythicCharacterMetadata();
    OutCharacter.CharacterID = SafeSlotName;
    OutCharacter.DisplayName =
        DisplayName.IsEmpty() ? GetDefault<UMythicSessionSettings>()->UnnamedPlayerName.ToString() : DisplayName;
    OutCharacter.ClassName = ClassName;
    OutCharacter.bIsHardcore = bHardcore;
    OutCharacter.Level = 1;
    OutCharacter.LastPlayed = FDateTime::Now();

    UMythicSaveGame *NewSave = Cast<UMythicSaveGame>(UGameplayStatics::CreateSaveGameObject(UMythicSaveGame::StaticClass()));
    if (NewSave) {
        NewSave->SaveSlotName = SafeSlotName;
        NewSave->CreationTime = OutCharacter.LastPlayed;
        NewSave->CharacterData.CharacterID = SafeSlotName;
        NewSave->CharacterData.CharacterName = OutCharacter.DisplayName;
        NewSave->CharacterData.DataVersion = CurrentCharacterSaveVersion;
        do {
            NewSave->CharacterData.PlayerEntityId =
                FMythicEntityId::FromAuthorityGuid(
                    EMythicEntityDomain::PlayerCharacter,
                    FGuid::NewGuid());
        } while (!NewSave->CharacterData.PlayerEntityId.IsValid());
        do {
            NewSave->CharacterData.HarvestReceiptLedger.LedgerEpoch =
                FGuid::NewGuid();
        } while (!NewSave->CharacterData.HarvestReceiptLedger.LedgerEpoch.IsValid());
        do {
            NewSave->CharacterData.HarvestItemEscrow.EscrowEpoch =
                FGuid::NewGuid();
        } while (!NewSave->CharacterData.HarvestItemEscrow.EscrowEpoch.IsValid());
        NewSave->CharacterData.HarvestItemEscrow.EscrowRevision = 1;
    }
    return NewSave;
}

bool UMythicSaveGameSubsystem::WriteNewCharacter(UMythicSaveGame &Save, const FMythicCharacterMetadata &Character,
                                                 const FGuid &OverwrittenLedgerEpoch) {
    const FString &SafeSlotName = Character.CharacterID;
    // Retired before the save is written, so a crash between the writes leaves a retired save that is replaced again on
    // load, never a new lineage that a world on disk refuses.
    if (!RetireHarvestLineages(SafeSlotName, OverwrittenLedgerEpoch)) {
        return false;
    }
    if (!WriteSlot(Save, SafeSlotName)) {
        UE_LOG(MythSaveLoad, Error, TEXT("WriteNewCharacter: could not write the new character to %s"), *SafeSlotName);
        return false;
    }
    UpdateManifestInternal(Character);
    return true;
}

bool UMythicSaveGameSubsystem::RetireHarvestLineages(const FString &SafeSlotName, const FGuid &OverwrittenLedgerEpoch) {
    UWorld *World = GetWorld();
    UMythicHarvestRewardOutboxSubsystem *HarvestOutbox =
        World ? World->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>() : nullptr;
    TArray<FGuid, TInlineAllocator<2>> Retiring;
    for (const FGuid &LedgerEpoch : {OverwrittenLedgerEpoch,
                                     HarvestOutbox ? HarvestOutbox->FindContributorLedgerEpoch(SafeSlotName) : FGuid()}) {
        if (LedgerEpoch.IsValid() && !IsRetiredHarvestLineage(SafeSlotName, LedgerEpoch)) {
            Retiring.AddUnique(LedgerEpoch);
        }
    }
    if (!Retiring.IsEmpty() && !ChangeManifest([&SafeSlotName, &Retiring](UMythicSaveGameManifest &Manifest) {
            FMythicRetiredHarvestLineages &Retired = Manifest.RetiredHarvestLineages.FindOrAdd(SafeSlotName);
            for (const FGuid &LedgerEpoch : Retiring) {
                Retired.LedgerEpochs.AddUnique(LedgerEpoch);
            }
        })) {
        return false;
    }

    if (HarvestOutbox) {
        FGuid DroppedLedgerEpoch;
        HarvestOutbox->RetireContributorLineage(SafeSlotName, DroppedLedgerEpoch);
    }
    return true;
}

void UMythicSaveGameSubsystem::StripRetiredHarvestLineages(FMythicHarvestRewardOutboxSaveV1 &Outbox) {
    const UMythicSaveGameManifest *Manifest = GetManifest();
    if (!Manifest) {
        return;
    }
    for (const TPair<FString, FMythicRetiredHarvestLineages> &Retired : Manifest->RetiredHarvestLineages) {
        if (UMythicHarvestRewardOutboxSubsystem::StripRetiredContributorLineage(
                Outbox, Retired.Key, Retired.Value.LedgerEpochs)) {
            UE_LOG(MythSaveLoad, Log, TEXT("StripRetiredHarvestLineages: dropped the retired harvest lineage of %s"),
                   *Retired.Key);
        }
    }
}

bool UMythicSaveGameSubsystem::IsRetiredHarvestLineage(const FString &CharacterID, const FGuid &LedgerEpoch) {
    const UMythicSaveGameManifest *Manifest = GetManifest();
    const FMythicRetiredHarvestLineages *Retired =
        Manifest ? Manifest->RetiredHarvestLineages.Find(SanitizeSlotName(CharacterID)) : nullptr;
    return LedgerEpoch.IsValid() && Retired && Retired->LedgerEpochs.Contains(LedgerEpoch);
}

bool UMythicSaveGameSubsystem::DeleteCharacter(const FString &CharacterID) {
    if (CharacterID.IsEmpty()) {
        return false;
    }

    const FString SafeSlot = SanitizeSlotName(CharacterID);
    if (!RetireHarvestLineages(SafeSlot, ReadSavedLedgerEpoch(SafeSlot))) {
        return false;
    }
    FMythicCharacterMetadata Deleted;
    Deleted.CharacterID = SafeSlot;
    UpdateManifestInternal(Deleted, true);

    if (UGameplayStatics::DoesSaveGameExist(SafeSlot, 0)) {
        return UGameplayStatics::DeleteGameInSlot(SafeSlot, 0);
    }

    return true;
}

UMythicSaveGameManifest *UMythicSaveGameSubsystem::GetManifest() {
    if (!CharacterManifest) {
        CharacterManifest = ReadManifest();
    }
    return CharacterManifest;
}

bool UMythicSaveGameSubsystem::ChangeManifest(TFunctionRef<void(UMythicSaveGameManifest &)> Change) {
    UMythicSaveGameManifest *Manifest = ReadManifest();
    if (!Manifest) {
        return false;
    }
    Change(*Manifest);
    if (!UGameplayStatics::SaveGameToSlot(Manifest, ManifestSlotName(), 0)) {
        UE_LOG(MythSaveLoad, Error, TEXT("ChangeManifest: could not write the character manifest"));
        return false;
    }
    CharacterManifest = Manifest;
    return true;
}

void UMythicSaveGameSubsystem::UpdateManifestInternal(const FMythicCharacterMetadata &Metadata, bool bRemove) {
    ChangeManifest([&Metadata, bRemove](UMythicSaveGameManifest &Manifest) {
        if (bRemove) {
            Manifest.CharacterSlots.Remove(Metadata.CharacterID);
        }
        else {
            Manifest.CharacterSlots.Add(Metadata.CharacterID, Metadata);
        }
    });
}
