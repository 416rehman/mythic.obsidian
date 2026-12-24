#pragma once

#include "GameplayTagContainer.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicGraves.generated.h"

class UMythicEntityIdentityDefinition;
class UMythicLivingWorldSubsystem;
struct FMythicCellCoord;

/** The graves of NPCs that people remember. Each one is a saved record with a site and no actor. */
UCLASS()
class MYTHIC_API UMythicGraves final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        /** Empty when nobody knew the dead by name. */
        FString Name;
        FGameplayTag Role;
        FGameplayTag Faction;
        /** World time in seconds. */
        double DiedAt = 0.;
        /** The settlement whose cemetery holds the grave. None for a grave where the dead fell. */
        FName Cemetery;
        FVector Place = FVector::ZeroVector;
    };

    struct FCheckpoint {
        TMap<FMythicEntityId, FRecord> Records;
    };

    void Initialize(UMythicLivingWorldSubsystem& InLiving);

    /**
     * Makes a grave in the cemetery of the home settlement, or at the Place of the record when there is none.
     * The stone stands once the body is gone.
     */
    void Bury(const FMythicEntityId& Id, FRecord Record, const FMythicCellCoord& Home);
    /** Puts up the stone of a grave. Does nothing for the dead who have none. */
    void PlaceStone(const FMythicEntityId& Id);

    const FRecord* Find(const FMythicEntityId& Id) const { return Records.Find(Id); }
    static FText Inscribe(const FRecord& Record, const FString& Faction);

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
    /** Moves a grave to the next free plot of the settlement's cemetery, if there is one that people can walk to. */
    void FindPlot(const FMythicCellCoord& Home, FRecord& Grave) const;

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    UPROPERTY(Transient)
    TObjectPtr<UMythicEntityIdentityDefinition> Stone;

    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> ReadAction;

    TMap<FMythicEntityId, FRecord> Records;
};
