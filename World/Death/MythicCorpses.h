#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Mass/EntityHandle.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Hunting/MythicSkinningRules.h"
#include "MythicCorpses.generated.h"

class AMythicPlayerController;
class UMythicContainerInventory;
class UMythicCorpseSettings;
class UMythicLivingWorldSubsystem;
struct FMythicCorpseIdentity;
struct FMythicNpcFrame;

/** The bodies of dead NPCs. Each one is a saved record with a site and no actor. */
UCLASS()
class MYTHIC_API UMythicCorpses final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FRecord {
        /** Tells this death from any other. Its goods carry the same one. */
        FGuid Incident;
        FGameplayTag Kind;
        /** Combat rank at death. Higher ranks lie longer and give more hides. */
        int32 Tier = 0;
        FMythicKillContext KillContext;
        /** World time in seconds. */
        double DiedAt = 0.;
        /** The first hunter's skill decides the grade of every later hide. */
        FMythicSkinningProgress Harvest;
        bool bSkinned = false;
        /** What viewers see, at rest. */
        TSharedPtr<const FMythicNpcFrame> Look;

        FVector GetLocation() const;
    };

    struct FCheckpoint {
        TMap<FMythicEntityId, FRecord> Records;
    };

    static UMythicCorpses* Find(const UWorld* World);

    void Initialize(UMythicLivingWorldSubsystem& InLiving);
    void Stop();

    /** Leaves a body where the NPC died. Pose is where it stood. False when it has no look to show. */
    bool Lay(const FMythicCorpseIdentity& Identity, FMassEntityHandle Dying, const FTransform& Pose,
        const FVector& Velocity, const FMythicLethalBodyImpact& Impact);
    /** Takes the body away with everything that is still on it. */
    void Remove(const FMythicEntityId& Id);

    const FRecord* Find(const FMythicEntityId& Id) const { return Records.Find(Id); }
    /** The body of this very death, or null when it is gone. */
    const FRecord* Find(const FMythicEntityId& Id, const FGuid& Incident) const;
    const TMap<FMythicEntityId, FRecord>& GetRecords() const { return Records; }
    /** The closest body within Reach centimeters, or an invalid identity. */
    FMythicEntityId FindNearest(const FVector& Location, double Reach) const;
    EMythicDecompStage GetStage(const FRecord& Record) const;

    /** True while there is something to take without skinning. */
    bool HasGoods(const FMythicEntityId& Id) const;
    bool CanSkin(const FMythicEntityId& Id) const;
    bool IsEmpty(const FMythicEntityId& Id) const { return !HasGoods(Id) && !CanSkin(Id); }
    /** Moves what the dead carried, or the next hides, into the empty slots of an open body. */
    void Fill(const FMythicEntityId& Id, UMythicContainerInventory& Goods);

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
    bool AddSite(const FMythicEntityId& Id);
    void HandlePutAway(const FMythicEntityId& Id);
    bool Skin(const FMythicEntityId& Id, AMythicPlayerController& Player);
    bool FillHides(FRecord& Record, UMythicContainerInventory& Goods);
    double GetDecayTime(const FRecord& Record) const;
    /** Wakes when the next body is due to go. */
    void ScheduleDecay(double Earliest = 0.);
    void Decay();

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    UPROPERTY(Transient)
    TObjectPtr<UMythicCorpseSettings> Settings;

    TMap<FMythicEntityId, FRecord> Records;
    uint64 DecayHandle = 0;
    double DecayAt = 0.;
};
