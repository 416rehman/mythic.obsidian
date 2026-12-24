#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicWorldItems.generated.h"

class AMythicPlayerController;
class UMythicItemInstance;
class UMythicLivingWorldSubsystem;
class USoundBase;
enum class EMythicInventoryActionResult : uint8;

/** Items lying on the ground. Each one is a saved record with a site and no actor. */
UCLASS()
class MYTHIC_API UMythicWorldItems final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        FTransform Pose;
        /** Name of the item definition. */
        FName Kind;
        FSerializedItemData Item;
        /** The only player who can see and take it until PublicAt. Invalid when it is everyone's. */
        FMythicEntityId Recipient;
        /** World time in seconds. */
        double PublicAt = 0.;
        /** True for goods that players take by walking over them. */
        bool bWalkOver = false;
        /** World time in seconds. Not saved, so a loaded item has landed. */
        double LandsAt = 0.;
        /** The dead NPC it belonged to. The Living World saves those goods, so this record is not saved. */
        FMythicEntityId Victim;
    };

    struct FCheckpoint {
        TMap<FMythicEntityId, FRecord> Records;
    };

    static UMythicWorldItems* Find(const UWorld* World);

    void Initialize(UMythicLivingWorldSubsystem& InLiving);
    void Stop();

    /**
     * Copies the item to a place on the ground near From. The caller destroys the one it holds.
     * With a Recipient, only that player can see and take it at first. Invalid when nothing was dropped.
     */
    FMythicEntityId Drop(UMythicItemInstance& Item, const FVector& From, const AController* Recipient,
        bool bWalkOver = true, const FMythicEntityId& Victim = {});

    /** Moves as much of the item as fits into the player's pack. The rest stays on the ground. */
    EMythicInventoryActionResult Take(const FMythicEntityId& Id, AMythicPlayerController& Player, bool bTellWhenFull);
    void Remove(const FMythicEntityId& Id);

    const FRecord* Find(const FMythicEntityId& Id) const { return Records.Find(Id); }
    const TMap<FMythicEntityId, FRecord>& GetRecords() const { return Records; }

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
    /** Where an item from this point comes to rest, lying along the slope. */
    FTransform FindRest(const FVector& From, float Distance, const FMythicEntityId& Id) const;
    bool AddSite(const FMythicEntityId& Id, const FVector* ThrownFrom = nullptr);
    const FRecord* Resolve(const AController* Viewer, FMythicEntityPresentationInstance Subject, FMythicEntityId& Id) const;
    void Dismantle(const FMythicEntityId& Id, AMythicPlayerController& Player);

    void TrackWalkOver(const FMythicEntityId& Id, const FRecord& Record);
    void TakeUnderfoot();
    /** Wakes at the first private item that becomes everyone's. */
    void ScheduleRelease();
    void ReleaseDue();

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FMythicEntityId, FRecord> Records;
    /** The items players take by walking, in squares as wide as the reach. */
    TMultiMap<FIntPoint, FMythicEntityId> WalkOver;
    /** What each player already stood on. A full pack is not asked again until the player steps off. */
    TMap<TWeakObjectPtr<AMythicPlayerController>, TArray<FMythicEntityId>> Underfoot;
    uint64 WalkOverHandle = 0;
    uint64 ReleaseHandle = 0;
    double ReleaseAt = 0.;
    TWeakObjectPtr<USoundBase> LastDismantleSound;
};
