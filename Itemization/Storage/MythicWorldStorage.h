#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicWorldStorage.generated.h"

class UMythicContainerComponent;
class UMythicContainerInventory;
class UMythicLivingWorldSubsystem;

/**
 * What every container without an actor holds. A container that nobody has opened has no record. The goods of one that
 * is open are a live inventory, sent only to the players looking into it.
 */
UCLASS()
class MYTHIC_API UMythicWorldStorage final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 2;

    struct FRecord {
        /** The saved slots, or nothing when the container is empty. */
        TArray<uint8> Contents;
        /** What the container remembers besides its goods. */
        TArray<uint8> Memory;
        /** World time when more goods arrive, or zero for never. */
        double RestockTime = 0.;
    };

    struct FCheckpoint {
        TMap<FMythicEntityId, FRecord> Records;
    };

    void Initialize(UMythicLivingWorldSubsystem &InLiving);

    /** The live goods of a loaded container, or null when it cannot be opened. */
    UMythicContainerInventory *Open(const FMythicEntityId &Id);
    /** Sends every visitor away. */
    void Close(const FMythicEntityId &Id);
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
    const UMythicContainerComponent *FindSettings(const FMythicEntityId &Id) const;
    const UMythicContainerComponent *ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId &Id) const;
    UMythicContainerInventory *Unpack(const FMythicEntityId &Id, const UMythicContainerComponent &Settings);
    /** Adds the goods of a delivery that is due. */
    void Restock(const FMythicEntityId &Id, const UMythicContainerComponent &Settings, UMythicContainerInventory &Container);
    /** Writes the goods back to the record once nobody looks into them. */
    void PutAway(FMythicEntityId Id);
    bool Write(UMythicContainerInventory &Container, FRecord &Record) const;

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FMythicEntityId, FRecord> Records;
    TMap<FMythicEntityId, TWeakObjectPtr<UMythicContainerInventory>> Opened;
    int32 NextGroup = 1;
};
