#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "MythicSwitches.generated.h"

class AMythicPlayerController;
class UMythicContextActionDefinition;
class UMythicItemInstance;
class UMythicLivingWorldSubsystem;
class UMythicSwitchComponent;
struct FMythicEntityId;

/** Every door, lever and lock in the world. One that still is as its level placed it has no record. */
UCLASS()
class MYTHIC_API UMythicSwitches final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        /** True while it stands the other way from how its level placed it. */
        bool bUsed = false;
        /** True once somebody opened its lock. */
        bool bUnlocked = false;
        /** How often players tried to pick the lock. */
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
    const UMythicSwitchComponent* ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId& Id) const;
    bool IsLocked(const UMythicSwitchComponent& Switch, const FGuid& Key) const;
    static UMythicItemInstance* FindKeyItem(const UMythicSwitchComponent& Switch, const AMythicPlayerController& Player);
    void Pick(const UMythicSwitchComponent& Switch, const FMythicEntityId& Id, AMythicPlayerController& Player);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FGuid, FRecord> Records;
};
