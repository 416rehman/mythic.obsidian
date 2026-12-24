#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicWorldStorage.generated.h"

class UMythicContainerInventory;
class UMythicStorageComponent;
class UMythicWorldSites;

/**
 * What every container without an actor holds. A container that nobody has opened has no record. The goods of one that
 * is open are a live inventory, sent only to the players looking into it.
 */
UCLASS()
class MYTHIC_API UMythicWorldStorage final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        /** The saved slots, or nothing when the container is empty. */
        TArray<uint8> Contents;
        /** World time when more goods arrive, or zero for never. */
        double RestockTime = 0.;
    };

    struct FCheckpoint {
        TMap<FMythicEntityId, FRecord> Records;
    };

    void Initialize(UMythicWorldSites &InSites);

    /** The live goods of a loaded container, or null when it cannot be opened. */
    UMythicContainerInventory *Open(const FMythicEntityId &Id);
    const FRecord *FindRecord(const FMythicEntityId &Id) const { return Records.Find(Id); }
    int32 CountOpen() const { return Opened.Num(); }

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
    const UMythicStorageComponent *FindSettings(const FMythicEntityId &Id) const;
    const UMythicStorageComponent *ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId &Id) const;
    void HandleLeaving(const FMythicEntityId &Id);
    /** Writes the goods back to the record once nobody looks into them. */
    void PutAway(FMythicEntityId Id);
    bool Write(const UMythicContainerInventory &Container, FRecord &Record) const;

    UPROPERTY(Transient)
    TObjectPtr<UMythicWorldSites> Sites;

    TMap<FMythicEntityId, FRecord> Records;
    TMap<FMythicEntityId, TWeakObjectPtr<UMythicContainerInventory>> Opened;
    int32 NextGroup = 1;
};
