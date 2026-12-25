#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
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
class MYTHIC_API UMythicWorldStorage final : public UObject, public IMythicWorldActionProvider {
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
        /** Each kind of goods inside. Not saved, so nobody knows it until the next visit. */
        TOptional<TArray<TWeakObjectPtr<const UItemDefinition>>> Inside;
        float AskingPrice = 1.f;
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
    /** Opens the container and lets User at the goods. False when it is closed or User cannot use it. */
    bool Show(FMythicParticipant &User, const FMythicEntityId &Site);
    /** Sends every visitor away. */
    void Close(const FMythicEntityId &Site);
    const FRecord *FindRecord(const FKey &Key) const { return Records.Find(Key); }
    int32 CountOpen() const { return Opened.Num(); }
    /** True while somebody is looking inside. */
    bool IsOpen(const FMythicEntityId &Site) const;
    /** True when nobody alive has goods, work or coins here and nobody is looking inside. */
    bool IsEmpty(const FMythicEntityId &Site) const;
    /** Drops what a container that is gone still remembers. */
    void Forget(const FMythicEntityId &Site);

    bool CaptureCheckpoint(FCheckpoint &Pending) const;
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    virtual void GatherActions(const FMythicParticipant &User, const FMythicEntityId &Subject,
        TArray<FMythicWorldActionOffer> &Offers) const override;
    virtual void GatherChoices(const FMythicParticipant &User, const FMythicEntityId &Subject,
        TArray<FMythicWorldActionOffer> &Offers) const override;
    virtual bool Perform(FMythicParticipant &User, const FMythicEntityId &Subject, const FMythicWorldActionOffer &Offer,
        FGameplayTag &Failure) override;

    /** True for goods that a resident left behind when they died. */
    bool IsAbandoned(const FKey &Key) const;
    const UMythicContainerComponent *FindSettings(const FMythicEntityId &Id) const;
    /** Those who own the goods know what is inside, and so does everybody where they are on display. Anybody else goes by what such a
     * place usually holds. */
    TArray<FMythicOfferedGoods> FindGoods(const FMythicParticipant &User, const FMythicEntityId &Site,
        const UMythicContainerComponent &Settings) const;
    float FindAskingPrice(const FMythicEntityId &Site) const;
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
