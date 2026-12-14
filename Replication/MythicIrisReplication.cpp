#include "Replication/MythicIrisReplication.h"

#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "World/Harvesting/MythicHarvestReplicationCell.h"

#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/ObjectReplicationBridgeConfig.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#endif

namespace {
FName ResolveHarvestCellFilterName() {
#if UE_WITH_IRIS
    const FName CellClassPath(*AMythicHarvestReplicationCell::StaticClass()->GetPathName());
    if (const UObjectReplicationBridgeConfig *BridgeConfig = UObjectReplicationBridgeConfig::GetConfig()) {
        for (const FObjectReplicationBridgeFilterConfig &Row : BridgeConfig->GetFilterConfigs()) {
            if (Row.ClassName == CellClassPath) {
                return Row.DynamicFilterName;
            }
        }
    }
#endif
    return NAME_None;
}

bool IsFiniteVector3(const FVector &Value) {
    return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
}
}

void UMythicHarvestCellNetObjectFilter::SyncCell(
    const AMythicHarvestReplicationCell &Cell, const FVector &Center, double CullDistanceSquared) {
#if UE_WITH_IRIS
    const UWorld *World = Cell.GetWorld();
    if (!World) {
        return;
    }
    const FName FilterName = ResolveHarvestCellFilterName();
    if (FilterName.IsNone()) {
        return;
    }
    const FVector2D CenterXY(Center.X, Center.Y);
    UE::Net::FReplicationSystemUtil::ForEachServerSystemAndBridge(
        World, [&Cell, CenterXY, CullDistanceSquared, FilterName](UReplicationSystem *RepSystem, UEngineReplicationBridge *Bridge) {
            if (!RepSystem || !Bridge) {
                return;
            }
            if (auto *Filter = Cast<UMythicHarvestCellNetObjectFilter>(RepSystem->GetFilter(FilterName))) {
                const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(&Cell);
                if (Handle.IsValid()) {
                    Filter->UpdateCell(Handle, CenterXY, CullDistanceSquared);
                }
            }
        });
#endif
}

bool UMythicHarvestCellNetObjectFilter::EvaluateCell2DRelevance(
    const FVector2D &CellCenterXY, double CullDistanceSquared, TConstArrayView<FVector> ViewLocations) {
    if (!FMath::IsFinite(CullDistanceSquared) || CullDistanceSquared <= 0.0
        || !FMath::IsFinite(CellCenterXY.X) || !FMath::IsFinite(CellCenterXY.Y)) {
        return false;
    }
    for (const FVector &ViewPos : ViewLocations) {
        if (!IsFiniteVector3(ViewPos)) {
            continue;
        }
        const double DeltaX = CellCenterXY.X - ViewPos.X;
        const double DeltaY = CellCenterXY.Y - ViewPos.Y;
        if (DeltaX * DeltaX + DeltaY * DeltaY <= CullDistanceSquared) {
            return true;
        }
    }
    return false;
}

void UMythicHarvestCellNetObjectFilter::UpdateCell(
    UE::Net::FNetRefHandle NetRefHandle, const FVector2D &CenterXY, double CullDistanceSquared) {
    const UE::Net::FInternalNetRefIndex ObjectIndex = GetObjectIndex(NetRefHandle);
    if (ObjectIndex == UE::Net::InvalidInternalNetRefIndex) {
        return;
    }
    if (!FMath::IsFinite(CullDistanceSquared) || CullDistanceSquared <= 0.0
        || !FMath::IsFinite(CenterXY.X) || !FMath::IsFinite(CenterXY.Y)) {
        ConfiguredCells.Remove(ObjectIndex);
        return;
    }
    ConfiguredCells.Add(ObjectIndex, {CenterXY, CullDistanceSquared});
}

void UMythicHarvestCellNetObjectFilter::OnInit(const FNetObjectFilterInitParams &) {
    AddFilterTraits(ENetFilterTraits::Spatial);
}

void UMythicHarvestCellNetObjectFilter::OnDeinit() {
    ConfiguredCells.Reset();
}

bool UMythicHarvestCellNetObjectFilter::AddObject(UE::Net::FInternalNetRefIndex, FNetObjectFilterAddObjectParams &) {
    // Cells stay excluded until ConfigureSpatialCell supplies immutable bounds and CullDistanceSquared.
    return true;
}

void UMythicHarvestCellNetObjectFilter::RemoveObject(
    UE::Net::FInternalNetRefIndex ObjectIndex, const FNetObjectFilteringInfo &) {
    ConfiguredCells.Remove(ObjectIndex);
}

void UMythicHarvestCellNetObjectFilter::Filter(FNetObjectFilteringParams &Params) {
    Params.OutAllowedObjects.ClearAllBits();
    if (ConfiguredCells.IsEmpty() || Params.View.Views.IsEmpty()) {
        return;
    }
    TArray<FVector, TInlineAllocator<UE_IRIS_INLINE_VIEWS_PER_CONNECTION>> ViewPositions;
    ViewPositions.Reserve(Params.View.Views.Num());
    for (const UE::Net::FReplicationView::FView &View : Params.View.Views) {
        ViewPositions.Add(View.Pos);
    }
    for (const TPair<UE::Net::FInternalNetRefIndex, FCellBounds> &Entry : ConfiguredCells) {
        if (!IsObjectFiltered(Entry.Key)) {
            continue;
        }
        if (EvaluateCell2DRelevance(Entry.Value.CenterXY, Entry.Value.CullDistanceSquared, ViewPositions)) {
            Params.OutAllowedObjects.SetBit(Entry.Key);
        }
    }
}

FMythicIrisViewerExclusion::~FMythicIrisViewerExclusion() {
    Reset();
}

void FMythicIrisViewerExclusion::Sync(
    UWorld &World, const APlayerController &Viewer, const TSet<const AActor *> &DesiredExcluded) {
#if UE_WITH_IRIS
    UReplicationSystem *RepSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(&World);
    UEngineReplicationBridge *Bridge = UE::Net::FReplicationSystemUtil::GetEngineReplicationBridge(&World);
    if (!RepSystem || !Bridge || !RepSystem->IsServer()) {
        Reset();
        return;
    }
    if (DesiredExcluded.IsEmpty() && ExcludedActors.IsEmpty() && !GroupHandle.IsValid()) {
        return;
    }
    const UNetConnection *NetConn = Viewer.GetNetConnection();
    if (!NetConn || !NetConn->GetConnectionHandle().IsValid()) {
        Reset();
        return;
    }
    const uint32 ConnectionId = NetConn->GetConnectionHandle().GetParentConnectionId();
    if (BoundReplicationSystem.Get() != RepSystem || BoundConnectionId != ConnectionId
        || !GroupHandle.IsValid() || !RepSystem->IsValidGroup(GroupHandle)) {
        Reset();
        if (DesiredExcluded.IsEmpty()) {
            return;
        }
        GroupHandle = RepSystem->CreateGroup(FName(*FString::Printf(TEXT("MythicMassSuppress_%u"), ConnectionId)));
        if (!GroupHandle.IsValid()) {
            return;
        }
        RepSystem->AddExclusionFilterGroup(GroupHandle);
        RepSystem->SetGroupFilterStatus(GroupHandle, UE::Net::ENetFilterStatus::Allow);
        RepSystem->SetGroupFilterStatus(GroupHandle, ConnectionId, UE::Net::ENetFilterStatus::Disallow);
        BoundReplicationSystem = RepSystem;
        BoundConnectionId = ConnectionId;
    }

    TArray<TWeakObjectPtr<const AActor>, TInlineAllocator<16>> ToRemove;
    for (const TWeakObjectPtr<const AActor> &ActorPtr : ExcludedActors) {
        const AActor *Actor = ActorPtr.Get();
        if (!Actor || !DesiredExcluded.Contains(Actor)) {
            ToRemove.Add(ActorPtr);
        }
    }
    for (const TWeakObjectPtr<const AActor> &ActorPtr : ToRemove) {
        if (const AActor *Actor = ActorPtr.Get()) {
            const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(Actor);
            if (Handle.IsValid()) {
                RepSystem->RemoveFromGroup(GroupHandle, Handle);
            }
        }
        ExcludedActors.Remove(ActorPtr);
    }

    for (const AActor *Actor : DesiredExcluded) {
        if (!Actor || ExcludedActors.Contains(Actor)) {
            continue;
        }
        const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(Actor);
        if (Handle.IsValid()) {
            RepSystem->AddToGroup(GroupHandle, Handle);
            ExcludedActors.Add(Actor);
        }
    }
#endif
}

void FMythicIrisViewerExclusion::Unsuppress(const AActor &Actor) {
#if UE_WITH_IRIS
    if (!ExcludedActors.Remove(&Actor)) {
        return;
    }
    UReplicationSystem *RepSystem = BoundReplicationSystem.Get();
    if (!RepSystem || !GroupHandle.IsValid() || !RepSystem->IsValidGroup(GroupHandle)) {
        return;
    }
    const UEngineReplicationBridge *Bridge = RepSystem->GetReplicationBridgeAs<UEngineReplicationBridge>();
    const UE::Net::FNetRefHandle Handle = Bridge ? Bridge->GetReplicatedRefHandle(&Actor) : UE::Net::FNetRefHandle();
    if (Handle.IsValid()) {
        RepSystem->RemoveFromGroup(GroupHandle, Handle);
    }
#endif
}

void FMythicIrisViewerExclusion::Reset() {
    ExcludedActors.Reset();
#if UE_WITH_IRIS
    if (UReplicationSystem *RepSystem = BoundReplicationSystem.Get()) {
        if (GroupHandle.IsValid() && RepSystem->IsValidGroup(GroupHandle)) {
            RepSystem->DestroyGroup(GroupHandle);
        }
    }
    GroupHandle = UE::Net::FNetObjectGroupHandle();
    BoundReplicationSystem.Reset();
    BoundConnectionId = 0;
#endif
}

void MythicIris::SetActorReplicationExcluded(const AActor &Actor, bool bExcluded) {
#if UE_WITH_IRIS
    const UWorld *World = Actor.GetWorld();
    if (!World) {
        return;
    }
    UE::Net::FReplicationSystemUtil::ForEachServerSystemAndBridge(
        World, [&Actor, bExcluded](UReplicationSystem *RepSystem, UEngineReplicationBridge *Bridge) {
            if (!RepSystem || !Bridge) {
                return;
            }
            const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(&Actor);
            const UE::Net::FNetObjectGroupHandle NotReplicatedGroup = RepSystem->GetNotReplicatedNetObjectGroup();
            if (!Handle.IsValid() || !NotReplicatedGroup.IsValid()) {
                return;
            }
            if (bExcluded) {
                RepSystem->AddToGroup(NotReplicatedGroup, Handle);
            } else {
                RepSystem->RemoveFromGroup(NotReplicatedGroup, Handle);
            }
        });
#endif
}

bool MythicIris::IsActorReplicationExcluded(const AActor &Actor) {
#if UE_WITH_IRIS
    const UWorld *World = Actor.GetWorld();
    if (!World) {
        return false;
    }
    bool bExcluded = false;
    UE::Net::FReplicationSystemUtil::ForEachServerSystemAndBridge(
        World, [&Actor, &bExcluded](UReplicationSystem *RepSystem, UEngineReplicationBridge *Bridge) {
            if (!RepSystem || !Bridge) {
                return;
            }
            const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(&Actor);
            const UE::Net::FNetObjectGroupHandle NotReplicatedGroup = RepSystem->GetNotReplicatedNetObjectGroup();
            if (Handle.IsValid() && NotReplicatedGroup.IsValid()
                && RepSystem->IsInGroup(NotReplicatedGroup, Handle)) {
                bExcluded = true;
            }
        });
    return bExcluded;
#else
    return false;
#endif
}

void MythicIris::SyncHarvestCellFilter(
    const AMythicHarvestReplicationCell &Cell, const FVector &Center, double CullDistanceSquared) {
    UMythicHarvestCellNetObjectFilter::SyncCell(Cell, Center, CullDistanceSquared);
}
