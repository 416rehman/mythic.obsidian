#include "Replication/MythicNpcReplication.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/NetConnection.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Itemization/Loot/MythicWorldItemVisualSubsystem.h"
#include "Mass/MythicNpcPresentation.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassSpawnerSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/PhysicsSettings.h"
#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#endif
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCorpseFallSubsystem.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Props/MythicPropSubsystem.h"
#include "World/Sites/MythicWorldSites.h"
#include <atomic>

namespace {

const FMythicMassRowEventTuning& EventTuning(const FMythicNpcFrame& Frame) {
    return UMythicPopulationSettings::Get().LayersFor(Frame.Rig);
}

bool Dies(const FMythicMassRowEventChannel& Before, const FMythicMassRowEventChannel& After) {
    return After.HasKind(EMythicMassRowEventKind::Death) && !Before.HasKind(EMythicMassRowEventKind::Death);
}

uint16 CentimetersPerSecond(double Speed) {
    return static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(Speed), 0, static_cast<int32>(MAX_uint16)));
}

void ReadMotion(FMythicNpcView& View, const FTransformFragment& Pose, const FMassVelocityFragment& Velocity,
                const FMythicNpcAgentFragment& Agent) {
    const FTransform Mesh = View.MeshOffset * Pose.GetTransform();
    auto& Motion = View.Frame.Motion;
    const bool bAirborne = Agent.IsAirborne();
    if (!bAirborne) Motion.Flight.Reset();
    Motion.Location = Mesh.GetLocation().GridSnap(0.1);
    FQuat Facing = Mesh.GetRotation();
    if (!bAirborne && View.GroundAlignment > 0.f && Agent.Floor.Normal.Z < 1.f) {
        const auto Up = FMath::Lerp(FVector::UpVector, FVector(Agent.Floor.Normal), View.GroundAlignment).GetSafeNormal();
        Facing = FQuat::FindBetweenNormals(FVector::UpVector, Up) * Facing;
    }
    Motion.Face(Facing.Rotator());
    Motion.Speed = CentimetersPerSecond(Velocity.Value.Size());
    Motion.bEngaged = Agent.bEngaged;
}
}

void FMythicNpcMotion::Face(const FRotator& Facing) {
    Yaw = FRotator::CompressAxisToShort(Facing.Yaw);
    Pitch = FRotator::CompressAxisToByte(Facing.Pitch);
    Roll = FRotator::CompressAxisToByte(Facing.Roll);
}

FPrimaryAssetId FMythicNpcFrame::Cover() const {
    return PublicIdentity.IsNone() ? FPrimaryAssetId{} :
        FPrimaryAssetId(UMythicEntityIdentityDefinition::PrimaryAssetType, PublicIdentity);
}

bool FMythicNpcFrame::Intersects(const FMythicMassViewer& Viewer, float Lead) const {
    const FVector Center = Motion.Location + FVector::UpVector * (AnchorHeight - ContactHalfHeight);
    const double Radius = ContactRadius + ContactHalfHeight + FMath::Max(Run, Motion.Speed) * Lead;
    return Viewer.Intersects(Center, Radius);
}

bool FMythicNpcFrame::CanDeferStride(const FMythicNpcFrame& Published, const FMythicMassViewer& Viewer, float Lead) const {
    // Turning toward either position needs a fresh pose before the client submits tracks.
    return Motion.Speed && Motion.bEngaged == Published.Motion.bEngaged && !Viewer.bLoading
        && !Intersects(Viewer, Lead) && !Published.Intersects(Viewer, Lead);
}

FTransform FMythicNpcFrame::Pose() const {
    const FRotator Facing(FRotator::DecompressAxisFromByte(Motion.Pitch), FRotator::DecompressAxisFromShort(Motion.Yaw),
        FRotator::DecompressAxisFromByte(Motion.Roll));
    return FTransform(Facing, Motion.Location, FVector(Scale));
}

FTransform FMythicNpcView::Sample(double Now) const {
    FTransform Target = Frame.Pose();
    if (Frame.Motion.Flight && Frame.Vitality) {
        Target.SetLocation(Frame.Motion.Flight->Sample(Now));
        return Target;
    }
    if (Interval <= 0. || Now >= ReceivedAt + Interval) return Target;
    FTransform Blend;
    Blend.Blend(Previous, Target, static_cast<float>(FMath::Clamp((Now - ReceivedAt) / Interval, 0., 1.)));
    return Blend;
}

FMythicCombatCapsule FMythicNpcView::ContactAt(double Now) const {
    const auto Center = Sample(Now).GetLocation() + FVector::UpVector * (Frame.AnchorHeight - Frame.ContactHalfHeight);
    return {Center, float(Frame.ContactRadius), float(Frame.ContactHalfHeight)};
}

bool UMythicNpcReplicationSubsystem::HasVisibleContact(const FVector& Eye, const FVector& Origin,
    const FVector& Direction, double Length, FMythicEntityPresentationInstance* Closest) const {
    if (Closest) Closest->Reset();
    UWorld* World = GetWorld();
    const double Now = UMythicClockSubsystem::Now(*World);
    for (const auto& [Entity, View] : Views) {
        const auto& Frame = View.Frame;
        if (!Frame.ContactRadius || !Frame.Vitality) continue;
        const auto Capsule = View.ContactAt(Now);
        if (FVector::DotProduct(Capsule.Center - Eye, Direction) < 0.) continue;
        float Distance;
        FVector Point, Normal;
        if (FMythicCombatCapsule::IntersectRay(Origin, Direction, Length, Capsule, 0.f, Distance, Point, Normal)
            && FMythicEntityPresentationView(World, Frame.Instance).IsVisible()) {
            if (!Closest) return true;
            *Closest = Frame.Instance;
            Length = Distance;
        }
    }
    return Closest && Closest->IsValid();
}

void FMythicNpcSnapshot::Publish(const FMythicNpcFrame& Frame, uint32 Sequence, bool bEvents, bool bOutfit) {
    static std::atomic<uint64> Next{1};
    if (!Serial || !Value.HasSameLook(Frame)) Value = Frame;
    else {
        Value.Vitality = Frame.Vitality;
        Value.Motion = Frame.Motion;
        if (bEvents) Value.Events = Frame.Events;
        if (bOutfit) Value.Outfit = Frame.Outfit;
    }
    Value.MotionSequence = Sequence;
    Serial = Next.fetch_add(1, std::memory_order_relaxed);
}

FMythicNpcBubbleSerializer::FMythicNpcBubbleSerializer() {
    SetDeltaSerializationEnabled(true);
    Handler.Initialize(Items, *this);
}

AMythicNpcBubble::AMythicNpcBubble(const FObjectInitializer& Initializer) : Super(Initializer) {
    Serializers.Add(&Rows);
}

void AMythicNpcBubble::BeginPlay() {
    Super::BeginPlay();
    if (!HasAuthority() || GetNetMode() == NM_Standalone) return;
    // Iris writes the large membership update first at flush. Dispatch poses before that transfer starts.
    Dispatch = GetWorld()->OnTickDispatch().AddUObject(this, &AMythicNpcBubble::SendPoses);
#if UE_WITH_IRIS
    if (auto* System = UE::Net::FReplicationSystemUtil::GetReplicationSystem(GetWorld())) {
        System->SetRPCSendPolicyFlags(FindFunctionChecked(GET_FUNCTION_NAME_CHECKED(AMythicNpcBubble, ClientPoses)),
            UE::Net::ENetObjectAttachmentSendPolicyFlags::SendImmediate);
    }
#endif
}

void AMythicNpcBubble::EndPlay(EEndPlayReason::Type Reason) {
    if (Dispatch.IsValid()) GetWorld()->OnTickDispatch().Remove(Dispatch);
    Super::EndPlay(Reason);
}

void AMythicNpcBubble::OnRep_Owner() {
    Super::OnRep_Owner();
    // A pose sent out of band can overtake replication of the bubble itself.
    if (GetNetMode() == NM_Client && HasLocalNetOwner()) ServerConfirmBubble();
}

void AMythicNpcBubble::ServerConfirmBubble_Implementation() {
    bPosesReady = true;
#if UE_REPLICATION_COMPILE_SERVER_CODE
    SendFrame.Frame = MAX_uint64;
#endif
}

void FMythicNpcPoseQueue::Update(FMassNetworkID Id, const FMythicNpcFrame& Frame, double Deadline, bool bNewEvents) {
    auto& Entry = Pending.FindOrAdd(Id);
    auto& Pose = Entry.Pose;
    if (Pose.NetId != Id || Pose.Generation != Frame.Instance.EmbodimentGeneration) {
        Pose.NetId = Id;
        Pose.Generation = Frame.Instance.EmbodimentGeneration;
        Pose.Events.Reset();
        Entry.Deadline = Deadline;
    }
    Entry.Deadline = FMath::Min(Entry.Deadline, Deadline);
    Pose.Motion = Frame.Motion;
    if (bNewEvents || !Pose.Events.Events.IsEmpty()) Pose.Events = Frame.Events;
}

void FMythicNpcPoseQueue::TakePacket(int32 Bytes, TArray<FMythicNpcPoseUpdate>& Out) {
    Out.Reset();
    if (Pending.IsEmpty()) return;
    Order.Reset(Pending.Num());
    for (auto& Pair : Pending) Order.Add(&Pair.Value);
    Order.Sort([](const FEntry& A, const FEntry& B) { return A.Deadline < B.Deadline; });

    // Iris allows one packet in PostTickDispatch. Reserve one pose for headers.
    const int32 Budget = Bytes - static_cast<int32>(sizeof(FMythicNpcPoseUpdate));
    int32 Remaining = Budget;
    for (FEntry* Entry : Order) {
        auto& Pose = Entry->Pose;
        const int64 Size = sizeof(Pose) - (Pose.Motion.Flight ? 0 : sizeof(FMythicNpcFlightPath))
            + int64(Pose.Events.Events.Num()) * sizeof(FMythicMassRowEvent);
        if (Size > Budget) {
            Pending.Remove(Pose.NetId); // The full row still delivers oversized event histories.
            continue;
        }
        if (Size > Remaining) break;
        Remaining -= static_cast<int32>(Size);
        Out.Add(MoveTemp(Pose));
        Pending.Remove(Out.Last().NetId);
    }
}

void AMythicNpcBubble::SendPoses(float) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    SendFrame.Frame = MAX_uint64;
#endif
    if (const auto* Connection = GetNetConnection(); Connection && Connection->IsNetReady()) {
        Poses.TakePacket(Connection->GetMaxSingleBunchSizeBits() / 8, Batch);
        if (!Batch.IsEmpty()) ClientPoses(Sequence, Batch);
    }
    ++Sequence;
}

void AMythicNpcBubble::ClientPoses_Implementation(uint32 Stamp, const TArray<FMythicNpcPoseUpdate>& Updates) {
    if (GetNetMode() != NM_Client) return;
    if (auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->ReceivePoses(Stamp, Updates);
}

void AMythicNpcBubble::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicNpcBubble, Rows, Params);
}

#if UE_REPLICATION_COMPILE_CLIENT_CODE
namespace {
auto ReceiveFrames(UWorld& World) {
    return [Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()](
            const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent, int32 = INDEX_NONE) {
        if (Views) Views->Receive(Entity.GetEntity(), Agent.Snapshot.Read());
    };
}
}

void FMythicNpcBubbleHandler::PostReplicatedAdd(TArrayView<int32> Indices, int32 FinalSize) {
    // Iris can restore the same row after a partial removal. Mass expects a newer ID on reentry.
    if (!AgentsRemoveDataMap.IsEmpty()) {
        auto* Replication = Serializer->GetReplicationSubsystem();
        for (const int32 Index : Indices) {
            const auto& Item = (*Agents)[Index];
            const auto Id = Item.Agent.GetNetID();
            if (!AgentsRemoveDataMap.Contains(Id)) continue;
            const auto* Previous = Replication->FindMassEntityInfo(Id);
            if (Previous && !Previous->Entity.IsSet() && Previous->ReplicationID == Item.ReplicationID) {
                AgentsRemoveDataMap.Remove(Id);
                Replication->RemoveFromEntityInfoMap(Id);
            }
        }
    }
    const auto Receive = ReceiveFrames(*GetWorld());
    PostReplicatedAddHelper(Indices, [](FMassEntityQuery&) {}, [](FMassExecutionContext&) {}, Receive, Receive);
}

void FMythicNpcBubbleHandler::PostReplicatedChange(TArrayView<int32> Indices, int32 FinalSize) {
    PostReplicatedChangeHelper(Indices, ReceiveFrames(*GetWorld()));
}
#endif

#if UE_REPLICATION_COMPILE_SERVER_CODE
const AMythicNpcBubble::FSendFrame& AMythicNpcBubble::PrepareSend(UWorld& World) {
    const auto Now = World.GetRealTimeSeconds();
    if (SendFrame.Frame == GFrameCounter && SendFrame.Time == Now) return SendFrame;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcClientFrame);
    const auto* Controller = Cast<APlayerController>(GetOwner());
    const APawn* Viewer = Controller && bPosesReady ? Controller->GetPawn() : nullptr;
    const auto& Settings = UMythicPopulationSettings::Get();
    SendFrame.Frame = GFrameCounter;
    SendFrame.Time = Now;
    SendFrame.Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    SendFrame.Eye = Viewer ? FMythicMassViewers::Read(World).Find(*Controller) : nullptr;
    SendFrame.Viewer = Controller;
    SendFrame.Origin = Viewer ? Viewer->GetActorLocation() : FVector::ZeroVector;
    SendFrame.bHasViewer = Viewer != nullptr;
    SendFrame.Lead = Settings.PreparationLookaheadSeconds + Settings.Presentation.RefreshIntervalSeconds;
    SendFrame.RangeSq = FMath::Square(GetDefault<UMythicCombatSettings>()->ContactProxy.ActivationDistanceCm);
    SendFrame.bUpdateRequested = false;
    return SendFrame;
}

void AMythicNpcBubble::RequestSend() {
    if (SendFrame.bUpdateRequested) return;
    SendFrame.bUpdateRequested = true;
    ForceNetUpdate();
}

void AMythicNpcBubble::RemoveAgent(FMassReplicatedAgentHandle Handle) {
    Poses.Remove(Handler().GetAgentItem(Handle).Agent.GetNetID());
    Handler().RemoveAgentChecked(Handle);
}
#endif

UMythicNpcReplicationRemovalObserver::UMythicNpcReplicationRemovalObserver() : Agents(*this) {
    ObservedTypes.Add(FMassReplicatedAgentFragment::StaticStruct());
    ObservedOperations = EMassObservedOperationFlags::DestroyEntity;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
}

void UMythicNpcReplicationRemovalObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>&) {
    Agents.AddRequirement<FMassReplicatedAgentFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddConstSharedRequirement<FMassReplicationParameters>();
}

void UMythicNpcReplicationRemovalObserver::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    auto* Views = UWorld::GetSubsystem<UMythicNpcReplicationSubsystem>(Manager.GetWorld());
    if (!Views) return;
    Removed.Reset();
    Agents.ForEachEntityChunk(Context, [this](FMassExecutionContext& Chunk) {
        if (Chunk.GetConstSharedFragment<FMassReplicationParameters>().ReplicatorClass == UMythicNpcReplicator::StaticClass()) {
            Removed.Append(Chunk.GetEntities());
        }
    });
    Views->Forget(Removed);
}

void UMythicNpcReplicator::AddRequirements(FMassEntityQuery& Query) {
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcReplicator::ProcessClientReplication(FMassExecutionContext& Context, FMassReplicationContext& Replication) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcReplication);
    const auto& Params = Context.GetConstSharedFragment<FMassReplicationParameters>();
    auto& Shared = Context.GetMutableSharedFragment<FMassReplicationSharedFragment>();
    auto& Bubble = Shared.GetTypedClientBubbleInfoChecked<AMythicNpcBubble>(Shared.CurrentClientHandle);
    const auto& Client = Bubble.PrepareSend(Replication.World);
    auto& Handler = Bubble.Handler();
    auto Agents = Context.GetMutableFragmentView<FMassReplicatedAgentFragment>();
    const auto Levels = Context.GetFragmentView<FMassReplicationLODFragment>();
    const auto NetIds = Context.GetFragmentView<FMassNetworkIDFragment>();
    const auto Templates = Context.GetFragmentView<FReplicationTemplateIDFragment>();
    const double Time = Client.Time;
    bool bDirty = false;

    // Destruction is observed at the source, including when no chunk survives to replicate.
    for (auto It = Context.CreateEntityIterator(); It; ++It) {
        auto& Data = Agents[It].AgentData;
        const EMassLOD::Type LOD = Levels[It].LOD;
        const auto Entity = Context.GetEntity(It);
        const auto* View = Client.Views && LOD < EMassLOD::Off ? Client.Views->Find(Entity) : nullptr;
        if (!View || !Client.Views->IsFor(*View, Client.Viewer)) {
            if (Data.Handle.IsValid()) {
                Bubble.RemoveAgent(Data.Handle);
                Data.Invalidate();
                bDirty = true;
            }
            continue;
        }

        Data.LOD = LOD;
        const auto& Frame = View->Frame;
        if (!Data.Handle.IsValid()) {
            FMythicNpcNetAgent Agent;
            Agent.SetNetID(NetIds[It].NetID);
            Agent.SetTemplateID(Templates[It].ID);
            Agent.Snapshot.Publish(Frame, Bubble.MotionSequence());
            Data.Handle = Handler.AddAgent(Entity, Agent);
            Data.LastUpdateTime = Time;
            bDirty = true;
            continue;
        }

        auto& Last = Data.LastUpdateTime;
        auto& Item = Handler.GetAgentItem(Data.Handle);
        const auto& Prior = Item.Agent.Snapshot.Read();
        const bool bNewInstance = Prior.Instance != Frame.Instance;
        const bool bNewLook = !Prior.HasSameLook(Frame);
        if (!bNewLook && Frame.IsSite()) continue;
        const bool bEvents = Frame.Events.LatestSequence() != Prior.Events.LatestSequence()
            || Prior.Events.Events.Num() != Frame.Events.Events.Num();
        const bool bOutfit = Prior.Outfit.Revision != Frame.Outfit.Revision;
        const bool bFlightChanged = Prior.Motion.Flight != Frame.Motion.Flight;
        const bool bState = bNewLook || bEvents || bOutfit || bFlightChanged || Prior.Vitality != Frame.Vitality
            || Prior.Motion.bHasSlot != Frame.Motion.bHasSlot;
        const bool bFast = Client.bHasViewer && (Frame.Motion.Flight || Frame.Motion.bHasSlot
            || FVector::DistSquared(Client.Origin, Frame.Motion.Location) < Client.RangeSq);
        const bool bStreaming = bFast && Frame.Vitality && (Frame.Motion.Flight || Frame.Motion.Speed > 0);
        const bool bEndStream = Item.bSentMotion && !bStreaming;
        const float Interval = Params.UpdateInterval[bFast ? EMassLOD::High : LOD];
        if (!bState && !bEndStream && Time >= Last && Time - Last < Interval) continue;
        if (!bState && !bFast && !bEndStream && Client.Eye && Frame.CanDeferStride(Prior, *Client.Eye, Client.Lead)) continue;
        Last = Time;
        const auto NetId = Item.Agent.GetNetID();
        const bool bNewEvents = Frame.Events.LatestSequence() > Prior.Events.LatestSequence();
        const bool bUrgent = bNewEvents || bFlightChanged || bEndStream;
        if (Client.bHasViewer && !bNewInstance && (bStreaming || bUrgent)) {
            double Deadline = bUrgent ? Time : Time + Interval;
            // The first path sample lets the viewer reconstruct the entire flight. Later samples keep their usual turn.
            if (bFlightChanged && Frame.Motion.Flight) Deadline -= Frame.Motion.Flight->Duration;
            Bubble.Poses.Update(NetId, Frame, Deadline, bNewEvents);
        } else if (bNewInstance || bState || Prior.Motion != Frame.Motion) {
            Bubble.Poses.Remove(NetId);
        }
        if (!bState && bStreaming) {
            Item.bSentMotion = true;
            continue;
        }
        // Commit the last position on stop or range exit even if the agent returned to its starting point.
        if (!bState && !Item.bSentMotion && Prior.Motion == Frame.Motion) continue;
        Item.Agent.Snapshot.Publish(Frame, Bubble.MotionSequence(), bEvents, bOutfit);
        Item.bSentMotion = bStreaming;
        Handler.MarkItemDirty(Item);
        bDirty = true;
    }
    if (bDirty) Bubble.RequestSend();
#endif
}

bool UMythicNpcReplicationSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UMythicNpcReplicationSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
    Super::Initialize(Collection);
    if (!GetWorld()->IsNetMode(NM_DedicatedServer)) LocalGrid.Emplace();
    auto* Replication = Collection.InitializeDependency<UMassReplicationSubsystem>();
    if (!Replication) return;
    Replication->RegisterBubbleInfoClass(AMythicNpcBubble::StaticClass());
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    UWorld& World = *GetWorld();
    if (World.GetNetMode() == NM_Client) {
        Replication->GetOnRemovingMassAgent().AddWeakLambda(this, [this](FMassNetworkID, FMassEntityHandle Entity) {
            Withdraw(Entity);
        });
        if (Collection.InitializeDependency<UMassSpawnerSubsystem>()) MythicNpcSpawner::PrepareTemplates(World);
    }
#endif
}

void UMythicNpcReplicationSubsystem::Deinitialize() {
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    if (GatherStats.Batches) {
        UE_LOG(LogNet, Display, TEXT("NpcGather batches=%lld reuse=%lld verified=%lld different=%lld visits=%lld offscreen=%lld retained=%lld selection_bytes=%lld work_bytes=%lld raw=%lld duplicates=%lld index_bytes=%lld"),
            GatherStats.Batches, GatherStats.Reused, GatherStats.Verified, GatherStats.Different, GatherStats.Recipients, GatherStats.Offscreen,
            GatherStats.Retained, GatherStats.SelectionBytes, GatherStats.WorkBytes, GatherStats.Raw, GatherStats.Duplicates, GatherStats.IndexBytes);
    }
#endif
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    if (auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>()) Replication->GetOnRemovingMassAgent().RemoveAll(this);
#endif
    LocalGrid.Reset();
    Views.Reset();
    Instances.Reset();
    MotionSlots.Reset();
    Missing.Reset();
    ByInstance.Reset();
    Expired.Reset();
    Super::Deinitialize();
}

FMassEntityHandle UMythicNpcReplicationSubsystem::Resolve(FMythicEntityPresentationInstance Instance) const {
    const auto* Handle = ByInstance.Find(Instance);
    if (!Handle) return {};
    const auto* View = Views.Find(*Handle);
    return View && (View->Frame.IsBody() || !View->Frame.Events.HasKind(EMythicMassRowEventKind::Death)) ? *Handle : FMassEntityHandle{};
}

void UMythicNpcReplicationSubsystem::GatherNearby(const FVector& Center, double Radius, TArray<FMassEntityHandle>& Out) const {
    Out.Reset();
    if (!LocalGrid || Radius <= 0.) return;
    const FVector Extent(Radius);
    LocalGrid->QuerySmall(FBox(Center - Extent, Center + Extent), Out);
    Out.RemoveAllSwap([this, &Center, Radius](FMassEntityHandle Entity) {
        const auto& View = Views.FindChecked(Entity);
        return FVector::DistSquaredXY(View.Frame.Motion.Location, Center) > FMath::Square(Radius);
    }, EAllowShrinking::No);
}

void UMythicNpcReplicationSubsystem::MoveInGrid(FMassEntityHandle Entity, const FVector& From, const FVector& To) {
    if (LocalGrid && (From.X != To.X || From.Y != To.Y)) LocalGrid->Move(Entity, FBox(From, From), FBox(To, To));
}

void UMythicNpcReplicationSubsystem::Index(FMassEntityHandle Entity, FMythicNpcView& View) {
    View.Slot = Instances.Add(View.Frame.Instance);
    MotionSlots.Add(!View.Frame.IsSite());
    ByInstance.Add(View.Frame.Instance, Entity);
    const auto& At = View.Frame.Motion.Location;
    if (LocalGrid) LocalGrid->Add(Entity, FBox(At, At));
    if (!View.Frame.Item.IsNone()) ShowItem(Entity, View);
    ShowFall(View.Frame);
}

void UMythicNpcReplicationSubsystem::ShowFall(const FMythicNpcFrame& Frame) const {
    if (!Frame.IsBody() || !Frame.Fall) return;
    if (auto* Falls = GetWorld()->GetSubsystem<UMythicCorpseFallSubsystem>()) Falls->Show(Frame.Instance);
}

const FMythicNpcView* UMythicNpcReplicationSubsystem::FindView(const FMythicEntityPresentationInstance& Instance, FMassEntityHandle* Entity) const {
    const auto* Handle = ByInstance.Find(Instance);
    if (Handle && Entity) *Entity = *Handle;
    return Handle ? Views.Find(*Handle) : nullptr;
}

void UMythicNpcReplicationSubsystem::MoveBody(const FMythicEntityPresentationInstance& Instance, const FVector& Location) {
    const auto* Handle = ByInstance.Find(Instance);
    auto* View = Handle ? Views.Find(*Handle) : nullptr;
    if (!View || !View->Frame.IsBody()) return;
    const FVector Before = View->Frame.Motion.Location;
    View->Frame.Motion.Location = Location;
    View->Interval = 0.;
    MoveInGrid(*Handle, Before, Location);
}

void UMythicNpcReplicationSubsystem::ShowItem(FMassEntityHandle Entity, const FMythicNpcView& View) {
    if (View.Frame.IsLooseItem()) {
        auto* Items = GetWorld()->GetSubsystem<UMythicWorldItemVisualSubsystem>();
        if (Items && IsForLocalPlayers(View)) Items->Show(Entity, View);
    } else if (auto* Props = GetWorld()->GetSubsystem<UMythicPropSubsystem>()) {
        Props->Show(Entity, View.Frame.Item, View.Frame.Pose());
    }
}

void UMythicNpcReplicationSubsystem::Reveal(FMassEntityHandle Entity) {
    auto* View = Views.Find(Entity);
    if (!View || !View->bPrivate) return;
    const bool bShown = IsForLocalPlayers(*View);
    View->bPrivate = false;
    if (!bShown) ShowItem(Entity, *View);
}

void UMythicNpcReplicationSubsystem::MarkEmpty(FMassEntityHandle Entity) {
    if (auto* View = Views.Find(Entity)) View->Frame.bEmpty = true;
}

void UMythicNpcReplicationSubsystem::ShowCrop(FMassEntityHandle Entity, const TOptional<FMythicCropLook>& Crop) {
    if (auto* View = Views.Find(Entity)) View->Frame.Crop = Crop;
}

bool UMythicNpcReplicationSubsystem::IsFor(const FMythicNpcView& View, const AController* Viewer) const {
    if (!View.bPrivate) return true;
    const auto* Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    return Living && Living->GetSites()->IsFor(View.Frame.Instance, Viewer);
}

bool UMythicNpcReplicationSubsystem::IsForLocalPlayers(const FMythicNpcView& View) const {
    return !View.bPrivate || FMythicMassViewers::Read(*GetWorld()).All().ContainsByPredicate([this, &View](const FMythicMassViewer& Viewer) {
        return Viewer.bLocal && IsFor(View, Viewer.Controller.Get());
    });
}

void UMythicNpcReplicationSubsystem::Withdraw(FMassEntityHandle Entity) {
    auto* View = Views.Find(Entity);
    if (!View) return;
    const auto& At = View->Frame.Motion.Location;
    if (LocalGrid) LocalGrid->Remove(Entity, FBox(At, At));
    const int32 Slot = View->Slot;
    ByInstance.Remove(View->Frame.Instance);
    Instances.RemoveAtSwap(Slot, 1, EAllowShrinking::No);
    MotionSlots.RemoveAtSwap(Slot);
    if (Instances.IsValidIndex(Slot)) Views.FindChecked(ByInstance.FindChecked(Instances[Slot])).Slot = Slot;
    if (View->Frame.IsLooseItem()) {
        if (auto* Items = GetWorld()->GetSubsystem<UMythicWorldItemVisualSubsystem>()) Items->Hide(Entity);
    } else if (View->Frame.IsBody()) {
        if (auto* Falls = GetWorld()->GetSubsystem<UMythicCorpseFallSubsystem>()) Falls->Hide(View->Frame.Instance);
    } else if (!View->Frame.Item.IsNone()) {
        if (auto* Props = GetWorld()->GetSubsystem<UMythicPropSubsystem>()) Props->Hide(Entity);
    }
    Views.Remove(Entity);
}

void UMythicNpcReplicationSubsystem::SetOutfit(FMassEntityHandle Entity, FMythicAppearancePublicState &&Outfit) {
    auto *View = Views.Find(Entity);
    if (!View || View->Frame.IsStationary() || View->Frame.Rig != EMythicNpcRig::Modular) return;
    auto &Current = View->Frame.Outfit;
    if (Current.SameLook(Outfit)) return;
    Outfit.Incarnation = Current.Incarnation;
    Outfit.Revision = Current.Revision + 1;
    Current = MoveTemp(Outfit);
}

void UMythicNpcReplicationSubsystem::SetVitality(FMassEntityHandle Entity, float Fraction) {
    auto* View = Views.Find(Entity);
    if (!View || !FMath::IsFinite(Fraction)) return;
    const uint8 Value = UMythicEntityPresentationComponent::QuantizePublicHealthFraction(Fraction);
    if (View->Frame.Vitality != Value) {
        View->Frame.Vitality = Value;
        ++View->VitalityRevision;
    }
}

bool FMythicNpcView::ApplyMotion(uint32 Generation, uint32 Stamp, const FMythicNpcMotion& Motion, double Now) {
    if (Frame.Instance.EmbodimentGeneration != Generation || static_cast<int32>(Stamp - Frame.MotionSequence) <= 0) return false;
    const auto& Tuning = UMythicPopulationSettings::Get().Presentation;
    const double Distance = FVector::Distance(Frame.Motion.Location, Motion.Location);
    const bool bContinuous = Distance < Tuning.TeleportDistanceCm;
    Previous = bContinuous ? Sample(Now) : FTransform::Identity;
    const double Elapsed = FMath::Max(0., Now - ReceivedAt);
    const double Duration = FMath::Min<double>(Elapsed, Tuning.MaxInterpolationSeconds);
    // Keep interpolation lag within the subject's contact radius.
    Interval = bContinuous ? Duration : 0.;
    if (bContinuous && Frame.ContactRadius && Distance > Frame.ContactRadius) {
        Interval *= Frame.ContactRadius / Distance;
    }
    ReceivedAt = Now;
    Frame.Motion = Motion;
    Frame.MotionSequence = Stamp;
    return true;
}

void FMythicNpcView::Settle(const FTransform& From, double Now) {
    const auto& Bodies = UMythicWorldSimulationSettings::Get().Bodies;
    const double Drop = FMath::Max(0., From.GetLocation().Z - Frame.Motion.Location.Z);
    Previous = From;
    ReceivedAt = Now;
    Interval = FMath::Max<double>(Bodies.SettleSeconds, FMath::Sqrt(2. * Drop / FMath::Abs(UPhysicsSettings::Get()->DefaultGravityZ)));
}

bool FMythicNpcView::ApplyPose(uint32 Stamp, const FMythicNpcPoseUpdate& Update, double Now) {
    const auto Before = Sample(Now);
    if (!ApplyMotion(Update.Generation, Stamp, Update.Motion, Now)) return false;
    if (Dies(Frame.Events, Update.Events)) Settle(Before, Now);
    if (!Update.Events.Events.IsEmpty()) Frame.Events.MergeFrom(Update.Events, EventTuning(Frame).MaxEventsPerRow);
    return true;
}

bool FMythicNpcView::ApplySnapshot(const FMythicNpcFrame& Update, double Now) {
    if (Frame.Vitality != Update.Vitality) ++VitalityRevision;
    if (Frame.Instance != Update.Instance) {
        Frame = Update;
        Previous = Update.Pose();
        ReceivedAt = Now;
        Interval = 0.;
        return true;
    }
    const auto Before = Sample(Now);
    const bool bMoved = ApplyMotion(Update.Instance.EmbodimentGeneration, Update.MotionSequence, Update.Motion, Now);
    if (bMoved && Dies(Frame.Events, Update.Events)) Settle(Before, Now);
    const auto Motion = Frame.Motion;
    const uint32 Stamp = Frame.MotionSequence;
    // A late membership delta still owns health and outfit, but cannot rewind a newer pose or reaction.
    FMythicMassRowEventChannel Ahead;
    if (static_cast<int32>(Stamp - Update.MotionSequence) > 0 && Frame.Events.LatestSequence() > Update.Events.LatestSequence()) {
        Ahead = MoveTemp(Frame.Events);
    }
    Frame = Update;
    Frame.Motion = Motion;
    Frame.MotionSequence = Stamp;
    if (!Ahead.Events.IsEmpty()) Frame.Events.MergeFrom(Ahead, EventTuning(Frame).MaxEventsPerRow);
    return bMoved;
}

void UMythicNpcReplicationSubsystem::ReceivePoses(uint32 Stamp, TConstArrayView<FMythicNpcPoseUpdate> Updates) {
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    const auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>();
    if (!Replication) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (const auto& Update : Updates) {
        const auto* Row = Replication->FindMassEntityInfo(Update.NetId);
        auto* View = Row && Row->Entity.IsSet() ? Views.Find(Row->Entity) : nullptr;
        if (!View || !View->Frame.Vitality) continue;
        const FVector Before = View->Frame.Motion.Location;
        if (!View->ApplyPose(Stamp, Update, Now)) continue;
        MoveInGrid(Row->Entity, Before, View->Frame.Motion.Location);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        ++AppliedPoseCount;
#endif
    }
#endif
}

void UMythicNpcReplicationSubsystem::Receive(FMassEntityHandle Entity, const FMythicNpcFrame& Frame) {
    if (!Frame.Instance.IsValid() || !Entity.IsSet()) return;
    auto* Current = Views.Find(Entity);
    if (!Current || Current->Frame.Instance != Frame.Instance) {
        if (Current) Withdraw(Entity);
        // A fresh bubble may arrive before the old agent is removed.
        if (const auto* Old = ByInstance.Find(Frame.Instance)) Withdraw(*Old);
        Current = &Views.Add(Entity);
    }
    auto& View = *Current;
    const FVector Before = View.Frame.Motion.Location;
    const bool bDied = View.Slot != INDEX_NONE && Frame.IsBody() && !View.Frame.IsBody();
    const bool bMoved = View.ApplySnapshot(Frame, UMythicClockSubsystem::Now(*GetWorld()));
    if (View.Slot == INDEX_NONE) Index(Entity, View);
    else if (bMoved) MoveInGrid(Entity, Before, View.Frame.Motion.Location);
    if (bDied) ShowFall(View.Frame);
}

bool UMythicNpcReplicationSubsystem::PublishSite(FMassEntityHandle Entity, FMythicEntityPresentationInstance Instance, const FMythicWorldSite& Site) {
    if (!Instance.IsValid() || !(Site.Body || Site.Identity.IsValid()) || !Entity.IsSet() || Views.Contains(Entity)) return false;
    FMythicNpcView View;
    auto& Frame = View.Frame;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    if (Site.Body) {
        Frame = *Site.Body;
        Frame.Instance = Instance;
        Frame.bEmpty = Site.bEmpty;
        if (const auto* Handle = ByInstance.Find(Instance)) {
            const auto Dying = *Handle;
            const auto& Seen = Views.FindChecked(Dying);
            const auto Standing = Seen.Sample(Now);
            Frame.MotionSequence = Seen.Frame.MotionSequence;
            Withdraw(Dying);
            MoveAgents(Dying, Entity);
            View.Settle(Standing, Now);
        }
        Index(Entity, Views.Add(Entity, MoveTemp(View)));
        return true;
    }
    Frame.Instance = Instance;
    Frame.Presentation = Site.bLoose ? EMythicMassPresentation::LooseItem : EMythicMassPresentation::Site;
    Frame.PublicIdentity = Site.Identity.PrimaryAssetName;
    Frame.Item = Site.Item;
    Frame.Crop = Site.Crop;
    View.bPrivate = Site.OnlyFor.IsValid();
    const double Ground = Site.Pose.GetLocation().Z;
    Frame.Motion.Location = FVector(Site.Anchor.X, Site.Anchor.Y, Ground).GridSnap(0.1);
    // An item lies along the slope. A prop is modeled level.
    const FRotator Facing = Site.Pose.Rotator();
    Frame.Motion.Face(Site.bLoose ? Facing : FRotator(0., Facing.Yaw, 0.));
    if (Site.Throw && Now < Site.Throw->Takeoff + Site.Throw->Duration) Frame.Motion.Flight = Site.Throw;
    Frame.AnchorHeight = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(Site.Anchor.Z - Ground), 0, MAX_uint16));
    Index(Entity, Views.Add(Entity, MoveTemp(View)));
    return true;
}

void UMythicNpcReplicationSubsystem::MoveAgents(FMassEntityHandle From, FMassEntityHandle To) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>();
    if (!Replication || GetWorld()->IsNetMode(NM_Standalone) || GetWorld()->IsNetMode(NM_Client)) return;
    const auto Class = Replication->GetBubbleInfoClassHandle(AMythicNpcBubble::StaticClass());
    for (const auto Client : Replication->GetClientReplicationHandles()) {
        auto* Info = Replication->GetMutableClientReplicationInfo(Client);
        if (!Info) continue;
        if (FMassReplicatedAgentData Data; Info->AgentsData.RemoveAndCopyValue(From, Data)) Info->AgentsData.Add(To, Data);
        if (auto* Handled = Info->HandledEntities.FindByKey(From)) *Handled = To;
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        auto* Bubble = Replication->GetTypedClientBubble<AMythicNpcBubble>(Class, Client);
        if (auto* Handled = Bubble ? Bubble->ReferenceHandled.FindByKey(From) : nullptr) *Handled = To;
#endif
    }
#endif
}

bool UMythicNpcReplicationSubsystem::DescribeNpc(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living,
    FMassEntityHandle Entity, FMythicNpcView& View) const {
    const auto Row = FMassEntityView::TryMakeView(Manager, Entity);
    if (!Row.IsSet()) return false;
    const auto* Identity = Row.GetFragmentDataPtr<FMythicIdentityFragment>();
    if (!Identity) return false;
    const FMythicKindId KindId = Living.GetKindRelations().Find(Identity->GetKindTag());
    const auto* Definition = Living.FindKind(KindId);
    if (!Definition) return false;

    auto& Frame = View.Frame;
    const auto& Body = Definition->Body;
    const auto Build = MythicNpcSpawner::ResolveBuild(Manager, Entity, *Identity, *Definition);
    const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity->GetAssignment());
    const auto& Cover = Job ? Job->PublicIdentityDefinition : Definition->Profile.PublicIdentityDefinition;
    Frame.PublicIdentity = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Cover).PrimaryAssetName;
    if (Job && Job->bPracticeTarget) Frame.Presentation = EMythicMassPresentation::Target;
    View.BestiaryPage = Job ? Job->Bestiary : Body.Bestiary;
    View.MeshOffset = Definition->MeshAtFeet(Build.Scale);
    View.GroundAlignment = Body.GroundAlignment;
    Frame.Phase = static_cast<uint8>(Build.Seed);
    Frame.KindId = KindId;
    Frame.Rig = Definition->Rig();
    if (Frame.IsStationary()) {
        View.MeshOffset = FTransform::Identity;
    } else if (Frame.Rig == EMythicNpcRig::SingleMesh) {
        Frame.Coat = Build.Coat;
    } else {
        const auto* Role = Living.GetRoleCatalog().Find(Identity->GetRoleTag());
        const bool bArmed = Body.bUseEquippedWeapon && Role && Role->CanFight();
        if (!FMythicNpcEquipment::BuildOutfit(*Identity, bArmed, {}, Frame.Outfit)) return false;
    }
    const float HalfHeight = Body.HalfHeight * Build.Scale;
    Frame.ContactRadius = FMath::Clamp(FMath::RoundToInt(Body.Radius * Build.Scale), 1, int32(MAX_uint16));
    Frame.ContactHalfHeight = FMath::Clamp(FMath::RoundToInt(HalfHeight), int32(Frame.ContactRadius), int32(MAX_uint16));
    Frame.AnchorHeight = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(
        2.f * HalfHeight - View.MeshOffset.GetLocation().Z), 0, int32(MAX_uint16)));
    Frame.Scale = FVector3f(View.MeshOffset.GetScale3D());
    return true;
}

void UMythicNpcReplicationSubsystem::Publish(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity) {
    const auto Row = FMassEntityView::TryMakeView(Manager, Entity);
    if (!Row.IsSet()) return;
    if (Views.Contains(Entity)) return;
    const auto* Agent = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>();
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicNpcView View;
    if (!Agent || !Registry || !DescribeNpc(Manager, Living, Entity, View)) return;
    const auto& Identity = Row.GetFragmentData<FMythicIdentityFragment>();
    auto& Frame = View.Frame;
    Frame.Walk = CentimetersPerSecond(Agent->Speed);
    Frame.Run = CentimetersPerSecond(Agent->RunSpeed);
    Frame.Instance = Registry->AllocateAuthorityInstance(Identity.GetEntityId());
    if (!Frame.Instance.IsValid()) return;
    ReadMotion(View, Row.GetFragmentData<FTransformFragment>(), Row.GetFragmentData<FMassVelocityFragment>(), *Agent);
    Index(Entity, Views.Add(Entity, MoveTemp(View)));
    if (const auto* Condition = Row.GetFragmentDataPtr<FMythicConditionFragment>();
        Condition && Condition->Values.MaxHealth > UE_SMALL_NUMBER && Condition->Values.Subject == Identity.GetEntityId()) {
        SetVitality(Entity, Living.ReadBodyVitals(Entity, *Condition, UMythicClockSubsystem::Now(*GetWorld())).HealthFraction);
    }
}

void UMythicNpcReplicationSubsystem::ConfigureMotion(FMassEntityQuery& Query) {
    Query.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    // A dying agent can shed its movement fragments before the last pose expires.
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

#if WITH_DEV_AUTOMATION_TESTS
void UMythicNpcReplicationSubsystem::Update(FMassEntityManager& Manager) {
    FMassEntityQuery Query(Manager.AsShared());
    ConfigureMotion(Query);
    FMassExecutionContext Context(Manager, 0.f, false);
    Update(Query, Context);
}
#endif

void UMythicNpcReplicationSubsystem::Update(FMassEntityQuery& Query, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPublicFrames);
    if (Views.IsEmpty()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const bool bFull = Context.GetEntityCollection().IsEmpty();
    if (bFull) Missing = MotionSlots;
    Expired.Reset();
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const bool bDead = Chunk.DoesArchetypeHaveTag<FMythicDeadTag>();
        const auto Agents = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
        const auto Velocities = Chunk.GetFragmentView<FMassVelocityFragment>();
        if (!bDead && (Transforms.IsEmpty() || Velocities.IsEmpty())) return;
        for (int32 I = 0; I < Chunk.GetNumEntities(); ++I) {
            const auto Entity = Chunk.GetEntity(I);
            auto* View = Views.Find(Entity);
            if (!View || View->Frame.IsSite()) continue;
            if (bFull) Missing[View->Slot] = false;
            if (bDead) {
                if (Now >= View->DeathExpires) Expired.Add(Entity);
                continue;
            }
            auto& Frame = View->Frame;
            const FVector Before = Frame.Motion.Location;
            ReadMotion(*View, Transforms[I], Velocities[I], Agents[I]);
            MoveInGrid(Entity, Before, Frame.Motion.Location);
            Frame.Motion.bHasSlot = Agents[I].bEngaged && Brain
                && Brain->GetEngagements().Holds(Identities[I].GetEntityId());
            if (!Frame.Events.Events.IsEmpty()) {
                const auto& Tuning = EventTuning(Frame);
                Frame.Events.PruneExpired(static_cast<float>(Now), Tuning.EventRetentionSeconds, Tuning.DeathLingerSeconds);
            }
        }
    });
    // Only a whole-world pass proves that a previously published agent has gone away.
    if (bFull) {
        for (TConstSetBitIterator<> It(Missing); It; ++It) Expired.Add(ByInstance.FindChecked(Instances[It.GetIndex()]));
    }
    Forget(Expired);
}

void UMythicNpcReplicationSubsystem::SetSeat(FMassEntityHandle Entity, const TOptional<FVector>& Seat) {
    auto* View = Views.Find(Entity);
    if (!View) return;
    const FVector Lift = Seat.Get(FVector::ZeroVector);
    View->MeshOffset.AddToTranslation(Lift - View->Seat);
    View->Seat = Lift;
    View->Frame.bSeated = Seat.IsSet();
}

void UMythicNpcReplicationSubsystem::BeginFlight(FMassEntityHandle Entity, const FMythicNpcFlightPath& Path, const FTransform& Pose) {
    if (auto* View = Views.Find(Entity)) {
        const FVector Offset = Pose.TransformVector(View->MeshOffset.GetLocation());
        auto& Flight = View->Frame.Motion.Flight.Emplace(Path);
        Flight.Start += Offset;
        Flight.End += Offset;
    }
}

bool UMythicNpcReplicationSubsystem::Record(FMassEntityHandle Entity, EMythicMassRowEventKind Kind, uint8 Variant, float Duration) {
    auto* View = Views.Find(Entity);
    if (!View || View->Frame.Events.HasKind(EMythicMassRowEventKind::Death)) return false;
    const auto& Tuning = EventTuning(View->Frame);
    const double Now = GetWorld()->GetTimeSeconds();
    if (!View->Frame.Events.Push({NextSequence++, static_cast<float>(Now), FMath::Max(0.f, Duration), Kind, Variant}, Tuning.MaxEventsPerRow)) return false;
    if (Kind == EMythicMassRowEventKind::Landing && View->Frame.Motion.Flight) {
        const FVector Before = View->Frame.Motion.Location;
        View->Frame.Motion.Location = View->Frame.Motion.Flight->End;
        View->Frame.Motion.Flight.Reset();
        MoveInGrid(Entity, Before, View->Frame.Motion.Location);
    }
    if (Kind == EMythicMassRowEventKind::Death) {
        View->Frame.Motion.Flight.Reset();
        View->Frame.Motion.Speed = 0;
        View->Frame.Motion.bHasSlot = false;
        View->DeathExpires = Now + Tuning.DeathLingerSeconds;
    }
    return true;
}

bool UMythicNpcReplicationSubsystem::Lingers(FMassEntityHandle Entity) const {
    const auto* View = Views.Find(Entity);
    return View && View->Frame.Events.HasKind(EMythicMassRowEventKind::Death) && View->DeathExpires > GetWorld()->GetTimeSeconds();
}

void UMythicNpcReplicationSubsystem::Forget(TConstArrayView<FMassEntityHandle> Entities) {
    if (Entities.IsEmpty()) return;
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    for (const auto Entity : Entities) {
        if (auto* View = Views.Find(Entity)) {
            const auto Instance = View->Frame.Instance;
            Withdraw(Entity);
            if (Registry) Registry->ReleaseAuthorityInstance(Instance);
        }
    }
#if UE_REPLICATION_COMPILE_SERVER_CODE
    auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>();
    if (!Replication || GetWorld()->IsNetMode(NM_Standalone) || GetWorld()->IsNetMode(NM_Client)) return;
    const auto Class = Replication->GetBubbleInfoClassHandle(AMythicNpcBubble::StaticClass());
    Retired.Reset();
    Retired.Reserve(Entities.Num());
    for (const auto Entity : Entities) Retired.Add(Entity);
    for (const auto Client : Replication->GetClientReplicationHandles()) {
        auto* Info = Replication->GetMutableClientReplicationInfo(Client);
        if (!Info) continue;
        auto* Bubble = Replication->GetTypedClientBubble<AMythicNpcBubble>(Class, Client);
        bool bDirty = false;
        for (const auto Entity : Entities) {
            FMassReplicatedAgentData Data;
            if (Info->AgentsData.RemoveAndCopyValue(Entity, Data) && Data.Handle.IsValid() && Bubble) {
                Bubble->RemoveAgent(Data.Handle);
                bDirty = true;
            }
        }
        const auto Removed = [this](FMassEntityHandle Entity) { return Retired.Contains(Entity); };
        Info->HandledEntities.RemoveAllSwap(Removed, EAllowShrinking::No);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        if (Bubble) Bubble->ReferenceHandled.RemoveAllSwap(Removed, EAllowShrinking::No);
#endif
        if (bDirty) Bubble->ForceNetUpdate();
    }
#endif
}
