#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicPlacedProps.generated.h"

class AMythicPlayerController;
class UMythicItemInstance;
class UMythicLivingWorldSubsystem;
class UMythicPropSubsystem;

/** What players have put down, such as a crafting bench. Each one is a saved record with a site and no actor. */
UCLASS()
class MYTHIC_API UMythicPlacedProps final : public UObject, public IMythicContextActionProvider {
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

    virtual void GatherContextActions_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer>& Offers) const override;
    virtual bool CanExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag& Failure) const override;
    virtual bool ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag& Failure) override;

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    UMythicPropSubsystem& GetProps() const;
    bool AddSite(const FMythicEntityId& Id);
    bool CanPackUp(const AController* Viewer, const FMythicEntityId& Id) const;
    /** True when nothing is stored in it and nothing grows in it. */
    bool IsUnused(const FMythicEntityId& Id) const;
    bool PackUp(AMythicPlayerController& Player, const FMythicEntityId& Id, FGameplayTag& Failure);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FMythicEntityId, FRecord> Records;
    /** Centimeters on the ground from the middle of the widest prop to its farthest corner. */
    double LongestReach = 0.;
};
