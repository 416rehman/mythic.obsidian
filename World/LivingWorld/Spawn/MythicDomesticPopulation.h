#pragma once

#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Farming/MythicLivestockGenome.h"
#include "World/Gathering/MythicYieldQuality.h"
#include "MythicDomesticPopulation.generated.h"

class AMythicPlayerController;
class AMythicRiddenPawn;
class AMythicCharacter_Player;
class UMythicNpcKindDefinition;
class UMythicLivingWorldSubsystem;
class UMythicPersistentNPCRegistry;

USTRUCT()
struct MYTHIC_API FMythicDomesticFragment : public FMassFragment {
    GENERATED_BODY()

    FMythicEntityId Owner;
    FMythicEntityId Site;
    FVector Center = FVector::ZeroVector;
};

USTRUCT()
struct MYTHIC_API FMythicSaddleFragment : public FMassFragment {
    GENERATED_BODY()

    FName CustomName;
    int32 BondXP = 0;
    TWeakObjectPtr<AMythicRiddenPawn> Seat;
    bool bSelected = false;
    uint32 Revision = 1;
};

USTRUCT()
struct MYTHIC_API FMythicHusbandryFragment : public FMassFragment {
    GENERATED_BODY()

    double FedUntilTime = 0.;
    double LastSampleTime = 0.;
    float CarryoverSeconds = 0.f;
    // Ragged is reserved for hunting. Finished units keep their grade when the next feed changes.
    int32 Stored[3] = {};
    int64 Total() const { return int64(Stored[0]) + Stored[1] + Stored[2]; }
    EMythicYieldQuality FeedTier = EMythicYieldQuality::Common;
    FMythicLivestockGenome Genome;
};

struct MYTHIC_API FMythicPen {
    FMythicEntityId Id;
    FMythicEntityId Owner;
    FTransform Gate;
    FVector Center() const;
};

UCLASS()
class MYTHIC_API UMythicDomesticPopulation final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 2;

    struct FEntry {
        FMythicEntityId Id;
        FMythicDomesticFragment Home;
        FTransform Pose;
        FMythicHusbandryFragment Production;
        TOptional<FMythicSaddleFragment> Saddle;
    };

    struct FCheckpoint {
        TArray<FMythicPen> Sites;
        TArray<FEntry> Rows;
        TSet<FMythicEntityId> Subjects;
        TArray<FMythicCreaturePedData> Peds;
    };

    void Initialize(UMythicLivingWorldSubsystem& Living);
    FMassEntityHandle Add(const FMythicPedSpawnRequest& Request, FEntry Entry);
    FMythicEntityId PlaceMount(FGuid Placement, FGameplayTag Kind, const FTransform& Feet,
        const FMythicEntityId& Keeper = {});
    FMythicEntityId SelectedMount(const FMythicEntityId& Keeper) const;
    bool SelectMount(const FMythicEntityId& Keeper, const FMythicEntityId& Id);
    FMythicEntityId KeeperOf(const FMythicEntityId& Id) const;
    static void EndRide(FMassEntityHandle Animal, const AMythicRiddenPawn& Seat);
    bool CallMount(const FMythicEntityId& Keeper, const AMythicCharacter_Player& Rider, FText& Failure);
    const UMythicNpcKindDefinition* AvailableMount(FMassEntityHandle Entity, const FMythicEntityId& Keeper,
        const FVector& At, bool bCalling, FText* Failure = nullptr) const;
    FMassEntityHandle Find(const FMythicEntityId& Id) const { return Entities.FindRef(Id); }
    bool Owns(const FMythicEntityId& Id) const { return Entities.Contains(Id); }
    virtual UWorld* GetWorld() const override;
    FMythicEntityId Deploy(const FMythicEntityId& Keeper, const FTransform& Gate);
    bool Overlaps(const FVector& Location, float Radius) const;
    int32 CountSites(const FMythicEntityId& Keeper) const { return OwnerCounts.FindRef(Keeper); }
    const FMythicPen* FindPen(const FMythicEntityId& Site) const;
    FMassEntityHandle Presentation(const FMythicEntityId& Site) const;
    TConstArrayView<FMassEntityHandle> Members(const FMythicEntityId& Site) const;
    void RefreshPen(const FMythicEntityId& Site);
    void UpdateSites(FMassEntityManager& Manager, TConstArrayView<FVector> Eyes);
    void ReleaseSites(FMassEntityManager& Manager);
    bool HasSites() const { return !Pens.IsEmpty(); }

    virtual void GatherContextActions_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer>& Offers) const override;
    virtual bool CanExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag& Failure) const override;
    virtual bool ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag& Failure) override;

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    bool Prepare(FCheckpoint& Pending, const UMythicPersistentNPCRegistry& Identity, double WorldTime) const;
    void InstallCheckpoint(FCheckpoint&& Pending);
    bool Restore();

private:
    struct FSite {
        FMythicPen Pen;
        TArray<FMassEntityHandle> Herd;
        FMassEntityHandle View;
        uint32 Revision = 1;
    };

    bool Ride(AMythicPlayerController& Controller, FMassEntityHandle Entity, const UMythicNpcKindDefinition& Kind);
    struct FVisit;
    bool ResolveVisit(AController* Viewer, FMythicEntityPresentationInstance Subject, FVisit& Visit) const;
    void IndexSite(const FMythicPen& Pen);
    void ShowSites(FMassEntityManager& Manager, TConstArrayView<FMythicEntityId> NewSites);
    void HideSites(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Retiring);
    bool Collect(AMythicPlayerController& Controller, const FMythicPen& Pen);
    void Bind(FMassEntityManager& Manager, FMassEntityHandle Entity, const FEntry& Entry);
    void OnDeath(FName Signal, TConstArrayView<FMassEntityHandle> Dead);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> WorldOwner;
    TMap<FMythicEntityId, FMassEntityHandle> Entities;
    TMultiMap<FMythicEntityId, FMythicEntityId> Mounts;
    TMap<FMythicEntityId, FSite> Pens;
    TMap<FMythicEntityId, int32> OwnerCounts;
    TMultiMap<FIntPoint, FMythicEntityId> Sectors;
    TSet<FIntPoint> VisibleSectors;
    TSet<FIntPoint> NextSectors;
    bool bTending = false;
    FCheckpoint Restoring;
};
