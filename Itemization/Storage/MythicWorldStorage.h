#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicWorldStorage.generated.h"

class UMythicContainerComponent;
class UMythicContainerInventory;
class UMythicLivingWorldSubsystem;

/**
 * What every container without an actor holds. A container that nobody has opened has no record. The goods of one that
 * is in use are a live inventory, sent only to the players looking into it.
 */
UCLASS()
class MYTHIC_API UMythicWorldStorage final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 4;

    /** One set of goods. */
    struct FKey {
        FMythicEntityId Site;
        /** The player they belong to, where each player has goods of their own. */
        FMythicEntityId Holder;

        bool operator==(const FKey &) const = default;
        friend uint32 GetTypeHash(const FKey &Key) { return HashCombine(GetTypeHash(Key.Site), GetTypeHash(Key.Holder)); }
    };

    struct FRecord {
        /** The saved slots, or nothing when the container is empty. */
        TArray<uint8> Contents;
        /** What the container remembers besides its goods. */
        TArray<uint8> Memory;
        /** World time when more goods arrive, or zero for never. */
        double RestockTime = 0.;
        /** True while somebody has goods, work or coins here. */
        bool bOccupied = false;
    };

    struct FCheckpoint {
        TMap<FKey, FRecord> Records;
    };

    DECLARE_MULTICAST_DELEGATE_OneParam(FOnPutAway, const FMythicEntityId &);
    /** Raised once the goods of a container are written back, because nobody looks inside anymore. */
    FOnPutAway OnPutAway;

    void Initialize(UMythicLivingWorldSubsystem &InLiving);

    /** The live goods of a loaded container, or null when it cannot be opened. Visitor picks whose goods, where each player has their own. */
    UMythicContainerInventory *Open(const FMythicEntityId &Site, const FMythicEntityId &Visitor = {});
    /** Sends every visitor away. */
    void Close(const FMythicEntityId &Site);
    const FRecord *FindRecord(const FKey &Key) const { return Records.Find(Key); }
    int32 CountOpen() const { return Opened.Num(); }
    /** True while somebody is looking inside. */
    bool IsOpen(const FMythicEntityId &Site) const;
    /** True when nobody has goods, work or coins here and nobody is looking inside. */
    bool IsEmpty(const FMythicEntityId &Site) const;
    /** Drops what a container that is gone still remembers. */
    void Forget(const FMythicEntityId &Site);

    virtual void GatherContextActions_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer> &Offers) const override;
    virtual bool CanExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag &Failure) const override;
    virtual bool ExecuteContextAction_Implementation(AController *Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag &Failure) override;

    bool CaptureCheckpoint(FCheckpoint &Pending) const;
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    const UMythicContainerComponent *FindSettings(const FMythicEntityId &Id) const;
    const UMythicContainerComponent *ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId &Id) const;
    UMythicContainerInventory *Unpack(const FKey &Key, const UMythicContainerComponent &Settings);
    /** Adds the goods of a delivery that is due. */
    void Restock(const FKey &Key, const UMythicContainerComponent &Settings, UMythicContainerInventory &Container);
    /** Writes the goods back to the record once nobody uses them. */
    void PutAway(FKey Key);
    bool Write(UMythicContainerInventory &Container, FRecord &Record) const;

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FKey, FRecord> Records;
    TMap<FKey, TWeakObjectPtr<UMythicContainerInventory>> Opened;
    int32 NextGroup = 1;
};
