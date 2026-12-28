#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Mass/EntityHandle.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Hunting/MythicSkinningRules.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "MythicCorpses.generated.h"

class UMythicContainerInventory;
class UMythicCorpseSettings;
class UMythicLivingWorldSubsystem;
struct FMythicCorpseIdentity;
struct FMythicNpcHarvestYield;
struct FMythicNpcFrame;

/** The bodies of dead NPCs. Each one is a saved record with a site and no actor. */
UCLASS()
class MYTHIC_API UMythicCorpses final : public UObject, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 5;

    struct FRecord {
        /** Tells this death from any other. Its goods carry the same one. */
        FGuid Incident;
        FGameplayTag Kind;
        /** What the dead person did for a living, and whose side they were on. */
        FGameplayTag Role;
        FGameplayTag Faction;
        /** Combat rank at death. Higher ranks lie longer and give more hides. */
        int32 Tier = 0;
        FMythicKillContext KillContext;
        /** World time in seconds. */
        double DiedAt = 0.;
        /** The first hunter's skill decides the grade of every later hide. */
        FMythicSkinningProgress Harvest;
        bool bSkinned = false;
        /** Nourishment that predators took from it. */
        float Eaten = 0.f;
        /** True once somebody knows of this death who can tell others. */
        bool bKnown = false;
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
    /** Somebody saw how they died, so nobody has to report the body. */
    void MarkKnown(const FMythicEntityId& Id);
    /** True while a dead person lies there whom nobody has found. */
    bool IsUnfound(const FMythicEntityId& Id) const;
    /** A predator takes a bite. The answer is what it got, which is less when little is left. */
    float Eat(const FMythicEntityId& Id, float Nourishment);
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

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    struct FSpread {
        EMythicDecompStage Stage = EMythicDecompStage::Fresh;
        TArray<uint64> Areas;
    };

    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;
    /** Whoever comes across a dead person learns of the death. The first one reports it and calls out. */
    virtual void NoteSeen(const FMythicParticipant& By, const FMythicEntityId& Subject) override;

    /** Nourishment in a whole body of this size. */
    float MeasureFlesh(const FRecord& Record) const;
    /** What is left of it to eat. Bones feed nobody. */
    float FindFlesh(const FRecord& Record) const;
    /** True for a kind without hands that preys on the dead one. */
    bool Feeds(const FMythicParticipant& User, const FRecord& Record) const;
    /** Hungry predators that smell a body come to it. */
    void DrawPredators();
    /** What is left for a hunter to take off a body. */
    const FMythicNpcHarvestYield* FindYield(const FRecord& Record) const;
    bool AddSite(const FMythicEntityId& Id);
    void HandlePutAway(const FMythicEntityId& Id);
    bool Skin(const FMythicEntityId& Id, FMythicParticipant& User);
    /** Lets a hungry predator eat its fill. */
    bool Feast(const FMythicEntityId& Id, const FMythicParticipant& User);
    /** What somebody can expect to find on a body they have not searched. */
    TArray<FMythicOfferedGoods> FindGoods(const FMythicEntityId& Id) const;
    /** The hides that came off, or nothing when they cannot be made. */
    TArray<MythicStores::FTaken> FillHides(FRecord& Record, UMythicContainerInventory& Goods);
    double GetDecayTime(const FRecord& Record) const;
    /** World time at which the body reaches its next stage or is due to go. */
    double GetNextChange(const FRecord& Record, double Now) const;
    /** Makes the influences of a body fit its stage. A body that is gone spreads nothing. */
    void Spread(const FMythicEntityId& Id);
    /** Wakes when the next body changes. Bodies that are overdue wait until Earliest. */
    void ScheduleDecay(double Earliest = 0.);
    void Decay();

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    UPROPERTY(Transient)
    TObjectPtr<UMythicCorpseSettings> Settings;

    TMap<FMythicEntityId, FRecord> Records;
    /** What each body spreads at its stage. */
    TMap<FMythicEntityId, FSpread> Spreads;
    uint64 DecayHandle = 0;
    uint64 ScentHandle = 0;
    double DecayAt = 0.;
};
