#pragma once

#include "GameplayTagContainer.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicFarms.generated.h"

class UMythicBeehiveComponent;
class UMythicContextActionDefinition;
class UMythicCropDefinition;
class UMythicLivingWorldSubsystem;
struct FMythicCarriedStack;
struct FMythicWorldSite;
struct FRewardsToGive;

/** What grows on every farm plot and what every beehive holds. A bare plot and a full hive have no record. */
UCLASS()
class MYTHIC_API UMythicFarms final : public UObject, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FPlot {
        FVector Place = FVector::ZeroVector;
        /** Item definition of the seed. None while only a body feeds the soil. */
        FName Seed;
        int32 Stage = 0;
        /** Growth in this stage, in seconds on wet soil. */
        float StageSeconds = 0.f;
        /** From 0 for dry soil to 1. */
        float Moisture = 1.f;
        float WetSeconds = 0.f;
        float GrowSeconds = 0.f;
        /** How long the soil has been completely dry. */
        float DrySeconds = 0.f;
        bool bWithered = false;
        FGameplayTag Fertilizer;
        /** The kind of the body in the soil. */
        FGameplayTag Essence;
    };

    struct FHive {
        int32 Units = 0;
        /** Work on the next unit, in seconds. */
        float Progress = 0.f;
        double CheckedAt = 0.;
    };

    struct FCheckpoint {
        double CheckedAt = 0.;
        TMap<FMythicEntityId, FPlot> Plots;
        TMap<FMythicEntityId, FHive> Hives;
    };

    void Initialize(UMythicLivingWorldSubsystem& InLiving);
    void Start();
    void Stop();

    const FPlot* FindPlot(const FMythicEntityId& Id) const { return Plots.Find(Id); }
    const FHive* FindHive(const FMythicEntityId& Id) const { return Hives.Find(Id); }
    /** For a plot or a hive that a player packs up. */
    void Forget(const FMythicEntityId& Id);

    /** Calls Visit with the place of every crop that is ready to harvest. */
    void VisitRipe(TFunctionRef<void(const FVector&)> Visit) const;
    /** Sets the crops at the places that IsHit accepts back by some stages. Returns how many. */
    int32 Trample(int32 Stages, TFunctionRef<bool(const FVector&)> IsHit);

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual void GatherChoices(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;

    void OnSiteArrived(const FMythicEntityId& Id);
    void Update();
    void Grow(FPlot& Plot, float Seconds, bool bRaining) const;
    void Fill(FHive& Hive, const UMythicBeehiveComponent& Settings, double Now) const;
    /** Shows what stands on the plot. */
    void ShowCrop(const FMythicEntityId& Id) const;

    void OfferPlot(const FMythicParticipant& User, const FMythicEntityId& Id, const FMythicWorldSite& Site,
        TArray<FMythicWorldActionOffer>& Offers) const;
    /** Null for goods that are no seed. Reason says why a seed cannot be sown here and now. */
    const UMythicCropDefinition* CheckSeed(const FMythicParticipant& User, const FMythicCarriedStack& Stack, FGameplayTag& Reason) const;
    const FRewardsToGive* FindHoney(const FVector& Place, const UMythicBeehiveComponent& Settings) const;
    FMythicEntityId FindBody(const FVector& Place) const;
    int32 CountUnits(const FMythicEntityId& Id, const UMythicBeehiveComponent& Settings) const;

    /** Sows Chosen, or the first seed in the pack that can grow now. */
    void Plant(FMythicParticipant& User, FPlot& Plot, FName Chosen) const;
    void Harvest(FMythicParticipant& User, const FMythicEntityId& Id, const FMythicWorldSite& Site);
    void Bury(FMythicParticipant& User, FPlot& Plot) const;
    void Collect(FMythicParticipant& User, const FMythicEntityId& Id, const FMythicWorldSite& Site, const UMythicBeehiveComponent& Settings);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    /** Keeps the action assets loaded, because offers use them at once. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicContextActionDefinition>> LoadedActions;

    TMap<FMythicEntityId, FPlot> Plots;
    TMap<FMythicEntityId, FHive> Hives;
    /** World time up to which the plots have grown. */
    double CheckedAt = 0.;
    uint64 Cadence = 0;
};
