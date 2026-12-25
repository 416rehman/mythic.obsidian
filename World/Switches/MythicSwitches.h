#pragma once

#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "MythicSwitches.generated.h"

class UMythicLivingWorldSubsystem;
class UMythicSwitchComponent;

/** Every door, lever and lock in the world. One that still is as its level placed it has no record. */
UCLASS()
class MYTHIC_API UMythicSwitches final : public UObject, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        /** True while it stands the other way from how its level placed it. */
        bool bUsed = false;
        /** True once somebody opened its lock. */
        bool bUnlocked = false;
        /** How often somebody tried to pick the lock. */
        int32 Tries = 0;
    };

    struct FCheckpoint {
        /** By the key of the switch. */
        TMap<FGuid, FRecord> Records;
    };

    void Initialize(UMythicLivingWorldSubsystem& InLiving);

    const FRecord* Find(const FGuid& Key) const { return Records.Find(Key); }
    /** Every switch that is not as its level placed it. */
    TArray<FGuid> GetUsed() const;

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;

    const UMythicSwitchComponent* FindSwitch(const FMythicEntityId& Subject) const;
    bool IsLocked(const UMythicSwitchComponent& Switch, const FGuid& Key) const;
    /** Tells walkers whether the lock is closed. */
    void ShowLock(const FMythicEntityId& Subject);
    static TOptional<FMythicCarriedStack> FindKeyItem(const UMythicSwitchComponent& Switch, const FMythicParticipant& User);
    void Pick(const UMythicSwitchComponent& Switch, const FMythicEntityId& Subject, FMythicParticipant& User);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FGuid, FRecord> Records;
};
