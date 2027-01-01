#include "MythicSaveGameSubsystem.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/LocalPlayer.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/Regex.h"
#include "Internationalization/TextChar.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "Mythic/Subsystem/SaveSystem/MythicSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/CoreDelegates.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/FileManager.h"
#include "Async/Async.h"
#include "Async/ManualResetEvent.h"
#include "PlatformFeatures.h"
#include "SaveGameSystem.h"

#include "Mythic/Mythic.h"
#include "Mythic/GameModes/GameState/MythicGameState.h"
#include "Mythic/Player/MythicPlayerState.h"
#include "GameFramework/OnlineReplStructs.h"
#include "OnlineSubsystemNames.h"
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
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Engine/World.h"
#include "Serialization/MemoryReader.h"
#include "Settings/MythicSessionSettings.h"
#include "Settings/MythicPersistenceSettings.h"
#include "GameMapsSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
    bool IsCheckpointFilename(const FString &Slot) {
        FString Id, Number;
        FGuid Deployment;
        return Slot.Split(TEXT("_"), &Id, &Number)
            && FGuid::ParseExact(Id, EGuidFormats::Digits, Deployment) && Number.IsNumeric();
    }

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
        auto *System = IPlatformFeaturesModule::Get().GetSaveGameSystem();
        if (!System) return nullptr;
        const auto Status = System->DoesSaveGameExistWithResult(*ManifestSlotName(), 0);
        if (Status == ISaveGameSystem::ESaveExistsResult::DoesNotExist) {
            return Cast<UMythicSaveGameManifest>(UGameplayStatics::CreateSaveGameObject(UMythicSaveGameManifest::StaticClass()));
        }
        // A failed read must never turn a later save into an empty replacement roster.
        if (Status != ISaveGameSystem::ESaveExistsResult::OK) return nullptr;
        return Cast<UMythicSaveGameManifest>(UGameplayStatics::LoadGameFromSlot(ManifestSlotName(), 0));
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
    bShuttingDown = false;
    WatchForExit();
}

void UMythicSaveGameSubsystem::Deinitialize() {
    bShuttingDown = true;
    if (UWorld *World = AuthorityWorld.Get()) EndAuthorityWorld(*World);
    const double Deadline = FPlatformTime::Seconds() + UMythicPersistenceSettings::Get().LeaveTimeoutSeconds;
    while (!InFlightSaveSlots.IsEmpty() && FPlatformTime::Seconds() < Deadline) PumpWrites();
    StopWatchingForExit();
    Super::Deinitialize();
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

void UMythicSaveGameSubsystem::ChargeGather(uint64 Start) {
    CaptureBudget.Charge(GFrameCounter, FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - Start));
}

void UMythicSaveGameSubsystem::StartSlotWrite(
    UMythicSaveGame &Save, const FString &Slot, TSharedPtr<FMythicLivingWorldCapture> Living) {
    check(IsInGameThread());
    check(InFlightSaveSlots.Contains(Slot));
    if (Living) {
        auto &Write = WorldWrites.FindChecked(Slot);
        if (Save.CheckpointNumber) {
            const uint64 Count = FMath::Max(1, UMythicPersistenceSettings::Get().AutosaveHistoryCount);
            Write.RetireFrom = History.Oldest;
            Write.Next.Latest = Save.CheckpointNumber;
            Write.Next.LatestDeliveries = Save.WorldData.HarvestRewardOutbox.SnapshotSequence;
            Write.Next.FallbackDeliveries = History.LatestDeliveries;
            Write.Next.Oldest = FMath::Max(History.Oldest, Save.CheckpointNumber - FMath::Min(Count, History.Latest));
        }
    }
    PendingCaptures.Add(FSlotCapture{TStrongObjectPtr<UMythicSaveGame>(&Save), MoveTemp(Living), Slot, GFrameCounter});
    DrainCaptures(false);
}

void UMythicSaveGameSubsystem::DrainCaptures(bool bFlush) {
    if (bCapturing) return;
    TGuardValue<bool> Guard(bCapturing, true);
    const double BudgetMs = UMythicPersistenceSettings::Get().GatherBudgetMs;
    while (!PendingCaptures.IsEmpty()) {
        // Let one older request through even if gathering consumes the entire frame budget.
        if (!bFlush && !CaptureBudget.CanStart(GFrameCounter, PendingCaptures.First().Frame, BudgetMs)) break;
        CaptureBudget.Started(GFrameCounter);
        FSlotCapture Request = PendingCaptures.PopFrontValue();
        CaptureSlot(MoveTemp(Request));
    }
    if (!PendingCaptures.IsEmpty() && !CaptureHandle.IsValid()) {
        CaptureHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &ThisClass::DrainCaptures, false);
    } else if (PendingCaptures.IsEmpty() && CaptureHandle.IsValid()) {
        FCoreDelegates::OnEndFrame.Remove(CaptureHandle);
        CaptureHandle.Reset();
    }
}

void UMythicSaveGameSubsystem::PumpWrites() {
    DrainCaptures(true);
    while (!PendingSeals.IsEmpty()) {
        const FString Slot = PendingSeals.CreateConstIterator().Key();
        const FSlotSeal Seal = PendingSeals.FindChecked(Slot);
        Seal.Worker.Wait();
        SubmitSealedSlot(Slot, Seal.Bytes);
    }
    // The platform reports a finished write through the core ticker.
    FTSTicker::GetCoreTicker().Tick(0.f);
    FPlatformProcess::YieldThread();
}

void UMythicSaveGameSubsystem::CaptureSlot(FSlotCapture &&Request) {
    UMythicSaveGame &Save = *Request.Save.Get();
    const FString &Slot = Request.Slot;
    auto Bytes = MakeShared<TArray<uint8>>();
    const uint64 Start = FPlatformTime::Cycles64();
    const bool bCaptured = Save.CaptureArchive(*Bytes);
    ChargeGather(Start);
    if (!bCaptured) {
        HandleAsyncSaveFinished(Slot, 0, false);
        return;
    }
    // Once the archive owns its bytes, move the matching evidence directly into the pending receipt.
    if (auto *CharacterSave = InFlightCharacterSaves.Find(Slot)) {
        CharacterSave->CapturedAppearance = MoveTemp(Save.CharacterData.AppearanceStamp);
        CharacterSave->CapturedHarvestReceipts = MoveTemp(Save.CharacterData.HarvestReceiptLedger);
        CharacterSave->CapturedHarvestItemEscrow = MoveTemp(Save.CharacterData.HarvestItemEscrow);
    } else {
        WorldWrites.FindChecked(Slot).Outbox = MoveTemp(Save.WorldData.HarvestRewardOutbox);
    }
    auto &Pending = PendingSeals.Add(Slot);
    Pending.Bytes = Bytes;
    Pending.Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION,
        [Bytes, Living = MoveTemp(Request.Living), Weak = TWeakObjectPtr<ThisClass>(this), Slot]() {
            if (!UMythicSaveGame::SerializeFrame(*Bytes, Living.Get())) Bytes->Reset();
            AsyncTask(ENamedThreads::GameThread, [Weak, Slot, Bytes]() {
                if (auto *Owner = Weak.Get()) Owner->SubmitSealedSlot(Slot, Bytes);
            });
        });
}

void UMythicSaveGameSubsystem::SubmitSealedSlot(const FString &Slot, const TSharedPtr<TArray<uint8>> &Expected) {
    check(IsInGameThread());
    // A shutdown drain may already have submitted this generation and started a later save of the same slot.
    const FSlotSeal *Current = PendingSeals.Find(Slot);
    if (!Current || Current->Bytes != Expected) return;
    FSlotSeal Pending;
    if (!PendingSeals.RemoveAndCopyValue(Slot, Pending)) return;
    ISaveGameSystem *System = IPlatformFeaturesModule::Get().GetSaveGameSystem();
    if (!System || Pending.Bytes->IsEmpty()) {
        HandleAsyncSaveFinished(Slot, 0, false);
        return;
    }
    if (const auto *Write = WorldWrites.Find(Slot); Write && Write->Next.Latest) {
        WriteCheckpoint(Slot, Pending.Bytes.ToSharedRef());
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
    FGuid *OutOperationId, FGuid RequiredCheckpoint) {
    if (OutOperationId) OutOperationId->Invalidate();
    auto RefuseSave = [&CharacterID, &Completion]() {
        FMythicDurableCharacterSaveResult Result;
        Result.RoutingCharacterId = CharacterID;
        Completion.ExecuteIfBound(Result);
        return false;
    };
    if (bShuttingDown) return RefuseSave();
    if (!IsValid(SourceActor) || !SourceActor->HasAuthority() || SourceActor->GetWorld() != GetWorld() || CharacterID.IsEmpty()) {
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
    const uint64 GatherStart = FPlatformTime::Cycles64();
    bool bCaptured;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_GatherCharacter);
        bCaptured = FSerializedCharacterData::Serialize(SourceActor, Payload);
    }
    ChargeGather(GatherStart);
    if (!bCaptured) {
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
    Queued.RequiredCheckpoint = RequiredCheckpoint;
    if (Completion.IsBound()) {
        Queued.Completions.Add(MoveTemp(Completion));
    }
    Queued.bBroadcastPresentationEvents |= bBroadcastPresentationEvents;
    if (RequiredCheckpoint.IsValid() || InFlightSaveSlots.Contains(SafeSlotName)) {
        return true;
    }
    StartNextQueuedCharacterSave(SafeSlotName);
    return InFlightSaveSlots.Contains(SafeSlotName);
}

void UMythicSaveGameSubsystem::StartNextQueuedCharacterSave(
    const FString &SafeSlotName) {
    if (InFlightSaveSlots.Contains(SafeSlotName)) return;
    const FQueuedCharacterSave *Waiting = QueuedCharacterSaves.Find(SafeSlotName);
    if (!Waiting || Waiting->RequiredCheckpoint.IsValid()) return;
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
    // Presentation callbacks may synchronously queue another save or a handover.
    InFlightSaveSlots.Add(SafeSlotName);
    FInFlightCharacterSave InFlight;
    InFlight.OperationId = OperationId;
    InFlight.Completions = MoveTemp(Request.Completions);
    InFlight.bBroadcastPresentationEvents =
        Request.bBroadcastPresentationEvents;
    InFlightCharacterSaves.Add(SafeSlotName, MoveTemp(InFlight));

    if (Request.bBroadcastPresentationEvents && !bShuttingDown) {
        OnSaveGameActionStarted.Broadcast(SafeSlotName);
    }

    UMythicSaveGame *SaveObj = Cast<UMythicSaveGame>(
        UGameplayStatics::CreateSaveGameObject(
            UMythicSaveGame::StaticClass()));
    if (!SaveObj) {
        HandleAsyncSaveFinished(SafeSlotName, 0, false);
        return false;
    }
    SaveObj->CharacterData = MoveTemp(Request.Payload);
    SaveObj->SaveSlotName = SafeSlotName;
    SaveObj->CreationTime = FDateTime::Now();

    StartSlotWrite(*SaveObj, SafeSlotName);
    return true;
}

void UMythicSaveGameSubsystem::LoadCharacter(AActor *TargetActor, const FString &CharacterID) {
    RequestCharacterLoad(TargetActor, CharacterID, FMythicCharacterLoadComplete());
}

bool UMythicSaveGameSubsystem::RequestCharacterLoad(AActor *TargetActor, const FString &CharacterID,
                                                    FMythicCharacterLoadComplete Completion) {
    if (bShuttingDown) {
        Completion.ExecuteIfBound(EMythicCharacterLoadResult::Failed);
        return false;
    }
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
    if (!bShuttingDown && Pending && !Pending->bReading && !InFlightSaveSlots.Contains(SafeSlotName)
        && !QueuedCharacterSaves.Contains(SafeSlotName) && !CharacterSlotClaims.IsHandingOver(SafeSlotName)) {
        StartCharacterLoad(SafeSlotName);
    }
}

void UMythicSaveGameSubsystem::StartCharacterLoad(const FString &SafeSlotName) {
    PendingCharacterLoads.FindChecked(SafeSlotName).bReading = true;
    // The starter weapon needs the active affix rules even when login beats item prewarming.
    auto* Registry = GetGameInstance()->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    if (!Registry) {
        FinishCharacterLoad(SafeSlotName, EMythicCharacterLoadResult::Failed);
        return;
    }
    Registry->RequestActiveRulesetAsync(FOnMythicItemizationDataReady::CreateWeakLambda(this,
        [this, SafeSlotName](bool bReady) {
            const auto* Pending = PendingCharacterLoads.Find(SafeSlotName);
            if (bShuttingDown || !Pending) return;
            if (!bReady || !Pending->TargetActor.IsValid()) {
                FinishCharacterLoad(SafeSlotName, EMythicCharacterLoadResult::Failed);
                return;
            }
            ReadSlotAsync(SafeSlotName, FAsyncLoadGameFromSlotDelegate::CreateUObject(
                this, &UMythicSaveGameSubsystem::HandleAsyncLoadFinished));
        }));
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
    // A selected file could change between the title check and travel. Never silently replace that player's choice.
    const auto *State = Cast<APlayerState>(Pending.TargetActor.Get());
    const auto *Controller = State ? State->GetPlayerController() : nullptr;
    if (Controller && Controller->GetLocalPlayer() && Manifest && Manifest->SelectedCharacters.FindKey(SlotName)) {
        UE_LOG(MythSaveLoad, Warning, TEXT("Local character changed before travel. Keeping %s (%s)"), *SlotName, *Reason);
        return false;
    }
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

bool UMythicSaveGameSubsystem::HasVisibleSaveActivity() const {
    if (!WorldWrites.IsEmpty() || !PendingWorldLoadSlots.IsEmpty() || !PendingCharacterLoads.IsEmpty()) return true;
    for (const auto &Entry : InFlightCharacterSaves) {
        if (Entry.Value.bBroadcastPresentationEvents) return true;
    }
    return false;
}

void UMythicSaveGameSubsystem::HandleAsyncSaveFinished(const FString &SlotName, const int32 UserIndex, bool bSuccess) {
    if (!InFlightSaveSlots.Remove(SlotName)) return;
    UE_LOG(MythSaveLoad, Log, TEXT("Async Save Finished for %s: %s"), *SlotName, bSuccess ? TEXT("Success") : TEXT("Failed"));
    ON_SCOPE_EXIT { if (Leaving && !bSuccess) Leaving->bFailed |= Leaving->bCaptured; };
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
    FWorldWrite Write;
    WorldWrites.RemoveAndCopyValue(SlotName, Write);
    UWorld *World = Write.Source.Get();
    const bool bCurrent = World && World == GetWorld() && Write.SourceSequence == RestoreSequence;
    if (bSuccess && World && Write.Next.Latest && AuthorityWorld.Get() == World && AuthoritySlot == SlotName) {
        History = Write.Next;
        // Another world may have loaded while the save was in flight.
        if (!bCurrent) History.LatestDeliveries = History.FallbackDeliveries = 0;
    }
    if (bSuccess && bCurrent && !bShuttingDown) {
        auto *Outbox = World->GetSubsystem<UMythicHarvestRewardOutboxSubsystem>();
        FName Diagnostic;
        if (!Outbox
            || !Outbox->MarkWorldSnapshotDurable(
                Write.Outbox, Diagnostic)) {
            // Keep the disk generation but do not retire character escrow against a rejected outbox.
            if (Write.Next.Latest && AuthoritySlot == SlotName) History.LatestDeliveries = History.FallbackDeliveries = 0;
            bSuccess = false;
            UE_LOG(MythSaveLoad, Error,
                   TEXT("Durable world harvest-outbox boundary rejected for %s: %s"),
                   *SlotName, *Diagnostic.ToString());
        }
    }
    FinishCheckpoint(Write, bSuccess && (bCurrent || (bShuttingDown && Write.SourceSequence == RestoreSequence)));
    if (PendingWorldLoadSlots.Remove(SlotName) && !bShuttingDown) {
        RestoringWorld.Reset();
        StartWorldRead(SlotName);
    }
    OnSaveGameActionFinished.Broadcast(SlotName, bSuccess);
    StartNextQueuedCharacterSave(SlotName);
    if (bCurrent && SlotName == AuthoritySlot) CheckpointDepartures();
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

    // Commit the actual stacks and the receipt together before anyone can sell or transfer a first-login item.
    auto *Player = FSerializedCharacterData::ResolveCharacterPlayer(TargetActor);
    if (SaveObj->CharacterData.bStartingLoadoutPending && Player && Player->GetEquipmentInventory()) {
        if (!SaveObj->CharacterData.CaptureInventories(Player) ||
            SaveObj->CharacterData.Inventories.IsEmpty() || !WriteSlot(*SaveObj, SlotName)) {
            FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
            return;
        }
    }

    // Character grants, gear and identity must exist before the character can resume this world's stamped gauges and effects.
    if (Player) {
        auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Player->GetWorld());
        if (Living && !Living->RestorePlayerCondition(*Player)) {
            FinishCharacterLoad(SlotName, EMythicCharacterLoadResult::Failed);
            return;
        }
    }

    // Persistence readiness below can ask for a durable save of this character straight away.
    CharacterSlotClaims.EndLoad(SlotName, true);

    if (Player) Player->SetPersistentCharacterId(SlotName);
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

bool UMythicSaveGameSubsystem::HasAccount(const FUniqueNetIdRepl &Id) {
    return Id.IsValid() && Id.GetType() != NULL_SUBSYSTEM;
}

FString UMythicSaveGameSubsystem::ResolveLocalProfile(const FUniqueNetIdRepl &Account, int32 PlayerIndex) {
    if (HasAccount(Account)) return ResolveAccountCharacterSlot(Account.ToString());
    return PlayerIndex >= 0 ? FString::Printf(TEXT("GuestCharacter_%d"), PlayerIndex) : FString();
}

FString UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(const FGuid &VerifiedProfile) {
    return VerifiedProfile.IsValid() ? FString::Printf(TEXT("GuestCharacter_%s"), *VerifiedProfile.ToString()) : FString();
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
    const APlayerController *Player = PlayerState->GetPlayerController();
    if (const ULocalPlayer *Local = Player ? Player->GetLocalPlayer() : nullptr) {
        return ResolveLocalProfile(NetId, Local->GetLocalPlayerIndex());
    }
    return HasAccount(NetId) ? ResolveAccountCharacterSlot(NetId.ToString()) : FString();
}

namespace {
FString LocalCharacterProfile(const APlayerController &Controller) {
    const ULocalPlayer *Local = Controller.GetLocalPlayer();
    if (!Local || !Controller.IsLocalController() || Controller.GetNetMode() == NM_Client) return {};
    const FUniqueNetIdRepl Account = Local->GetPreferredUniqueNetId();
    if (Account.IsValid()) return UMythicSaveGameSubsystem::ResolveLocalProfile(Account, Local->GetLocalPlayerIndex());
    return UMythicSaveGameSubsystem::ResolveCharacterSlot(Controller.PlayerState, FMythicCharacterSlotClaims());
}
}

bool UMythicSaveGameSubsystem::CanLiveInRoster(const UMythicSaveGameManifest &Manifest, const FString &Profile,
                                               const FString &CharacterId) {
    if (Profile.IsEmpty() || CharacterId.IsEmpty()) return false;
    const auto *Entry = Manifest.CharacterSlots.Find(CharacterId);
    return Entry && Entry->CharacterID == CharacterId &&
        (Entry->LocalProfile.IsEmpty() ? CharacterId == Profile : Entry->LocalProfile == Profile);
}

TArray<FMythicCharacterMetadata> UMythicSaveGameSubsystem::GetLocalCharacters(const APlayerController &Controller) {
    const FString Profile = LocalCharacterProfile(Controller);
    auto Characters = GetCharacterList();
    Characters.RemoveAll([this, &Profile](const FMythicCharacterMetadata &Entry) {
        return !CharacterManifest || !CanLiveInRoster(*CharacterManifest, Profile, Entry.CharacterID);
    });
    return Characters;
}

FString UMythicSaveGameSubsystem::GetLocalSelection(const APlayerController &Controller) {
    const FString Profile = LocalCharacterProfile(Controller);
    const auto *Manifest = GetManifest();
    if (!Manifest || Profile.IsEmpty()) return {};
    const FString Selected = Manifest->SelectedCharacters.FindRef(Profile);
    if (CanLiveInRoster(*Manifest, Profile, Selected)) return Selected;
    return CanLiveInRoster(*Manifest, Profile, Profile) ? Profile : FString();
}

EMythicRosterState UMythicSaveGameSubsystem::InspectCharacter(const FString &Slot, const UMythicSaveGame *Save) {
    if (!Save || Slot.IsEmpty() || Save->SaveSlotName != Slot || Save->CharacterData.CharacterID != Slot) {
        return EMythicRosterState::Unavailable;
    }
    if (Save->CharacterData.DataVersion < CurrentCharacterSaveVersion) return EMythicRosterState::Older;
    if (Save->CharacterData.DataVersion > CurrentCharacterSaveVersion) return EMythicRosterState::Newer;
    FString Reason;
    return ValidateCharacterSchema(Save->CharacterData, Reason) ? EMythicRosterState::Ready : EMythicRosterState::Unavailable;
}

void UMythicSaveGameSubsystem::CheckLocalCharacter(const APlayerController &Controller, const FString &CharacterId,
                                                   FMythicRosterChecked Complete) {
    const auto *Manifest = GetManifest();
    if (!Manifest || !CanLiveInRoster(*Manifest, LocalCharacterProfile(Controller), CharacterId)
        || Manifest->CharacterSlots.FindChecked(CharacterId).bIsDead || SanitizeSlotName(CharacterId) != CharacterId) {
        Complete.ExecuteIfBound(EMythicRosterState::Unavailable, FMythicFirstVisit());
        return;
    }

    ReadSlotAsync(CharacterId, FAsyncLoadGameFromSlotDelegate::CreateWeakLambda(this,
        [this, Complete = MoveTemp(Complete)](const FString &Slot, int32, USaveGame *Object) {
            if (bShuttingDown || !Complete.IsBound()) return;
            const auto *Save = Cast<UMythicSaveGame>(Object);
            auto State = InspectCharacter(Slot, Save);
            if (State == EMythicRosterState::Ready && IsRetiredHarvestLineage(Slot, Save->CharacterData.HarvestReceiptLedger.LedgerEpoch)) {
                State = EMythicRosterState::Unavailable;
            }
            FMythicFirstVisit Visit;
            if (State == EMythicRosterState::Ready) {
                Visit.DisplayName = Save->CharacterData.CharacterName;
                if (Visit.DisplayName.IsEmpty() && CharacterManifest) {
                    if (const auto *Entry = CharacterManifest->CharacterSlots.Find(Slot)) Visit.DisplayName = Entry->DisplayName;
                }
                if (Save->CharacterData.bHasAppearanceRecipe) Visit.Look = Save->CharacterData.AppearanceRecipe;
                else if (const auto *Catalog = UMythicAppearanceCatalog::Get()) Visit.Look = Catalog->DefaultRecipe;
            }
            Complete.Execute(State, Visit);
        }));
}

bool UMythicSaveGameSubsystem::SelectLocalCharacter(const APlayerController &Controller, const FString &CharacterId) {
    if (HasWorldToSave()) return false;
    const FString Profile = LocalCharacterProfile(Controller);
    bool bFound = false;
    const bool bWritten = ChangeManifest([&](UMythicSaveGameManifest &Manifest) {
        if (!CanLiveInRoster(Manifest, Profile, CharacterId)) return;
        const FMythicCharacterMetadata &Entry = Manifest.CharacterSlots.FindChecked(CharacterId);
        if (Entry.bIsDead || !UGameplayStatics::DoesSaveGameExist(CharacterId, 0)) return;
        Manifest.SelectedCharacters.Add(Profile, CharacterId);
        bFound = true;
    });
    return bWritten && bFound;
}

FText UMythicSaveGameSubsystem::RosterReadError() {
    return NSLOCTEXT("Mythic", "RosterReadError", "Couldn’t read saved characters.");
}

FText UMythicSaveGameSubsystem::LocalNameError(const FString &Name) {
    // Joining letters is part of spelling in some scripts. Direction and line breaks belong to the label.
    constexpr UTF32CHAR NonJoiner = U'\u200c';
    constexpr UTF32CHAR Joiner = U'\u200d';
    static const FRegexPattern Visible(TEXT("[^\\p{Default_Ignorable_Code_Point}\\p{Z}\\p{M}\\p{C}]"));
    for (int32 Offset = 0; Offset < Name.Len();) {
        int32 Width = 0;
        const UTF32CHAR Ch = FTextChar::GetCodepoint(*Name + Offset, &Width);
        if (!Width || (FTextChar::IsControl(Ch) && Ch != Joiner && Ch != NonJoiner)) {
            return NSLOCTEXT("Mythic", "RosterNameControl", "Remove tabs, line breaks and other control characters.");
        }
        Offset += Width;
    }
    const FString Clean = Name.TrimStartAndEnd();
    FRegexMatcher Ink(Visible, Clean);
    if (Clean.IsEmpty() || (Ink.IsValid() && !Ink.FindNext())) {
        return NSLOCTEXT("Mythic", "RosterNameEmpty", "Choose a name.");
    }

    const int32 Limit = UMythicPersistenceSettings::Get().MaxCharacterNameLength;
    if (Clean.Len() > Limit) {
        // A letter and its combining accents occupy a single place in the name.
        const auto Characters = FBreakIterator::CreateCharacterBoundaryIterator();
        Characters->SetStringRef(Clean);
        Characters->ResetToBeginning();
        int32 Count = 0;
        while (Characters->MoveToNext() != INDEX_NONE) {
            if (++Count > Limit) {
                return FText::Format(NSLOCTEXT("Mythic", "RosterNameLength", "Choose a name up to {0} characters long."),
                                     FText::AsNumber(Limit));
            }
        }
    }
    return FText::GetEmpty();
}

bool UMythicSaveGameSubsystem::CreateLocalCharacter(const APlayerController &Controller, const FString &Name,
                                                     const FMythicAppearanceRecipe &Look, FText &Error) {
    const auto &Settings = UMythicPersistenceSettings::Get();
    const FString Profile = LocalCharacterProfile(Controller);
    if (Profile.IsEmpty() || HasWorldToSave()) {
        Error = NSLOCTEXT("Mythic", "RosterUnavailable", "Return to the title to create a character.");
        return false;
    }
    if (GetLocalCharacters(Controller).Num() >= Settings.LocalCharacterSlots) {
        Error = NSLOCTEXT("Mythic", "RosterFull", "All character slots are in use.");
        return false;
    }
    if (!HasReadableRoster()) {
        Error = RosterReadError();
        return false;
    }
    return StartCharacter(FGuid::NewGuid().ToString(EGuidFormats::Digits), Profile, Name, Look, Error);
}

bool UMythicSaveGameSubsystem::CreateVisitor(const FString &Slot, const FMythicFirstVisit &Visit, FText &Error) {
    if (Slot.IsEmpty() || SanitizeSlotName(Slot) != Slot) return false;
    return StartCharacter(Slot, FString(), Visit.DisplayName, Visit.Look, Error);
}

bool UMythicSaveGameSubsystem::StartCharacter(const FString &Slot, const FString &Profile, const FString &Name,
                                              const FMythicAppearanceRecipe &Look, FText &Error) {
    Error = LocalNameError(Name);
    if (!Error.IsEmpty()) return false;
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    FMythicAppearancePublicState Outfit;
    if (!Catalog || !Catalog->ValidatePersonalChange(Catalog->DefaultRecipe, Look) || !Catalog->ResolveOutfit(Look, {}, Outfit)) {
        Error = NSLOCTEXT("Mythic", "RosterUnavailableLook", "This look is unavailable. Choose another.");
        return false;
    }
    FMythicCharacterMetadata Entry;
    UMythicSaveGame *Save = MakeNewCharacter(Slot, Name.TrimStartAndEnd(), FString(), false, Entry);
    Entry.LocalProfile = Profile;
    if (Save) {
        Save->CharacterData.AppearanceRecipe = Look;
        Save->CharacterData.bHasAppearanceRecipe = true;
    }
    if (!Save || UGameplayStatics::DoesSaveGameExist(Slot, 0) || !WriteNewCharacter(*Save, Entry, FGuid())) {
        Error = NSLOCTEXT("Mythic", "RosterWriteFailed", "Could not save this character. Check free space and try again.");
        return false;
    }
    return true;
}

bool UMythicSaveGameSubsystem::DeleteLocalCharacter(const APlayerController &Controller, const FString &CharacterId) {
    if (HasWorldToSave()) return false;
    const FString Profile = LocalCharacterProfile(Controller);
    CharacterManifest = ReadManifest();
    return CharacterManifest && CanLiveInRoster(*CharacterManifest, Profile, CharacterId)
        && DeleteCharacter(CharacterId);
}

FString UMythicSaveGameSubsystem::ResolveCharacterSlotForPlayer(const APlayerState *PlayerState) const {
    const FString Existing = ResolveCharacterSlot(PlayerState, CharacterSlotClaims);
    const APlayerController *Player = PlayerState ? PlayerState->GetPlayerController() : nullptr;
    if (!Player || !Player->GetLocalPlayer() || !CharacterManifest) return Existing;
    if (const auto *State = Cast<AMythicPlayerState>(PlayerState); State && !State->GetPersistentCharacterId().IsEmpty()) {
        return Existing;
    }
    if (!CharacterSlotClaims.FindSlotHeldBy(PlayerState).IsEmpty()) return Existing;
    const FString Profile = LocalCharacterProfile(*Player);
    const FString Chosen = CharacterManifest->SelectedCharacters.FindRef(Profile);
    return CanLiveInRoster(*CharacterManifest, Profile, Chosen) ? Chosen : Existing;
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
    const auto *State = FSerializedCharacterData::ResolveCharacterPlayer(Player);
    if (State && CharacterSlotClaims.IsLoadedBy(SafeSlotName, State)) {
        auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(State->GetWorld());
        if (Living && Living->DetachPlayerCondition(*State) && State->GetWorld() == AuthorityWorld.Get()) bPendingDeparture = true;
    }
    CharacterSlotClaims.Release(SafeSlotName, State);
    CheckpointDepartures();
    StartCharacterLoadWhenReady(SafeSlotName);
}

void UMythicSaveGameSubsystem::CheckpointDepartures() {
    if (!bPendingDeparture || !bAuthorityReady || bShuttingDown || AuthorityWorld.Get() != GetWorld()
        || InFlightSaveSlots.Contains(AuthoritySlot) || !PendingWorldLoadSlots.IsEmpty()) return;
    // Several players can leave while the previous write seals. One later sample includes every detached row.
    bPendingDeparture = false;
    SaveWorld(AuthoritySlot);
}

bool UMythicSaveGameSubsystem::TryResolveAuthorityWorldSlot(const UWorld &World, FString &OutSlotName) {
    return ResolveWorldSlot(World.GetNetMode(), World.GetPackage()->GetFName(), FCommandLine::Get(), OutSlotName);
}

bool UMythicSaveGameSubsystem::ResolveWorldSlot(ENetMode Mode, FName Map, const TCHAR *Options, FString &OutSlotName) {
    OutSlotName.Reset();
    if (Mode == NM_Client) return false;

    const auto &Settings = UMythicPersistenceSettings::Get();
    FString Slot;
    if (FParse::Value(Options, TEXT("MythicWorldSlot="), Slot)) {
        Slot.TrimStartAndEndInline();
    } else if (FParse::Param(Options, TEXT("MythicUseDebugWorld"))) {
#if UE_BUILD_SHIPPING
        return false;
#else
        Slot = Settings.DebugWorldSlot;
#endif
    } else {
        if ((Mode != NM_Standalone && Mode != NM_ListenServer) || !Settings.LocalWorldId.IsValid()) return false;
        const FSoftObjectPath PlayMap(UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Server));
        // The menu, editor preview worlds and transient test levels cannot claim the player's campaign.
        if (PlayMap.IsNull() || Map != PlayMap.GetLongPackageFName()) return false;
        Slot = Settings.LocalWorldId.ToString(EGuidFormats::Digits);
    }
#if UE_BUILD_SHIPPING
    if (Slot.Equals(Settings.DebugWorldSlot, ESearchCase::IgnoreCase)) return false;
#endif
    // Two deployment names must never collapse onto the same platform file.
    if (Slot.IsEmpty() || SanitizeSlotName(Slot) != Slot || IsCheckpointFilename(Slot)) return false;
    OutSlotName = MoveTemp(Slot);
    return true;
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
    const UMythicLootSettings *HarvestSettings =
        GetDefault<UMythicLootSettings>();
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
    if (!InData.HarvestItemEscrow.BelongsTo(InData.PlayerEntityId)
        || !FMythicHarvestItemEscrowSaveV1::Validate(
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

FString UMythicSaveGameSubsystem::CheckpointSlot(const FString &Slot, uint64 Number) {
    // Derive a bounded, deployment-specific filename even when the authority slot already fills the filename limit.
    const FGuid Deployment = FGuid::NewDeterministicGuid(Slot.ToLower());
    return FString::Printf(TEXT("%s_%llu"), *Deployment.ToString(EGuidFormats::Digits), Number);
}

FString UMythicSaveGameSubsystem::IndexSlot(const FString &Slot, uint64 Number) {
    return (Number & 1u) ? Slot : CheckpointSlot(Slot, 0);
}

bool UMythicSaveGameSubsystem::WorldSlotExists(const FString &Slot) const {
    return UGameplayStatics::DoesSaveGameExist(Slot, 0)
        || (Slot == AuthoritySlot && UGameplayStatics::DoesSaveGameExist(CheckpointSlot(Slot, 0), 0));
}

void UMythicSaveGameSubsystem::WriteCheckpoint(const FString &Slot, TSharedRef<const TArray<uint8>> Bytes) {
    const FWorldWrite &Write = WorldWrites.FindChecked(Slot);
    const FHistory Next = Write.Next;
    auto *Index = NewObject<UMythicSaveGame>();
    Index->SaveSlotName = Slot;
    Index->CheckpointNumber = Next.Latest;
    Index->OldestCheckpoint = Next.Oldest;
    auto Directory = MakeShared<TArray<uint8>>();
    if (!Index->CaptureArchive(*Directory) || !UMythicSaveGame::SealFrame(*Directory, {})) {
        HandleAsyncSaveFinished(Slot, 0, false);
        return;
    }

    // The platform can truncate its target on failure. Never replace the last committed index or its payload.
    ISaveGameSystem *System = IPlatformFeaturesModule::Get().GetSaveGameSystem();
    const auto User = FPlatformMisc::GetPlatformUserForUserIndex(0);
    const FString IndexName = IndexSlot(Slot, Next.Latest);
    System->SaveGameAsync(false, *CheckpointSlot(Slot, Next.Latest), User, Bytes,
        [System, Directory, Slot, IndexName, Previous = Write.RetireFrom, Keep = Next.Oldest,
         Weak = TWeakObjectPtr<ThisClass>(this)](const FString &, FPlatformUserId UserId, bool bSaved) {
            if (!bSaved) {
                if (auto *Owner = Weak.Get()) Owner->HandleAsyncSaveFinished(Slot, 0, false);
                return;
            }
            System->SaveGameAsync(false, *IndexName, UserId, Directory,
                [System, Weak, Slot, Previous, Keep](const FString &, FPlatformUserId Id, bool bCommitted) {
                    if (bCommitted && Previous) {
                        for (uint64 Retired = Previous; Retired < Keep; ++Retired) {
                            System->DeleteGameAsync(false, *CheckpointSlot(Slot, Retired), Id,
                                [](const FString &Name, FPlatformUserId, bool bDeleted) {
                                    if (!bDeleted) UE_LOG(MythSaveLoad, Warning,
                                        TEXT("Could not retire world checkpoint %s"), *Name);
                                });
                        }
                    }
                    if (auto *Owner = Weak.Get()) Owner->HandleAsyncSaveFinished(Slot, 0, bCommitted);
                });
        });
}

bool UMythicSaveGameSubsystem::IsCurrentRestore(uint64 Sequence) const {
    return !bShuttingDown && Sequence == RestoreSequence && RestoringWorld.IsValid() && RestoringWorld.Get() == GetWorld();
}

void UMythicSaveGameSubsystem::ReadWorldCheckpoint(const FString &Slot, uint64 Sequence, FHistory Best, bool bBackup) {
    // Choose the newest checked index by checkpoint sequence. A partial overwrite can't outrank a complete frame.
    FAsyncLoadGameFromSlotDelegate IndexRead;
    IndexRead.BindWeakLambda(this, [this, Slot, Sequence, Best, bBackup](const FString &Key, int32, USaveGame *Object) {
        if (!IsCurrentRestore(Sequence)) return;
        auto *Save = Cast<UMythicSaveGame>(Object);
        FHistory Candidate = Best;
        if (Save && Save->SaveSlotName == Slot && Save->OldestCheckpoint
            && Save->OldestCheckpoint <= Save->CheckpointNumber
            && Save->CheckpointNumber > Best.Latest && Save->CheckpointNumber < MAX_uint64
            && Save->CheckpointNumber - Save->OldestCheckpoint <= MAX_int32
            && IndexSlot(Slot, Save->CheckpointNumber) == Key) {
            Candidate = {Save->CheckpointNumber, Save->OldestCheckpoint};
        }
        if (bBackup) {
            ReadWorldCheckpoint(Slot, Sequence, Candidate, false);
            return;
        }
        if (!Candidate.Latest) {
            const bool bPayload = Save && !Save->OldestCheckpoint && (Save->CheckpointNumber
                ? CheckpointSlot(Save->SaveSlotName, Save->CheckpointNumber) == Slot : Save->SaveSlotName == Slot);
            HandleAsyncWorldLoadFinished(Slot, bPayload ? Save : nullptr, {});
            return;
        }
        FAsyncLoadGameFromSlotDelegate Payload;
        Payload.BindWeakLambda(this, [this, Slot, Sequence, Candidate](const FString &, int32, USaveGame *Frame) {
            if (!IsCurrentRestore(Sequence)) return;
            auto *Data = Cast<UMythicSaveGame>(Frame);
            const bool bMatches = Data && Data->SaveSlotName == Slot && !Data->OldestCheckpoint
                && Data->CheckpointNumber == Candidate.Latest;
            HandleAsyncWorldLoadFinished(Slot, bMatches ? Data : nullptr, Candidate);
        });
        ReadSlotAsync(CheckpointSlot(Slot, Candidate.Latest), Payload);
    });
    ReadSlotAsync(bBackup ? CheckpointSlot(Slot, 0) : Slot, IndexRead);
}

void UMythicSaveGameSubsystem::FinishStartup(const FString &Slot, bool bSuccess) {
    if (Slot != AuthoritySlot || !StartupComplete.IsBound()) return;
    auto Ready = MoveTemp(StartupComplete);
    StartupComplete.Unbind();
    Ready.ExecuteIfBound(bSuccess);
}

void UMythicSaveGameSubsystem::BeginAuthorityWorld(UWorld &World, const FString &Slot, FMythicWorldReady Ready) {
    if (bShuttingDown || &World != GetWorld() || World.GetNetMode() == NM_Client || Slot.IsEmpty() || IsCheckpointFilename(Slot)) {
        Ready.ExecuteIfBound(false);
        return;
    }
    if (UWorld *Previous = AuthorityWorld.Get()) {
        if (Previous == &World) {
            Ready.ExecuteIfBound(bAuthorityReady && AuthoritySlot == Slot);
            return;
        }
        EndAuthorityWorld(*Previous);
    }
    StartupComplete = MoveTemp(Ready);
    AuthorityWorld = &World;
    SavedWorld.Reset();
    AuthoritySlot = SanitizeSlotName(Slot);
    // An outgoing map may still be sealing the first snapshot of this deployment.
    if (WorldWrites.Contains(AuthoritySlot) || WorldSlotExists(AuthoritySlot)) {
        LoadWorld(AuthoritySlot);
    } else {
        bAuthorityReady = true;
        FinishStartup(AuthoritySlot, true);
        ArmAutosave();
    }
}

void UMythicSaveGameSubsystem::EndAuthorityWorld(UWorld &World) {
    if (RestoringWorld.Get() == &World) {
        ++RestoreSequence;
        RestoringWorld.Reset();
        PendingWorldLoadSlots.Reset();
        if (auto *Harvest = World.GetSubsystem<UMythicHarvestWorldSubsystem>()) {
            Harvest->AbortSaveRestore();
        }
    }
    if (AuthorityWorld.Get() == &World) {
        CancelLeaving();
        CancelAutosave();
        StartupComplete.Unbind();
        AuthorityWorld.Reset();
        AuthoritySlot.Reset();
        History = {};
        bAuthorityReady = false;
        bPendingDeparture = false;
    }
}

void UMythicSaveGameSubsystem::CancelAutosave() {
    if (!AutosaveHandle) return;
    if (UWorld *World = AuthorityWorld.Get()) {
        if (auto *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
            Clock->Cancel(AutosaveHandle);
        }
    }
    AutosaveHandle = 0;
}

void UMythicSaveGameSubsystem::ArmAutosave() {
    CancelAutosave();
    UWorld *World = AuthorityWorld.Get();
    const double Interval = UMythicPersistenceSettings::Get().AutosaveIntervalSeconds;
    if (!bAuthorityReady || !World || World != GetWorld() || Interval <= 0.0 || !PendingWorldLoadSlots.IsEmpty()) return;
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return;
    // A time skip needs one checkpoint of the resulting world, regardless of how many intervals elapsed.
    AutosaveDue = Clock->GetWorldTime() + Interval;
    AutosaveHandle = Clock->ScheduleAt(AutosaveDue, FSimpleDelegate::CreateUObject(this, &ThisClass::Autosave));
}

uint64 UMythicSaveGameSubsystem::GetCoveredDeliverySequence(const UWorld &World) const {
    return AuthorityWorld.Get() == &World && bAuthorityReady && PendingWorldLoadSlots.IsEmpty()
        ? History.FallbackDeliveries : 0;
}

float UMythicSaveGameSubsystem::GetAutosaveTimeRemaining() const {
    const UWorld *World = AuthorityWorld.Get();
    if (AutosaveHandle && World) {
        return static_cast<float>(FMath::Max(0.0, AutosaveDue - UMythicClockSubsystem::Now(*World)));
    }
    return -1.0f;
}

void UMythicSaveGameSubsystem::Autosave() {
    AutosaveHandle = 0;
    UWorld *World = AuthorityWorld.Get();
    if (!World || World != GetWorld() || World->GetNetMode() == NM_Client || !PendingWorldLoadSlots.IsEmpty()) return;
    ArmAutosave();
    if (!InFlightSaveSlots.Contains(AuthoritySlot)) Checkpoint();
}

bool UMythicSaveGameSubsystem::Checkpoint() {
    const UWorld *World = AuthorityWorld.Get();
    const FString Slot = AuthoritySlot;
    SaveWorld(Slot);
    FWorldWrite *Write = WorldWrites.Find(Slot);
    const AGameStateBase *State = World->GetGameState();
    if (!Write || Write->Source.Get() != World || !State) return false;

    // Stage this frame's loaded characters in the normal queue. An independent newer save always takes precedence.
    Write->Checkpoint = FGuid::NewGuid();
    const FGuid Stamp = Write->Checkpoint;
    bool bCaptured = true;
    Write->Characters.Reserve(State->PlayerArray.Num());
    for (APlayerState *Player : State->PlayerArray) {
        if (!IsValid(Player)) continue;
        FString Character = CharacterSlotClaims.FindSlotHeldBy(Player);
        if (Character.IsEmpty() || !CharacterSlotClaims.IsLoadedBy(Character, Player)
            || QueuedCharacterSaves.Contains(Character)) continue;
        if (QueueCharacterSave(Player, Character, {}, true, nullptr, Stamp)) {
            WorldWrites.FindChecked(Slot).Characters.Add(MoveTemp(Character));
        } else {
            bCaptured = false;
        }
    }
    return bCaptured;
}

bool UMythicSaveGameSubsystem::HasWorldToSave() const {
    const UWorld *World = AuthorityWorld.Get();
    return World && World == GetWorld() && bAuthorityReady;
}

void UMythicSaveGameSubsystem::StartLeaving(FMythicWorldLeft Left) {
    Leaving.Emplace();
    Leaving->Left = MoveTemp(Left);
    Leaving->Deadline = FPlatformTime::Seconds() + UMythicPersistenceSettings::Get().LeaveTimeoutSeconds;
}

void UMythicSaveGameSubsystem::LeaveWorld(FMythicWorldLeft Left) {
    if (!HasWorldToSave()) {
        Left.ExecuteIfBound(EMythicWorldLeave::NothingToSave);
        return;
    }
    if (Leaving) return;
    StartLeaving(MoveTemp(Left));
    LeavingTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::ContinueLeaving));
}

void UMythicSaveGameSubsystem::CancelLeaving() {
    FTSTicker::RemoveTicker(LeavingTick);
    LeavingTick.Reset();
    Leaving.Reset();
}

EMythicWorldLeave UMythicSaveGameSubsystem::CloseWorld(UWorld &World) {
    if (SavedWorld.Get() == &World) return EMythicWorldLeave::Saved;
    if (AuthorityWorld.Get() != &World || !HasWorldToSave()) return EMythicWorldLeave::NothingToSave;

    // A leave the player started is finished here. Nobody is left to hear about it.
    CancelLeaving();
    EMythicWorldLeave Outcome = EMythicWorldLeave::Failed;
    StartLeaving(FMythicWorldLeft::CreateLambda([&Outcome](EMythicWorldLeave Result) { Outcome = Result; }));
    while (ContinueLeaving(0.f)) PumpWrites();
    if (Outcome == EMythicWorldLeave::Failed) {
        UE_LOG(MythSaveLoad, Error, TEXT("%s ended without saving. Its last checkpoint stands."), *World.GetName());
        // A character newer than its world could own the same thing twice.
        CharacterSlotClaims = {};
        EndAuthorityWorld(World);
    }
    return Outcome;
}

bool UMythicSaveGameSubsystem::ContinueLeaving(float) {
    const bool bExpired = FPlatformTime::Seconds() >= Leaving->Deadline;
    if (!bExpired) {
        if (!Leaving->bCaptured) {
            // Whatever is being written now was captured before the player chose to leave.
            if (!HasWorldToSave() || !PendingWorldLoadSlots.IsEmpty() || InFlightSaveSlots.Contains(AuthoritySlot)
                || !QueuedCharacterSaves.IsEmpty()) return true;
            Leaving->bCaptured = true;
            Leaving->bFailed |= !Checkpoint();
            return true;
        }
        if (!InFlightSaveSlots.IsEmpty()) return true;
    }
    const bool bSaved = !bExpired && !Leaving->bFailed;
    const FMythicWorldLeft Left = MoveTemp(Leaving->Left);
    Leaving.Reset();
    LeavingTick.Reset();
    if (bSaved) {
        UWorld &World = *AuthorityWorld;
        SavedWorld = &World;
        CharacterSlotClaims = {};
        EndAuthorityWorld(World);
    }
    Left.ExecuteIfBound(bSaved ? EMythicWorldLeave::Saved : EMythicWorldLeave::Failed);
    return false;
}

void UMythicSaveGameSubsystem::WatchForExit() {
    GameEnded = MakeShared<UE::FManualResetEvent>();
    const auto Limit = UE::FMonotonicTimeSpan::FromSeconds(UMythicPersistenceSettings::Get().LeaveTimeoutSeconds);
    TerminateHandle = FCoreDelegates::GetApplicationWillTerminateDelegate().AddLambda([Ended = GameEnded, Limit]() {
        if (!IsInGameThread()) Ended->WaitFor(Limit);
    });
    LogOffHandle = FCoreDelegates::OnUserLoginChangedEvent.AddWeakLambda(this, [this](bool bLoggedIn, int32, int32) {
        if (UWorld *World = AuthorityWorld.Get(); World && !bLoggedIn) CloseWorld(*World);
    });
}

void UMythicSaveGameSubsystem::StopWatchingForExit() {
    if (!GameEnded) return;
    // The waiting thread holds the delegate's lock, so it has to be released before the binding is removed.
    GameEnded->Notify();
    GameEnded.Reset();
    FCoreDelegates::GetApplicationWillTerminateDelegate().Remove(TerminateHandle);
    FCoreDelegates::OnUserLoginChangedEvent.Remove(LogOffHandle);
}

void UMythicSaveGameSubsystem::FinishCheckpoint(const FWorldWrite &Write, bool bSuccess) {
    for (const FString &Character : Write.Characters) {
        FQueuedCharacterSave *Queued = QueuedCharacterSaves.Find(Character);
        if (!Queued || Queued->RequiredCheckpoint != Write.Checkpoint) continue;
        if (bSuccess) {
            Queued->RequiredCheckpoint.Invalidate();
            if (!InFlightSaveSlots.Contains(Character)) StartNextQueuedCharacterSave(Character);
        } else {
            QueuedCharacterSaves.Remove(Character);
            OnSaveGameActionFinished.Broadcast(Character, false);
        }
        StartCharacterLoadWhenReady(Character);
    }
}

void UMythicSaveGameSubsystem::SaveWorld(const FString &SlotName) {
    if (bShuttingDown || SlotName.IsEmpty()) {
        UE_LOG(MythSaveLoad, Error, TEXT("SaveWorld: slot is empty or Persistence is shutting down"));
        OnSaveGameActionFinished.Broadcast(SlotName, false);
        return;
    }

    const FString SafeSlotName = SanitizeSlotName(SlotName);

    if (IsCheckpointFilename(SafeSlotName)
        || (SafeSlotName == AuthoritySlot && !bAuthorityReady)) {
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }
    if (InFlightSaveSlots.Contains(SafeSlotName) || !PendingWorldLoadSlots.IsEmpty()) {
        UE_LOG(MythSaveLoad, Warning, TEXT("SaveWorld: slot '%s' has an operation in flight"), *SafeSlotName);
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    const uint64 Sequence = RestoreSequence;
    const bool bDeployment = SafeSlotName == AuthoritySlot;
    InFlightSaveSlots.Add(SafeSlotName);
    auto &Write = WorldWrites.Add(SafeSlotName);
    Write.Source = World;
    Write.SourceSequence = Sequence;

    TStrongObjectPtr<UMythicSaveGame> SaveObj;
    TSharedPtr<FMythicLivingWorldCapture> Living;
    ON_SCOPE_EXIT {
        // Unwind Harvest's capture gate before callbacks can start a restore or retry.
        if (SaveObj.IsValid() && !bShuttingDown && World == GetWorld() && Sequence == RestoreSequence
            && (!bDeployment || (bAuthorityReady && AuthoritySlot == SafeSlotName))) {
            StartSlotWrite(*SaveObj.Get(), SafeSlotName, MoveTemp(Living));
        } else {
            HandleAsyncSaveFinished(SafeSlotName, 0, false);
        }
    };

    OnSaveGameActionStarted.Broadcast(SafeSlotName);
    if (bShuttingDown || !IsValid(World) || World != GetWorld() || Sequence != RestoreSequence) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPersistence_GatherWorld);
    const uint64 GatherStart = FPlatformTime::Cycles64();
    ON_SCOPE_EXIT { ChargeGather(GatherStart); };
    auto *LivingWorld = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!LivingWorld) {
        UE_LOG(MythSaveLoad, Error, TEXT("SaveWorld: missing authoritative Living World"));
        return;
    }
    // Due effects can publish an incident or create a drop. Freeze all owners after those consequences.
    LivingWorld->SettleCheckpointConditions();
    if (bShuttingDown || !IsValid(World) || World != GetWorld() || Sequence != RestoreSequence) return;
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
        return;
    }

    FString Failure;
    Living = LivingWorld->CaptureLivingWorld(&Failure);
    if (!Living) {
        UE_LOG(MythSaveLoad, Error, TEXT("SaveWorld: Living World capture failed (%s)"), *Failure);
        return;
    }

    const auto *POI = World->GetSubsystem<UMythicPOIDiscoverySubsystem>();
    if (!POI) {
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }
    WorldData.UnlockedPOIs = POI->GetUnlockedPOIsForSave();
    if (const UMythicDiggingSubsystem *Digging = World->GetSubsystem<UMythicDiggingSubsystem>()) {
        Digging->GetConsumedSiteIds(WorldData.ConsumedDigSiteIds);
    }
    if (const UWorld *FlagWorld = GetWorld()) {
        if (const UMythicWorldStateSubsystem *WorldState = FlagWorld->GetSubsystem<UMythicWorldStateSubsystem>()) {
            WorldData.WorldFlags = WorldState->GetRaised();
        }
        if (const AMythicGameState *GS = FlagWorld->GetGameState<AMythicGameState>()) {
            WorldData.SessionRules = GS->GetPersistentSessionRules();
        }
    }

    SaveObj.Reset(Cast<UMythicSaveGame>(UGameplayStatics::CreateSaveGameObject(UMythicSaveGame::StaticClass())));
    if (!SaveObj.IsValid()) return;
    if (bDeployment) SaveObj->CheckpointNumber = History.Latest + 1;
    SaveObj->WorldData = MoveTemp(WorldData);
    SaveObj->SaveSlotName = SafeSlotName;
    SaveObj->CreationTime = FDateTime::Now();
}

void UMythicSaveGameSubsystem::LoadWorld(const FString &SlotName) {
    UWorld *World = GetWorld();
    if (bShuttingDown || !World || World->GetNetMode() == NM_Client || SlotName.IsEmpty()) {
        OnSaveGameActionFinished.Broadcast(SlotName, false);
        return;
    }

    const FString SafeSlotName = SanitizeSlotName(SlotName);
    OnSaveGameActionStarted.Broadcast(SafeSlotName);
    // A read issued during the worker seal must not overtake that slot's platform write.
    if (WorldWrites.Contains(SafeSlotName) && PendingWorldLoadSlots.IsEmpty()) {
        CancelAutosave();
        RestoringWorld = World;
        PendingWorldLoadSlots.Add(SafeSlotName);
        return;
    }
    StartWorldRead(SafeSlotName);
}

void UMythicSaveGameSubsystem::StartWorldRead(const FString &SafeSlotName) {
    if (!WorldSlotExists(SafeSlotName)) {
        FinishStartup(SafeSlotName, false);
        if (!AutosaveHandle) ArmAutosave();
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
        FinishStartup(SafeSlotName, false);
        if (!AutosaveHandle) ArmAutosave();
        UE_LOG(MythSaveLoad, Error,
               TEXT("LoadWorld: could not gate harvest state (%s)"),
               *HarvestDiagnostic.ToString());
        OnSaveGameActionFinished.Broadcast(SafeSlotName, false);
        return;
    }

    CancelAutosave();
    RestoringWorld = World;
    PendingWorldLoadSlots.Add(SafeSlotName);
    ReadWorldCheckpoint(SafeSlotName, ++RestoreSequence, {}, SafeSlotName == AuthoritySlot);
}

void UMythicSaveGameSubsystem::HandleAsyncWorldLoadFinished(
    const FString &SlotName, UMythicSaveGame *SaveObj, FHistory Loaded) {
    const uint64 Sequence = RestoreSequence;
    UWorld *World = GetWorld();
    auto *HarvestWorld = UWorld::GetSubsystem<UMythicHarvestWorldSubsystem>(World);
    bool bInstalled = false;
    // Restoring a rule or an effect can synchronously release a player. No callback may save a partial world
    // or retire its receipts against the previous world's authority indexes.
    ON_SCOPE_EXIT {
        if (!bInstalled && IsCurrentRestore(Sequence) && HarvestWorld) HarvestWorld->AbortSaveRestore();
        if (IsCurrentRestore(Sequence)) {
            PendingWorldLoadSlots.Remove(SlotName);
            RestoringWorld.Reset();
            FinishStartup(SlotName, bInstalled);
            ArmAutosave();
            CheckpointDepartures();
            OnSaveGameActionFinished.Broadcast(SlotName, bInstalled);
        }
    };

    if (!SaveObj) {
        UE_LOG(MythSaveLoad, Error, TEXT("AsyncWorldLoadFinished: missing or invalid world frame for %s"), *SlotName);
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
            return;
        }
        auto *POI = World->GetSubsystem<UMythicPOIDiscoverySubsystem>();
        FMythicPOIRegistry SavedPOIs;
        if (!POI || !SavedPOIs.Load(Data.UnlockedPOIs)) {
            UE_LOG(MythSaveLoad, Error, TEXT("World restore rejected invalid landmark discoveries or a missing authority"));
            return;
        }

        UMythicLivingWorldSubsystem *LivingWorld = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto LivingFrame = LivingWorld ? LivingWorld->PrepareLivingWorld(Data.LivingWorldBlob, HarvestDiagnostic) : nullptr;
        if (!LivingFrame) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("AsyncWorldLoadFinished: living world preflight failed (%s)"),
                   *HarvestDiagnostic.ToString());
            return;
        }
        TArray<TWeakObjectPtr<UMythicHarvestRewardEscrowComponent>> OnlineStakes;
        if (const auto *State = World->GetGameState()) {
            for (APlayerState *Entry : State->PlayerArray) {
                auto *Player = Cast<AMythicPlayerState>(Entry);
                auto *Escrow = Player ? Player->GetHarvestRewardEscrow() : nullptr;
                if (Escrow && Escrow->HasPendingStakes()) {
                    OnlineStakes.Add(Escrow);
                    Escrow->SetStakesOnline(false);
                }
            }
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

        if (!LivingWorld->InstallLivingWorld(*LivingFrame)) {
            UE_LOG(MythSaveLoad, Fatal,
                   TEXT("AsyncWorldLoadFinished: a preflighted living world failed installation"));
        }

        if (!POI->Restore(MoveTemp(SavedPOIs))) {
            UE_LOG(MythSaveLoad, Fatal, TEXT("World restore could not publish preflighted landmark discoveries"));
        }
        if (Data.ConsumedDigSiteIds.Num() > 0) {
            if (UMythicDiggingSubsystem *Digging = World->GetSubsystem<UMythicDiggingSubsystem>()) {
                Digging->LoadConsumedSiteIds(Data.ConsumedDigSiteIds);
            }
        }
        if (UMythicWorldStateSubsystem *WorldState = World->GetSubsystem<UMythicWorldStateSubsystem>()) {
            WorldState->Restore(Data.WorldFlags);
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
        for (auto &Stake : OnlineStakes) {
            if (auto *Escrow = Stake.Get()) {
                Escrow->SetStakesOnline(true);
                HarvestOutbox->TrackEscrowOwner(*CastChecked<AMythicPlayerState>(Escrow->GetOwner()));
            }
        }
    }
    else {
        return;
    }

    if (!IsCurrentRestore(Sequence)) return;
    if (SlotName == AuthoritySlot) {
        History = Loaded;
        // Only the selected payload has passed validation.
        if (Loaded.Latest) History.LatestDeliveries = SaveObj->WorldData.HarvestRewardOutbox.SnapshotSequence;
        bAuthorityReady = true;
    } else {
        History.LatestDeliveries = History.FallbackDeliveries = 0;
    }
    bInstalled = true;
    UE_LOG(MythSaveLoad, Log, TEXT("AsyncWorldLoadFinished: Success for %s"), *SlotName);
}


void UMythicSaveGameSubsystem::FindSaveGames(TArray<FString> &OutSaveFiles) const {
    const FString SavesFolder = FPaths::ProjectSavedDir() / TEXT("SaveGames");
    const FString Extension = TEXT("*.sav");

    IFileManager::Get().FindFiles(OutSaveFiles, *(SavesFolder / Extension), true, false);

    for (FString &File : OutSaveFiles) {
        File = FPaths::GetBaseFilename(File);
    }
    OutSaveFiles.RemoveAll([](const FString &File) {
        return File.EndsWith(TEXT("_0")) && IsCheckpointFilename(File);
    });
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
        NewSave->CharacterData.bStartingLoadoutPending = true;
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
    return UpdateManifestInternal(Character);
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
    if (!UpdateManifestInternal(Deleted, true)) return false;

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

bool UMythicSaveGameSubsystem::UpdateManifestInternal(const FMythicCharacterMetadata &Metadata, bool bRemove) {
    return ChangeManifest([&Metadata, bRemove](UMythicSaveGameManifest &Manifest) {
        if (bRemove) {
            Manifest.CharacterSlots.Remove(Metadata.CharacterID);
            for (auto It = Manifest.SelectedCharacters.CreateIterator(); It; ++It) {
                if (It.Value() == Metadata.CharacterID) It.RemoveCurrent();
            }
        }
        else {
            FMythicCharacterMetadata Entry = Metadata;
            if (const auto *Current = Manifest.CharacterSlots.Find(Metadata.CharacterID)) {
                Entry.LocalProfile = Current->LocalProfile;
            }
            if (!Entry.LocalProfile.IsEmpty()) Manifest.SelectedCharacters.Add(Entry.LocalProfile, Entry.CharacterID);
            Manifest.CharacterSlots.Add(Entry.CharacterID, Entry);
        }
    });
}
