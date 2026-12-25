#pragma once

#include "GameplayTagContainer.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicFarms.generated.h"

class AMythicPlayerController;
class UMythicBeehiveComponent;
class UMythicContextActionDefinition;
class UMythicItemInstance;
class UMythicLivingWorldSubsystem;
struct FMythicWorldSite;

/** What grows on every farm plot and what every beehive holds. A bare plot and a full hive have no record. */
UCLASS()
class MYTHIC_API UMythicFarms final : public UObject, public IMythicContextActionProvider {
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
    void OnSiteArrived(const FMythicEntityId& Id);
    void Update();
    void Grow(FPlot& Plot, float Seconds, bool bRaining) const;
    void Fill(FHive& Hive, const UMythicBeehiveComponent& Settings, double Now) const;
    /** Shows what stands on the plot. */
    void ShowCrop(const FMythicEntityId& Id) const;

    void OfferPlot(const AMythicPlayerController& Player, const FMythicEntityId& Id, const FMythicWorldSite& Site,
        TArray<FMythicContextActionOffer>& Offers) const;
    /** A carried seed that can be planted now, or null with the reason. */
    UMythicItemInstance* FindSeed(const AMythicPlayerController& Player, FGameplayTag& Reason) const;
    static UMythicItemInstance* FindFertilizer(const AMythicPlayerController& Player);
    FMythicEntityId FindBody(const FVector& Place) const;
    int32 CountUnits(const FMythicEntityId& Id, const UMythicBeehiveComponent& Settings) const;

    void Plant(AMythicPlayerController& Player, FPlot& Plot) const;
    void Harvest(AMythicPlayerController& Player, const FMythicEntityId& Id, const FMythicWorldSite& Site);
    void Bury(AMythicPlayerController& Player, FPlot& Plot) const;
    void Collect(AMythicPlayerController& Player, const FMythicEntityId& Id, const FMythicWorldSite& Site, const UMythicBeehiveComponent& Settings);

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
