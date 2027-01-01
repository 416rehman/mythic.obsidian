#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Mythic/Subsystem/SaveSystem/Character/CharacterData.h"
#include "Mythic/Subsystem/SaveSystem/World/WorldData.h"
#include "Mythic/Subsystem/SaveSystem/MythicSaveGameManifest.h"
#include "Mythic/World/Harvesting/MythicHarvestReceiptTypes.h"
#include "Tasks/Task.h"
#include "Containers/Ticker.h"
#include "Containers/RingBuffer.h"
#include "UObject/StrongObjectPtr.h"
#include "MythicSaveGameSubsystem.generated.h"

enum ENetMode : int;
class AActor;
class AMythicPlayerState;
class APlayerState;
class UMythicSaveGame;
struct FMythicLivingWorldCapture;
struct FUniqueNetIdRepl;
class USaveGame;
namespace UE { class FManualResetEvent; }

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSaveGameActionStarted, const FString&, SlotName);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnSaveGameActionFinished, const FString&, SlotName, bool, bSuccess);

/** Exact immutable character receipt snapshot associated with one completed physical save write. */
struct MYTHIC_API FMythicDurableCharacterSaveResult {
    FGuid OperationId;
    FString RoutingCharacterId;
    bool bSuccess = false;
    FMythicAppearanceSaveStamp CapturedAppearance;
    FMythicHarvestReceiptLedgerSaveV1 CapturedHarvestReceipts;
    FMythicHarvestItemEscrowSaveV1 CapturedHarvestItemEscrow;
};

DECLARE_DELEGATE_OneParam(FMythicDurableCharacterSaveComplete,
                          const FMythicDurableCharacterSaveResult &);

/** A read-only check before the local player leaves the title. */
enum class EMythicRosterState : uint8 { Ready, Older, Newer, Unavailable };
DECLARE_DELEGATE_TwoParams(FMythicRosterChecked, EMythicRosterState, const FMythicFirstVisit &);

enum class EMythicCharacterLoadResult : uint8 {
    Loaded,
    /** The character is loading or loaded for another player, or this player already plays a different one. */
    AlreadyInPlay,
    /** The save is missing, corrupt, fails its checksum or harvest fence, or could not be applied. */
    Failed,
};

/** What leaving a world did with its progress. */
enum class EMythicWorldLeave : uint8 {
    /** This game holds no saved world: a guest, a menu, or a development map without a world slot. */
    NothingToSave,
    Saved,
    Failed,
};

DECLARE_DELEGATE_OneParam(FMythicWorldLeft, EMythicWorldLeave);
DECLARE_DELEGATE_OneParam(FMythicWorldReady, bool);
DECLARE_DELEGATE_OneParam(FMythicCharacterLoadComplete, EMythicCharacterLoadResult);

/**
 * One character, one player. A slot is claimed when its load starts, stays with its player while that player lives,
 * and is released when the first load fails or the player leaves. Two pawns sharing a slot would share one entity id.
 */
class MYTHIC_API FMythicCharacterSlotClaims {
public:
    enum class EClaimResult : uint8 {
        Claimed,
        AlreadyLoading,
        HeldByAnotherPlayer,
        PlayerHoldsAnotherCharacter,
    };

    /** Claims SafeSlotName for Player and marks it loading. Claims of players who left are dropped first. */
    EClaimResult BeginLoad(const FString &SafeSlotName, const AActor *Player);

    /**
     * A loaded character stays with its player. A failed first load releases the slot, or leaves it with the player it
     * was handed over from; a failed reload keeps it.
     */
    void EndLoad(const FString &SafeSlotName, bool bLoaded);

    /** True while SafeSlotName is loading, or is held by or being handed over from a live player other than Player. */
    bool IsHeldByAnother(const FString &SafeSlotName, const AActor *Player) const;

    /**
     * True when Player may save SafeSlotName: it holds it loaded with no load in flight, or SafeSlotName was handed over
     * from Player, which may write it until it releases it.
     */
    bool IsLoadedBy(const FString &SafeSlotName, const AActor *Player) const;

    bool IsLoadingFor(const AActor *Player) const;

    /** The slot Player is loading or holds; empty when it has none. */
    FString FindSlotHeldBy(const AActor *Player) const;

    /** The live player SafeSlotName is loaded for; null while it loads or when nobody holds it. */
    const AActor *FindLoadedHolder(const FString &SafeSlotName) const;

    /**
     * Gives SafeSlotName, loaded for a live player other than NewPlayer, to NewPlayer. The earlier player may write it
     * until it releases it, and nothing may read it before then. False, changing nothing, when nobody else holds it
     * loaded or NewPlayer holds another character.
     */
    bool HandOver(const FString &SafeSlotName, const AActor *NewPlayer);

    /** True while the player SafeSlotName was handed over from lives and has not released it. */
    bool IsHandingOver(const FString &SafeSlotName) const;

    /** Ends Player's hold on SafeSlotName, as its holder or as the player it was handed over from. A load in flight keeps it. */
    void Release(const FString &SafeSlotName, const AActor *Player);

private:
    struct FClaim {
        TWeakObjectPtr<const AActor> Player;
        TWeakObjectPtr<const AActor> HandedOverFrom;
        bool bLoading = false;
        bool bLoaded = false;
    };

    void DropHolder(const FString &SafeSlotName, FClaim &Claim);

    TMap<FString, FClaim> Claims;
};

// Admission is per instance because PIE can run multiple authority worlds in one engine frame.
struct FMythicCaptureBudget {
    void Charge(uint64 Frame, double Milliseconds) {
        if (GatherFrame != Frame) {
            GatherFrame = Frame;
            GatherMs = 0.;
        }
        GatherMs += Milliseconds;
    }

    bool CanStart(uint64 Frame, uint64 Requested, double LimitMs) const {
        return (LimitMs > 0. && (GatherFrame != Frame || GatherMs < LimitMs))
            || (Requested != Frame && LastStart != Frame);
    }

    void Started(uint64 Frame) { LastStart = Frame; }

private:
    uint64 GatherFrame = 0;
    uint64 LastStart = MAX_uint64;
    double GatherMs = 0.;
};

UCLASS()
class MYTHIC_API UMythicSaveGameSubsystem : public UGameInstanceSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    /** Broadcast on the game thread before a character/world save or load begins; presentation listeners are read-only. */
    UPROPERTY(BlueprintAssignable, Category = "Save System | Events")
    FOnSaveGameActionStarted OnSaveGameActionStarted;

    /** Broadcast on the game thread when a save/load finishes; false includes validation, authority, and I/O failure. */
    UPROPERTY(BlueprintAssignable, Category = "Save System | Events")
    FOnSaveGameActionFinished OnSaveGameActionFinished;

    /** A LAN connection ID changes on restart. It cannot identify a returning player. */
    static bool HasAccount(const FUniqueNetIdRepl &Id);

    static FString ResolveAccountCharacterSlot(const FString &AccountId);

    static FString ResolveGuestCharacterSlot(const FGuid &VerifiedProfile);

    /** A local profile follows a signed-in account or the offline player index. */
    static FString ResolveLocalProfile(const FUniqueNetIdRepl &Account, int32 PlayerIndex);

    /** A remote guest has no slot until the server verifies its profile and claims the character. */
    static FString ResolveCharacterSlot(const APlayerState *PlayerState, const FMythicCharacterSlotClaims &Claims);

    FString ResolveCharacterSlotForPlayer(const APlayerState *PlayerState) const;

    /** True while a character load for Player, a PlayerState or its controller, is in flight or waiting to start. */
    bool IsCharacterLoadPending(const AActor *Player) const;

    /**
     * True when Player, a PlayerState or its controller, may save CharacterID: it holds it loaded, or a newer login took
     * it and Player has not released it yet.
     */
    bool IsCharacterLoadedBy(const FString &CharacterID, const AActor *Player) const;

    /**
     * Newest login wins. Gives CharacterID, loaded for a live remote player other than NewPlayer, to NewPlayer and
     * returns that earlier player for the caller to disconnect. The earlier player may write the character until
     * ReleaseCharacter, and NewPlayer's load waits for that last write, so nothing it does on its way out is lost or
     * duplicated. Null, changing nothing, when nobody else holds it loaded, while it is still loading, or when its holder
     * has no controller or plays on this machine and so cannot be disconnected; a load then refuses NewPlayer.
     */
    const AMythicPlayerState *TakeCharacterFromEarlierLogin(const FString &CharacterID, const AActor *NewPlayer);

    /**
     * Ends Player's hold on CharacterID as it leaves, after its last save is queued. A load the character was handed to
     * starts once that write lands. A load of Player's own still in flight keeps the character until it finishes.
     */
    void ReleaseCharacter(const FString &CharacterID, const AActor *Player);

    /** Deployment options take precedence over the configured solo or listen world. Clients never select a world save. */
    static bool TryResolveAuthorityWorldSlot(const UWorld &World, FString &OutSlotName);

    /** Bind the resolved authority slot to this world. Existing slots must restore successfully before autosave. */
    void BeginAuthorityWorld(UWorld &World, const FString &Slot, FMythicWorldReady Ready = {});
    void EndAuthorityWorld(UWorld &World);
    float GetAutosaveTimeRemaining() const;

    /** True while this game holds an open world that leaving has to save. */
    bool HasWorldToSave() const;

    /**
     * Saves the world and everyone in it from one frame, then closes the world to further saves. Left runs once with
     * the outcome. After Failed the world is still open and play goes on. Does nothing while already leaving.
     */
    void LeaveWorld(FMythicWorldLeft Left);

    /** The player stays after all. A save that has started still finishes. */
    void CancelLeaving();

    /** LeaveWorld for a world that ends now. Returns once everything is written or the leave timeout ran out. */
    EMythicWorldLeave CloseWorld(UWorld &World);

    /** A transfer is safe to forget when either authority index can recover it. */
    uint64 GetCoveredDeliverySequence(const UWorld &World) const;

    /**
     * Captures SourceActor now and writes its validated character slot in the background, after any write of that slot
     * already in flight, so SourceActor may be destroyed straight after the call. SourceActor is the PlayerState or
     * controller of the player that holds the loaded character; nothing else may write it.
     */
    UFUNCTION(BlueprintCallable, Category = "Save System")
    void SaveCharacter(AActor *SourceActor, const FString &CharacterID);

    /**
     * Native request-scoped durability barrier. Same-slot requests coalesce behind an in-flight physical write; the
     * callback receives the exact receipt snapshot actually written and never infers durability from a global event.
     * SourceActor is the PlayerState or controller of the player that holds the loaded character.
     */
    bool RequestDurableCharacterSave(
        AActor *SourceActor,
        const FString &CharacterID,
        FMythicDurableCharacterSaveComplete Completion,
        FGuid &OutOperationId);

    /**
     * Asynchronously loads CharacterID into TargetActor, a player's PlayerState or controller. Refused while that
     * character is loading or held by another player. Waits for a write of it still in flight, and for the player it
     * was handed over from to release it. A save from an older schema or without a canonical identity is replaced by a
     * new character; a newer schema, invalid or checksum-failed data leaves the save and the actor unchanged.
     */
    UFUNCTION(BlueprintCallable, Category = "Save System")
    void LoadCharacter(AActor *TargetActor, const FString &CharacterID);

    /** LoadCharacter with a completion that runs exactly once, synchronously when the request is refused. */
    bool RequestCharacterLoad(AActor *TargetActor, const FString &CharacterID, FMythicCharacterLoadComplete Completion);

    /** Returns sanitized local save-slot names; this read-only query performs no load or mutation. */
    UFUNCTION(BlueprintCallable, Category = "Save System")
    TArray<FString> GetLocalSaveFiles() const;

    /** Captures the authoritative world, including stable harvest lifecycle/outbox state, then saves asynchronously. */
    UFUNCTION(BlueprintCallable, Category = "Save System")
    void SaveWorld(const FString &SlotName);

    /** Gates harvest transactions, validates the full world snapshot, and asynchronously restores an authority world. */
    UFUNCTION(BlueprintCallable, Category = "Save System")
    void LoadWorld(const FString &SlotName);

    /**
     * Drops from a world's harvest outbox every lineage the manifest has retired. A world saved before a character was
     * replaced or deleted still fences the old lineage, which would refuse the slot's next character and abort the
     * restore.
     */
    void StripRetiredHarvestLineages(FMythicHarvestRewardOutboxSaveV1 &Outbox);

    /** True when CharacterID once played LedgerEpoch, a harvest lineage it has since replaced or deleted. */
    bool IsRetiredHarvestLineage(const FString &CharacterID, const FGuid &LedgerEpoch);

    static bool SerializeCharacterToStruct(AActor *SourceActor, FSerializedCharacterData &OutData);
    static bool DeserializeCharacterFromStruct(AActor *TargetActor, const FSerializedCharacterData &InData);
    static bool ValidateCharacterData(const FSerializedCharacterData &InData, FString &OutError);

    /** False for a save from another schema or without a canonical identity: such a save is never repaired. */
    static bool ValidateCharacterSchema(const FSerializedCharacterData &InData, FString &OutError);

    /** The local profile owns its roster. A remote controller never chooses a host's local save. */
    TArray<FMythicCharacterMetadata> GetLocalCharacters(const APlayerController &Controller);

    /** A successful read can return an empty list on the first visit. */
    bool HasReadableRoster() const { return CharacterManifest != nullptr; }
    static FText RosterReadError();
    FString GetLocalSelection(const APlayerController &Controller);
    static EMythicRosterState InspectCharacter(const FString &Slot, const UMythicSaveGame *Save);
    void CheckLocalCharacter(const APlayerController &Controller, const FString &CharacterId, FMythicRosterChecked Complete);
    bool SelectLocalCharacter(const APlayerController &Controller, const FString &CharacterId);
    /** Empty on success. Applies the same visible-character limit in the fitting room and at save time. */
    static FText LocalNameError(const FString &Name);
    /** Called only for a new server character, after the server has established the slot. */
    bool CreateVisitor(const FString &Slot, const FMythicFirstVisit &Visit, FText &Error);
    bool CreateLocalCharacter(const APlayerController &Controller, const FString &Name,
                              const FMythicAppearanceRecipe &Look, FText &Error);
    bool DeleteLocalCharacter(const APlayerController &Controller, const FString &CharacterId);

    static bool CanLiveInRoster(const UMythicSaveGameManifest &Manifest, const FString &Profile,
                                const FString &CharacterId);

    /** Returns character metadata from the local manifest without loading a character into the active world. */
    UFUNCTION(BlueprintCallable, Category = "Save System | Manifest")
    TArray<FMythicCharacterMetadata> GetCharacterList();

    /**
     * Creates and persists a character slot; ExplicitCharacterID reuses a sanitized deterministic slot when supplied.
     * An empty DisplayName takes the session's UnnamedPlayerName, never the OS login name. Returns the slot, or an
     * empty string when it could not be written.
     */
    UFUNCTION(BlueprintCallable, Category = "Save System | Manifest")
    FString CreateNewCharacter(const FString &DisplayName, const FString &ClassName, bool bHardcore, const FString &ExplicitCharacterID = TEXT(""));

    /**
     * Deletes the sanitized character slot and removes its manifest row. Its harvest lineage is retired, so a world that
     * saw it does not refuse the next character made in the slot. False means no recoverable deletion occurred.
     */
    UFUNCTION(BlueprintCallable, Category = "Save System | Manifest")
    bool DeleteCharacter(const FString &CharacterID);

    int32 GetInFlightSaveCount() const { return InFlightSaveSlots.Num(); }

    int32 GetPendingLoadCount() const { return PendingCharacterLoads.Num(); }

    int32 GetPendingWorldLoadCount() const { return PendingWorldLoadSlots.Num(); }

    /** Reads and writes that notify the local interface, excluding silent durability work. */
    bool HasVisibleSaveActivity() const;

private:

#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicFieldIndicatorsTest;
#endif

    struct FHistory {
        uint64 Latest = 0;
        uint64 Oldest = 0;
        uint64 LatestDeliveries = 0;
        uint64 FallbackDeliveries = 0;
    };

    struct FQueuedCharacterSave {
        FGuid OperationId;
        FGuid RequiredCheckpoint;
        FSerializedCharacterData Payload;
        TArray<FMythicDurableCharacterSaveComplete> Completions;
        bool bBroadcastPresentationEvents = false;
    };

    struct FInFlightCharacterSave {
        FGuid OperationId;
        FMythicAppearanceSaveStamp CapturedAppearance;
        FMythicHarvestReceiptLedgerSaveV1 CapturedHarvestReceipts;
        FMythicHarvestItemEscrowSaveV1 CapturedHarvestItemEscrow;
        TArray<FMythicDurableCharacterSaveComplete> Completions;
        bool bBroadcastPresentationEvents = false;
    };

    struct FPendingCharacterLoad {
        TWeakObjectPtr<AActor> TargetActor;
        FMythicCharacterLoadComplete Completion;
        bool bReading = false;
        bool bReplaced = false;
    };

    bool QueueCharacterSave(
        AActor *SourceActor,
        const FString &CharacterID,
        FMythicDurableCharacterSaveComplete Completion,
        bool bBroadcastPresentationEvents,
        FGuid *OutOperationId = nullptr,
        FGuid RequiredCheckpoint = {});
    bool StartCharacterSave(const FString &SafeSlotName,
                            FQueuedCharacterSave &&Request);
    void StartNextQueuedCharacterSave(const FString &SafeSlotName);


    void HandleAsyncSaveFinished(const FString &SlotName, const int32 UserIndex, bool bSuccess);
    void HandleAsyncLoadFinished(const FString &SlotName, const int32 UserIndex, USaveGame *LoadedSaveGame);
    void HandleAsyncWorldLoadFinished(const FString &SlotName, UMythicSaveGame *SaveObj, FHistory Loaded);

    void StartCharacterLoad(const FString &SafeSlotName);

    /** Starts a waiting load once no write of its slot is in flight and no player it was handed from may still write it. */
    void StartCharacterLoadWhenReady(const FString &SafeSlotName);

    /**
     * Overwrites SlotName, whose save played UnusableLedgerEpoch, with a new character and reloads it. False, leaving
     * the save alone, when the replacement itself was unusable or could not be written.
     */
    bool ReplaceUnusableCharacter(const FString &SlotName, const FString &Reason, const FGuid &UnusableLedgerEpoch);

    void FinishCharacterLoad(const FString &SlotName, EMythicCharacterLoadResult Result);

    /** A level 1 character with a new identity and harvest lineage, and its manifest row. Nothing is written. */
    static UMythicSaveGame *MakeNewCharacter(const FString &SafeSlotName, const FString &DisplayName,
                                             const FString &ClassName, bool bHardcore,
                                             FMythicCharacterMetadata &OutCharacter);

    /**
     * Writes Save over Character's slot, whose save played OverwrittenLedgerEpoch, retiring every harvest lineage the
     * slot had first. False when a write failed; an overwritten save then stays, retired, and is replaced again when it
     * next loads.
     */
    bool StartCharacter(const FString &Slot, const FString &Profile, const FString &Name,
                        const FMythicAppearanceRecipe &Look, FText &Error);
    bool WriteNewCharacter(UMythicSaveGame &Save, const FMythicCharacterMetadata &Character,
                           const FGuid &OverwrittenLedgerEpoch);

    /**
     * Records OverwrittenLedgerEpoch and the lineage this world fences for SafeSlotName as retired, then drops that
     * lineage from this world's outbox. False, changing nothing, when the record could not be written.
     */
    bool RetireHarvestLineages(const FString &SafeSlotName, const FGuid &OverwrittenLedgerEpoch);

    /** The manifest as this subsystem last read or wrote it, so character loads do not each read it from disk. */
    UMythicSaveGameManifest *GetManifest();

    /**
     * Applies Change to the manifest as it is on disk and writes it, so a write by another game instance in this process
     * is kept. False, changing nothing, when the write failed.
     */
    bool ChangeManifest(TFunctionRef<void(UMythicSaveGameManifest &)> Change);

    UPROPERTY()
    TObjectPtr<UMythicSaveGameManifest> CharacterManifest;

    TMap<FString, FPendingCharacterLoad> PendingCharacterLoads;

    FMythicCharacterSlotClaims CharacterSlotClaims;

    TSet<FString> PendingWorldLoadSlots;

    TSet<FString> InFlightSaveSlots;

    TMap<FString, FQueuedCharacterSave> QueuedCharacterSaves;

    TMap<FString, FInFlightCharacterSave> InFlightCharacterSaves;

    FHistory History;
    bool bAuthorityReady = false;
    bool bPendingDeparture = false;
    void CheckpointDepartures();

    static FString CheckpointSlot(const FString &Slot, uint64 Number);
    static FString IndexSlot(const FString &Slot, uint64 Number);
    bool WorldSlotExists(const FString &Slot) const;
    void WriteCheckpoint(const FString &Slot, TSharedRef<const TArray<uint8>> Bytes);
    void ReadWorldCheckpoint(const FString &Slot, uint64 Sequence, FHistory Best, bool bBackup);
    bool IsCurrentRestore(uint64 Sequence) const;

    struct FWorldWrite {
        TWeakObjectPtr<UWorld> Source;
        FMythicHarvestRewardOutboxSaveV1 Outbox;
        FGuid Checkpoint;
        TArray<FString> Characters;
        FHistory Next;
        uint64 RetireFrom = 0;
        uint64 SourceSequence = 0;
    };
    TMap<FString, FWorldWrite> WorldWrites;
    FMythicWorldReady StartupComplete;
    void FinishStartup(const FString &Slot, bool bSuccess);
    TWeakObjectPtr<UWorld> AuthorityWorld;
    TWeakObjectPtr<UWorld> RestoringWorld;
    FString AuthoritySlot;
    uint64 RestoreSequence = 0;
    uint64 AutosaveHandle = 0;
    double AutosaveDue = 0.0;
    void CancelAutosave();
    void ArmAutosave();
    void Autosave();
    /** Captures the world and every present character in this frame. False when any of them could not be captured. */
    bool Checkpoint();
    void FinishCheckpoint(const FWorldWrite &Write, bool bSuccess);

    struct FLeaving {
        FMythicWorldLeft Left;
        double Deadline = 0.;
        bool bCaptured = false;
        bool bFailed = false;
    };
    TOptional<FLeaving> Leaving;
    FTSTicker::FDelegateHandle LeavingTick;
    TWeakObjectPtr<UWorld> SavedWorld;
    void StartLeaving(FMythicWorldLeft Left);
    bool ContinueLeaving(float DeltaTime);

    /** Windows ends the process once its close handler returns, so that thread waits here until this game has ended. */
    TSharedPtr<UE::FManualResetEvent> GameEnded;
    FDelegateHandle TerminateHandle;
    FDelegateHandle LogOffHandle;
    void WatchForExit();
    void StopWatchingForExit();

    static FString SanitizeSlotName(const FString &Input);

    friend struct FMythicSlotFrameFixture;
    friend class FMythicWorldSlotRouting;
    static bool ResolveWorldSlot(ENetMode Mode, FName Map, const TCHAR *Options, FString &OutSlotName);
    static bool WriteSlot(UMythicSaveGame &Save, const FString &Slot);
    static UMythicSaveGame *ReadSlot(const FString &Slot);
    static FGuid ReadSavedLedgerEpoch(const FString &SafeSlotName);
    void StartWorldRead(const FString &SafeSlotName);

    struct FSlotSeal {
        TSharedPtr<TArray<uint8>> Bytes;
        UE::Tasks::FTask Worker;
    };

    TMap<FString, FSlotSeal> PendingSeals;
    struct FSlotCapture {
        TStrongObjectPtr<UMythicSaveGame> Save;
        TSharedPtr<FMythicLivingWorldCapture> Living;
        FString Slot;
        uint64 Frame;
    };
    TRingBuffer<FSlotCapture> PendingCaptures;
    FDelegateHandle CaptureHandle;
    FMythicCaptureBudget CaptureBudget;
    bool bCapturing = false;
    bool bShuttingDown = false;

    void ChargeGather(uint64 Start);
    void StartSlotWrite(UMythicSaveGame &Save, const FString &Slot, TSharedPtr<FMythicLivingWorldCapture> Living = {});
    void CaptureSlot(FSlotCapture &&Request);
    void DrainCaptures(bool bFlush);
    /** Moves every write as far as it goes without waiting for the disk, and collects those the disk has finished. */
    void PumpWrites();
    void SubmitSealedSlot(const FString &Slot, const TSharedPtr<TArray<uint8>> &Expected);
    void FindSaveGames(TArray<FString> &OutSaveFiles) const;
    bool UpdateManifestInternal(const FMythicCharacterMetadata &Metadata, bool bRemove = false);
};
