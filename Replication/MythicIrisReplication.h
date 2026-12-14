#pragma once

#include "CoreMinimal.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Iris/ReplicationSystem/NetObjectGroupHandle.h"
#include "MythicIrisReplication.generated.h"

class AActor;
class AMythicHarvestReplicationCell;
class APlayerController;
class UReplicationSystem;
class UWorld;

/** Configuration object registered alongside UMythicHarvestCellNetObjectFilter; cell bounds come from configured harvest cell actors. */
UCLASS(Transient, Config = Engine)
class MYTHIC_API UMythicHarvestCellNetObjectFilterConfig final : public UNetObjectFilterConfig {
    GENERATED_BODY()
};

/**
 * Spatial Iris net filter for harvest replication cells matching AMythicHarvestReplicationCell::IsNetRelevantFor.
 * Evaluates horizontal 2D XY distance only so deep caverns and surface nodes share cell relevance when configured.
 */
UCLASS(Transient)
class MYTHIC_API UMythicHarvestCellNetObjectFilter final : public UNetObjectFilter {
    GENERATED_BODY()

public:
    /** Updates cached 2D bounds for Cell across every server Iris replication system in Cell's world. */
    static void SyncCell(const AMythicHarvestReplicationCell &Cell, const FVector &Center, double CullDistanceSquared);

    /** Evaluates 2D XY distance relevance against active viewer coordinates while rejecting unconfigured cells. */
    static bool EvaluateCell2DRelevance(
        const FVector2D &CellCenterXY, double CullDistanceSquared, TConstArrayView<FVector> ViewLocations);

    /** Stores configured bounds for the replicated net handle within this filter instance. */
    void UpdateCell(UE::Net::FNetRefHandle NetRefHandle, const FVector2D &CenterXY, double CullDistanceSquared);

protected:
    virtual void OnInit(const FNetObjectFilterInitParams &Params) override;
    virtual void OnDeinit() override;
    virtual void OnMaxInternalNetRefIndexIncreased(UE::Net::FInternalNetRefIndex NewMaxInternalIndex) override {}
    virtual bool AddObject(UE::Net::FInternalNetRefIndex ObjectIndex, FNetObjectFilterAddObjectParams &Params) override;
    virtual void RemoveObject(UE::Net::FInternalNetRefIndex ObjectIndex, const FNetObjectFilteringInfo &Info) override;
    virtual void UpdateObjects(FNetObjectFilterUpdateParams &Params) override {}
    virtual void Filter(FNetObjectFilteringParams &Params) override;

private:
    struct FCellBounds {
        FVector2D CenterXY = FVector2D::ZeroVector;
        double CullDistanceSquared = 0.0;
    };

    TMap<UE::Net::FInternalNetRefIndex, FCellBounds> ConfiguredCells;
};

/**
 * Manages one per-viewer Iris exclusion filter group so a viewer with a confirmed Mass presentation lease
 * skips replicating the redundant embodied actor without affecting any co-op teammate connection.
 */
struct MYTHIC_API FMythicIrisViewerExclusion {
    ~FMythicIrisViewerExclusion();

    /** Reconciles the Iris exclusion group membership for Viewer against DesiredExcluded. */
    void Sync(UWorld &World, const APlayerController &Viewer, const TSet<const AActor *> &DesiredExcluded);

    /** Immediately removes Actor from this viewer's exclusion group so pending actor wakes replicate cleanly. */
    void Unsuppress(const AActor &Actor);

    /** Destroys any bound Iris exclusion group and clears cached membership. */
    void Reset();

    /** Returns true while Actor is currently registered in this viewer's active exclusion group. */
    bool Contains(const AActor *Actor) const { return Actor && ExcludedActors.Contains(Actor); }

private:
    TSet<TWeakObjectPtr<const AActor>> ExcludedActors;
#if UE_WITH_IRIS
    UE::Net::FNetObjectGroupHandle GroupHandle;
    TWeakObjectPtr<UReplicationSystem> BoundReplicationSystem;
    uint32 BoundConnectionId = 0;
#endif
};

namespace MythicIris {
    /** Adds or removes Actor from every server ReplicationSystem's NotReplicated exclusion group. */
    MYTHIC_API void SetActorReplicationExcluded(const AActor &Actor, bool bExcluded);

    /** Returns true when Actor is currently excluded via Iris's NotReplicated net object group on any server driver. */
    MYTHIC_API bool IsActorReplicationExcluded(const AActor &Actor);

    /** Pushes configured 2D bounds for Cell to all active UMythicHarvestCellNetObjectFilter instances in Cell's world. */
    MYTHIC_API void SyncHarvestCellFilter(
        const AMythicHarvestReplicationCell &Cell, const FVector &Center, double CullDistanceSquared);
}
