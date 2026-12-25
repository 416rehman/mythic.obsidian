#pragma once

#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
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
class MYTHIC_API UMythicDomesticPopulation final : public UObject, public IMythicWorldActionProvider {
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
        TArray<FMythicNpcSpawn> NpcRows;
    };

    void Initialize(UMythicLivingWorldSubsystem& Living);
    FMassEntityHandle Add(const FMythicNpcSpawnRequest& Request, FEntry Entry);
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
    TConstArrayView<FMassEntityHandle> Members(const FMythicEntityId& Site) const;
    void RefreshPen(const FMythicEntityId& Site);
    void ReleaseSites();

    /** Seats a player on a mount that AvailableMount allowed. */
    bool Ride(AMythicPlayerController& Controller, FMassEntityHandle Entity, const UMythicNpcKindDefinition& Kind);
    /** Seats an NPC on a mount that AvailableMount allowed. The NPC finds the way as before, at the mount's speed. */
    bool Ride(FMassEntityHandle Rider, FMassEntityHandle Entity, const UMythicNpcKindDefinition& Kind);
    /** Lets an NPC get down. The mount goes back to where it lives. Nothing happens when the NPC does not ride. */
    void Dismount(FMassEntityManager& Manager, FMassEntityHandle Rider);
    bool IsRiding(FMassEntityHandle Rider) const { return Riders.ContainsByPredicate([Rider](const FRider& Row) { return Row.Rider == Rider; }); }
    /** Keeps every mount under its NPC. Call before poses are published. */
    void FollowRiders(FMassEntityManager& Manager);

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    bool Prepare(FCheckpoint& Pending, const UMythicPersistentNPCRegistry& Identity, double WorldTime) const;
    void InstallCheckpoint(FCheckpoint&& Pending);
    bool Restore();

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;

    struct FSite {
        FMythicPen Pen;
        TArray<FMassEntityHandle> Herd;
        uint32 Revision = 1;
    };

    struct FRider {
        FMassEntityHandle Rider;
        FMassEntityHandle Mount;
        /** Centimeters from the ground to the feet of the rider. */
        float Height = 0.f;
        /** World time from which a rider without a way to go gets down. */
        double LeavesAt = 0.;
        /** How the rider moves on foot. */
        float Speed = 0.f;
        float RunSpeed = 0.f;
        float StrideScale = 1.f;
        float JumpHeight = 0.f;
        float Radius = 0.f;
    };

    void EndRide(FMassEntityManager& Manager, const FRider& Row);

    struct FVisit;
    bool ResolveVisit(const FMythicParticipant& User, const FMythicEntityId& Subject, FVisit& Visit) const;
    void AddPen(const FMythicPen& Pen);
    void RemovePen(const FMythicEntityId& Id);
    bool Collect(FMythicParticipant& User, const FMythicPen& Pen);
    void Bind(FMassEntityManager& Manager, FMassEntityHandle Entity, const FEntry& Entry);
    void OnDeath(FName Signal, TConstArrayView<FMassEntityHandle> Dead);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> WorldOwner;
    TMap<FMythicEntityId, FMassEntityHandle> Entities;
    TMultiMap<FMythicEntityId, FMythicEntityId> Mounts;
    TMap<FMythicEntityId, FSite> Pens;
    TMap<FMythicEntityId, int32> OwnerCounts;
    /** NPCs on a mount. Nobody else can use it meanwhile, and nothing of this is saved. */
    TArray<FRider> Riders;
    bool bTending = false;
    FCheckpoint Restoring;
};
