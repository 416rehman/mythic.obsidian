#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicPlacedProps.generated.h"

class UMythicItemInstance;
class UMythicLivingWorldSubsystem;
class UMythicPropSubsystem;

/** What players have put down, such as a crafting bench. Each one is a saved record with a site and no actor. */
UCLASS()
class MYTHIC_API UMythicPlacedProps final : public UObject, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        FMythicEntityId Owner;
        FTransform Pose;
        /** Name of the item definition, which says what prop stands here. */
        FName Kind;
        /** The item it was. Packing it up gives this one back. */
        FSerializedItemData Item;
    };

    struct FCheckpoint {
        TMap<FMythicEntityId, FRecord> Records;
    };

    void Initialize(UMythicLivingWorldSubsystem& InLiving);

    /** Puts one item of the stack down. The caller takes it out of the stack. Invalid when it cannot stand here. */
    FMythicEntityId Place(const FMythicEntityId& Owner, UMythicItemInstance& Item, const FTransform& Pose);

    const FRecord* Find(const FMythicEntityId& Id) const { return Records.Find(Id); }
    int32 CountOwned(const FMythicEntityId& Owner) const;
    const TMap<FMythicEntityId, FRecord>& GetRecords() const { return Records; }

    /** True when an upright capsule would stand in or under something players put down. */
    bool Covers(const FVector& Center, float Radius, float HalfHeight) const;

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;

    UMythicPropSubsystem& GetProps() const;
    bool AddSite(const FMythicEntityId& Id);
    void RemoveSite(const FMythicEntityId& Id);
    /** True when nothing is stored in it and nothing grows in it. */
    bool IsUnused(const FMythicEntityId& Id) const;

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FMythicEntityId, FRecord> Records;
    /** What each prop does to the place around it. */
    TMap<FMythicEntityId, TArray<uint64>> Influences;
    /** Centimeters on the ground from the middle of the widest prop to its farthest corner. */
    double LongestReach = 0.;
};
