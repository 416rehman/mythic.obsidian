#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicPersistenceSettings.generated.h"

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Persistence"))
class MYTHIC_API UMythicPersistenceSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    virtual FName GetCategoryName() const override { return FName("Game"); }

    static const UMythicPersistenceSettings &Get() { return *GetDefault<UMythicPersistenceSettings>(); }

    /** Characters a local profile can keep, at least one. Reducing this never removes existing characters. */
    UPROPERTY(Config, EditAnywhere, Category = "Character", meta = (ClampMin = "1"))
    int32 LocalCharacterSlots;

    /** Maximum visible characters in a new local name. Raising it allows longer names in the roster. */
    UPROPERTY(Config, EditAnywhere, Category = "Character", meta = (ClampMin = "1"))
    int32 MaxCharacterNameLength;

    /** Saveable actors per world including unloaded cells, at least one. Raise for larger worlds or lower to bound restore memory. */
    UPROPERTY(Config, EditAnywhere, Category = "World Actors", meta = (ClampMin = "1"))
    int32 MaxWorldActors;

    /** Characters per saved actor class name, at least one. Raise to accept longer asset names or lower to limit save metadata. */
    UPROPERTY(Config, EditAnywhere, Category = "World Actors", meta = (ClampMin = "1"))
    int32 MaxActorClassCharacters;

    /** UTF-8 bytes per saved item class name, at least one. Raise for longer item class paths or lower to bound drop decoding. */
    UPROPERTY(Config, EditAnywhere, Category = "World Actors", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxDropClassBytes;

    /** Archive bytes per actor, at least one. Raise for larger actor state or lower to limit save and restore memory. */
    UPROPERTY(Config, EditAnywhere, Category = "World Actors", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxActorArchiveBytes;

    /** Custom bytes per actor, at least one. Raise to retain larger nested items or lower to bound restore memory. */
    UPROPERTY(Config, EditAnywhere, Category = "World Actors", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxActorCustomBytes;

    /** Combined archive and custom bytes for all actors, at least one. Raise for denser worlds or lower to reduce peak save memory. */
    UPROPERTY(Config, EditAnywhere, Category = "World Actors", meta = (ClampMin = "1", Units = "Bytes"))
    int64 MaxWorldActorBytes;

    /** Nonzero deployment GUID for the server default map in solo and listen games. Changing it selects another local world and its checkpoint history. */
    UPROPERTY(Config, EditAnywhere, Category = "World")
    FGuid LocalWorldId;

    /** Development-only slot for explicit debug launches. Use a unique platform-safe filename without separators. Changing it selects another test world. */
    UPROPERTY(Config, EditAnywhere, Category = "World")
    FString DebugWorldSlot;

    /** World seconds between authority checkpoints, zero or more. Raise to reduce save work, lower to recover more recent progress, or set zero to disable scheduled saves. */
    UPROPERTY(Config, EditAnywhere, Category = "Autosave", meta = (ClampMin = "0", Units = "s"))
    double AutosaveIntervalSeconds;

    /** Game-thread milliseconds per frame for checkpoint gathering and archive capture, zero or more. Zero queues archives for the next frame. Raise for faster writes or lower to spread queued archives over more frames. One world and its characters are always sampled together. */
    UPROPERTY(Config, EditAnywhere, Category = "Autosave", meta = (ClampMin = "0", UIMin = "0", Units = "ms"))
    double GatherBudgetMs;

    /** Earlier checkpoints to retain beside the latest, at least one per world. Raise to retain older world and character states or lower to save disk space. */
    UPROPERTY(Config, EditAnywhere, Category = "Autosave", meta = (ClampMin = "1"))
    int32 AutosaveHistoryCount;

    /** Real seconds a game that is closing waits for its last save, at least one. After that the save counts as failed: a player is asked what to do, a server closes. Raise for slow drives or very large worlds. Lower to give up sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Leaving", meta = (ClampMin = "1", Units = "s"))
    double LeaveTimeoutSeconds;

    /** Characters in a saved inventory key, at least one. Raise to allow longer container names or lower to bound Persistence metadata. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1"))
    int32 MaxStableContainerIdCharacters;

    /** Slots per saved inventory or pending NPC delivery, at least one. Raise for larger layouts or lower to bound restore allocations. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1"))
    int32 MaxInventorySlots;

    /** Bytes per item including affixes, gems and wear, at least one. Raise for larger Items records or lower to limit decode memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxItemBytes;

    /** Combined item bytes in an inventory or pending NPC delivery, at least one. Raise to save larger packs or lower to limit restore memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1", Units = "Bytes"))
    int64 MaxInventoryBytes;

    /** Bytes per NPC inventory snapshot, at least one. Raise to retain larger kits or lower to reduce Identity save memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1", Units = "Bytes"))
    int32 MaxResidentInventoryBytes;

    /** Authored kit entries per NPC, at least one. Raise to accept longer role loadouts or lower to bound Identity roster memory. */
    UPROPERTY(Config, EditAnywhere, Category = "Inventory", meta = (ClampMin = "1"))
    int32 MaxResidentPossessions;
};
