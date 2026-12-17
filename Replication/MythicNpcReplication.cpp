#include "Replication/MythicNpcReplication.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/NetConnection.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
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
#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#endif
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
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

namespace {

const FMythicMassRowEventTuning& EventTuning(const FMythicNpcFrame& Frame) {
    return UMythicPopulationSettings::Get().LayersFor(Frame.Rig);
}

uint16 CentimetersPerSecond(double Speed) {
    return static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(Speed), 0, static_cast<int32>(MAX_uint16)));
}

bool ResolveOutfit(const AMythicNpcHusk* Body, const FMassEntityManager& Manager, FMassEntityHandle Entity,
    FMythicAppearancePublicState& Outfit) {
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    if (Body) return Body->GetEquipment().ResolveOutfit(Identity, Body->GetAttackClass() != nullptr, Outfit);
    const bool bArmed = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity).Reach > 0.f;
    return FMythicNpcEquipment{}.ResolveOutfit(Identity, bArmed, Outfit);
}

void ReadMotion(FMythicNpcView& View, const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicNpcAgentFragment& Agent) {
    const FTransform Mesh = View.MeshOffset * Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
    auto& Motion = View.Frame.Motion;
    const bool bAirborne = Agent.IsAirborne();
    if (!bAirborne) Motion.Flight.Reset();
    Motion.Location = Mesh.GetLocation().GridSnap(0.1);
    FRotator Rotation = Mesh.Rotator();
    if (!bAirborne && View.GroundAlignment > 0.f && Agent.Floor.Normal.Z < 1.f) {
        const auto Up = FMath::Lerp(FVector::UpVector, FVector(Agent.Floor.Normal), View.GroundAlignment).GetSafeNormal();
        Rotation = (FQuat::FindBetweenNormals(FVector::UpVector, Up) * Mesh.GetRotation()).Rotator();
    }
    Motion.Yaw = FRotator::CompressAxisToShort(Rotation.Yaw);
    Motion.Pitch = FRotator::CompressAxisToByte(Rotation.Pitch);
    Motion.Roll = FRotator::CompressAxisToByte(Rotation.Roll);
    Motion.Speed = CentimetersPerSecond(Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value.Size());
    Motion.bEngaged = Agent.bEngaged;
}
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
        if (!Frame.ContactRadius || !Frame.Vitality || HasCorpse(Frame.Instance)) continue;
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
    auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto Receive = [Views](const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent) {
        if (Views) Views->Receive(Entity.GetEntity(), Agent.Frame);
    };
    PostReplicatedAddHelper(Indices, [](FMassEntityQuery&) {}, [](FMassExecutionContext&) {},
        [Receive](const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent, int32) { Receive(Entity, Agent); }, Receive);
}

void FMythicNpcBubbleHandler::PostReplicatedChange(TArrayView<int32> Indices, int32 FinalSize) {
    auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    PostReplicatedChangeHelper(Indices, [Views](const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent) {
        if (Views) Views->Receive(Entity.GetEntity(), Agent.Frame);
    });
}
#endif

void UMythicNpcReplicator::AddRequirements(FMassEntityQuery& Query) {
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcReplicator::ProcessClientReplication(FMassExecutionContext& Context, FMassReplicationContext& Replication) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcReplication);
    const auto* Views = Replication.World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto& Params = Context.GetConstSharedFragment<FMassReplicationParameters>();
    auto& Shared = Context.GetMutableSharedFragment<FMassReplicationSharedFragment>();
    auto& Bubble = Shared.GetTypedClientBubbleInfoChecked<AMythicNpcBubble>(Shared.CurrentClientHandle);
    const auto* Controller = Cast<APlayerController>(Bubble.GetOwner());
    const APawn* Viewer = Controller && Bubble.CanStreamPoses() ? Controller->GetPawn() : nullptr;
    const auto* Eye = Viewer ? FMythicMassViewers::Read(Replication.World).Find(*Controller) : nullptr;
    const auto& Settings = UMythicPopulationSettings::Get();
    const float Lead = Settings.PreparationLookaheadSeconds + Settings.Presentation.RefreshIntervalSeconds;
    const FVector Origin = Viewer ? Viewer->GetActorLocation() : FVector::ZeroVector;
    const double RangeSq = FMath::Square(GetDefault<UMythicCombatSettings>()->ContactProxy.ActivationDistanceCm);
    auto& Handler = Bubble.Handler();
    auto Agents = Context.GetMutableFragmentView<FMassReplicatedAgentFragment>();
    auto Levels = Context.GetMutableFragmentView<FMassReplicationLODFragment>();
    bool bDirty = false;
    const auto Filter = [&](FMassExecutionContext& Chunk) {
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            if (Levels[i].LOD < EMassLOD::Off && (!Views || !Views->Find(Chunk.GetEntity(i)))) Levels[i].LOD = EMassLOD::Off;
        }
    };
    const auto Add = [&](FMassExecutionContext& Chunk, int32 Index, FMythicNpcNetAgent& Agent, FMassClientHandle) {
        const auto Entity = Chunk.GetEntity(Index);
        Agent.Frame = Views->Find(Entity)->Frame;
        Agent.Frame.MotionSequence = Bubble.MotionSequence();
        bDirty = true;
        return Handler.AddAgent(Entity, Agent);
    };
    const auto Modify = [&](FMassExecutionContext& Chunk, int32 Index, EMassLOD::Type LOD, double Time,
                            FMassReplicatedAgentHandle Handle, FMassClientHandle) {
        auto& Last = Agents[Index].AgentData.LastUpdateTime;
        auto& Item = Handler.GetAgentItem(Handle);
        auto& Prior = Item.Agent.Frame;
        const auto& View = *Views->Find(Chunk.GetEntity(Index));
        const auto& Frame = View.Frame;
        const bool bNewInstance = Prior.Instance != Frame.Instance;
        if (!bNewInstance && Frame.IsSite()) return;
        const bool bEvents = Frame.Events.LatestSequence() != Prior.Events.LatestSequence()
            || Prior.Events.Events.Num() != Frame.Events.Events.Num();
        const bool bOutfit = Prior.Outfit.Revision != Frame.Outfit.Revision;
        const bool bFlightChanged = Prior.Motion.Flight != Frame.Motion.Flight;
        const bool bState = bNewInstance || bEvents || bOutfit || bFlightChanged || Prior.Vitality != Frame.Vitality
            || Prior.Motion.bHasSlot != Frame.Motion.bHasSlot;
        const bool bFast = Viewer && (Frame.Motion.Flight || Frame.Motion.bHasSlot || FVector::DistSquared(Origin, Frame.Motion.Location) < RangeSq);
        const bool bStreaming = bFast && Frame.Vitality && (Frame.Motion.Flight || Frame.Motion.Speed > 0);
        const bool bEndStream = Item.bSentMotion && !bStreaming;
        const float Interval = Params.UpdateInterval[bFast ? EMassLOD::High : LOD];
        if (!bState && !bEndStream && Time >= Last && Time - Last < Interval) return;
        if (!bState && !bFast && !bEndStream && Eye && Frame.CanDeferStride(Prior, *Eye, Lead)) return;
        Last = Time;
        const auto NetId = Item.Agent.GetNetID();
        const bool bNewEvents = Frame.Events.LatestSequence() > Prior.Events.LatestSequence();
        const bool bUrgent = bNewEvents || bFlightChanged || bEndStream;
        if (Viewer && !bNewInstance && (bStreaming || bUrgent)) {
            double Deadline = bUrgent ? Time : Time + Interval;
            // The first path sample lets the viewer reconstruct the entire flight. Later samples keep their usual turn.
            if (bFlightChanged && Frame.Motion.Flight) Deadline -= Frame.Motion.Flight->Duration;
            Bubble.Poses.Update(NetId, Frame, Deadline, bNewEvents);
        } else if (bNewInstance || bState || Prior.Motion != Frame.Motion) {
            Bubble.Poses.Remove(NetId);
        }
        if (!bState && bStreaming) {
            Item.bSentMotion = true;
            return;
        }
        // Commit the last position on stop or range exit even if the agent returned to its starting point.
        if (bNewInstance) {
            Prior = Frame;
        } else {
            if (!bState && !Item.bSentMotion && Prior.Motion == Frame.Motion) return;
            Prior.Vitality = Frame.Vitality;
            if (bOutfit) Prior.Outfit = Frame.Outfit;
            Prior.Motion = Frame.Motion;
            if (bEvents) Prior.Events = Frame.Events;
        }
        Prior.MotionSequence = Bubble.MotionSequence();
        Item.bSentMotion = bStreaming;
        Handler.MarkItemDirty(Item);
        bDirty = true;
    };
    const auto Remove = [&](FMassExecutionContext&, FMassReplicatedAgentHandle Handle, FMassClientHandle) {
        Bubble.Poses.Remove(Handler.GetAgentItem(Handle).Agent.GetNetID());
        Handler.RemoveAgentChecked(Handle);
        bDirty = true;
    };
    CalculateClientReplication<FMythicNpcNetItem>(Context, Replication, Filter, Add, Modify, Remove);
    if (bDirty) Bubble.ForceNetUpdate();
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
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    if (auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>()) Replication->GetOnRemovingMassAgent().RemoveAll(this);
#endif
    LocalGrid.Reset();
    Views.Reset();
    Instances.Reset();
    ByInstance.Reset();
    Corpses.Reset();
    Expired.Reset();
    Super::Deinitialize();
}

FMassEntityHandle UMythicNpcReplicationSubsystem::Resolve(FMythicEntityPresentationInstance Instance) const {
    const auto* Handle = ByInstance.Find(Instance);
    if (!Handle || HasCorpse(Instance)) return {};
    const auto* View = Views.Find(*Handle);
    return View && !View->Frame.Events.HasKind(EMythicMassRowEventKind::Death) ? *Handle : FMassEntityHandle{};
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
    ByInstance.Add(View.Frame.Instance, Entity);
    const auto& At = View.Frame.Motion.Location;
    if (LocalGrid) LocalGrid->Add(Entity, FBox(At, At));
}

void UMythicNpcReplicationSubsystem::Withdraw(FMassEntityHandle Entity) {
    auto* View = Views.Find(Entity);
    if (!View) return;
    const auto& At = View->Frame.Motion.Location;
    if (LocalGrid) LocalGrid->Remove(Entity, FBox(At, At));
    const int32 Slot = View->Slot;
    ByInstance.Remove(View->Frame.Instance);
    Instances.RemoveAtSwap(Slot, 1, EAllowShrinking::No);
    if (Instances.IsValidIndex(Slot)) Views.FindChecked(ByInstance.FindChecked(Instances[Slot])).Slot = Slot;
    Views.Remove(Entity);
}

void UMythicNpcReplicationSubsystem::ShowCorpse(FMythicEntityPresentationInstance Instance) {
    Corpses.Add(Instance);
    if (auto* Presentation = GetWorld()->GetSubsystem<UMythicNpcPresentationSubsystem>()) Presentation->Hide(Instance);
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

bool FMythicNpcView::ApplyPose(uint32 Stamp, const FMythicNpcPoseUpdate& Update, double Now) {
    if (!ApplyMotion(Update.Generation, Stamp, Update.Motion, Now)) return false;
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
    const bool bMoved = ApplyMotion(Update.Instance.EmbodimentGeneration, Update.MotionSequence, Update.Motion, Now);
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
    const bool bMoved = View.ApplySnapshot(Frame, UMythicClockSubsystem::Now(*GetWorld()));
    if (View.Slot == INDEX_NONE) Index(Entity, View);
    else if (bMoved) MoveInGrid(Entity, Before, View.Frame.Motion.Location);
}

bool UMythicNpcReplicationSubsystem::PublishSite(FMassEntityHandle Entity, FMythicEntityPresentationInstance Instance,
    const FTransform& Gate, const FPrimaryAssetId& Identity, uint16 AnchorHeight) {
    if (!Instance.IsValid() || !Identity.IsValid() || !Entity.IsSet() || Views.Contains(Entity)) return false;
    FMythicNpcView View;
    auto& Frame = View.Frame;
    Frame.Instance = Instance;
    Frame.Presentation = EMythicMassPresentation::Site;
    Frame.PublicIdentity = Identity.PrimaryAssetName;
    Frame.Motion.Location = Gate.GetLocation().GridSnap(0.1);
    Frame.Motion.Yaw = FRotator::CompressAxisToShort(Gate.Rotator().Yaw);
    Frame.AnchorHeight = AnchorHeight;
    Index(Entity, Views.Add(Entity, MoveTemp(View)));
    return true;
}

void UMythicNpcReplicationSubsystem::Publish(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity) {
    if (!Manager.IsEntityActive(Entity)) return;
    const auto* Body = Living.FindHusk(Entity);
    if (auto* Active = Views.Find(Entity)) {
        // A visible NPC may acquire its first inventory lease after it reaches a player.
        if (!Active->Frame.IsStationary() && Active->Frame.Rig == EMythicNpcRig::Modular && Body && Body->GetEquipmentInventory()) {
            auto& Current = Active->Frame.Outfit;
            FMythicAppearancePublicState Equipped;
            if (ResolveOutfit(Body, Manager, Entity, Equipped) && !Current.SameLook(Equipped)) {
                Equipped.Incarnation = Current.Incarnation;
                Equipped.Revision = Current.Revision + 1;
                Current = MoveTemp(Equipped);
            }
        }
        return;
    }
    const auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
    if (!Agent || Living.FindEmbodiedActor(Entity)) return;
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto& Animation = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity);
    const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    const FMythicKindId KindId = Living.GetKindRelations().Find(Identity.GetKindTag());
    const auto* Definition = Living.FindKind(KindId);
    if (!Registry || !Definition) return;

    FMythicNpcView View;
    auto& Frame = View.Frame;
    const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity.GetAssignment());
    const auto& Cover = Job ? Job->PublicIdentityDefinition : Definition->Profile.PublicIdentityDefinition;
    Frame.PublicIdentity = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Cover).PrimaryAssetName;
    if (Job && Job->bPracticeTarget) Frame.Presentation = EMythicMassPresentation::Target;
    View.BestiaryPage = Job ? Job->Bestiary : Definition->Body.Bestiary;
    View.MeshOffset = Definition->MeshAtFeet(Animation.Scale);
    View.GroundAlignment = Definition->Body.GroundAlignment;
    Frame.Phase = static_cast<uint8>(Animation.Seed);
    Frame.KindId = KindId;
    Frame.Rig = Definition->Rig();
    if (Frame.IsStationary()) {
        View.MeshOffset = FTransform::Identity;
    } else if (Frame.Rig == EMythicNpcRig::SingleMesh) {
        Frame.Coat = Animation.Coat;
    } else if (!ResolveOutfit(Body, Manager, Entity, Frame.Outfit)) {
        return;
    }
    Frame.ContactRadius = FMath::Clamp(FMath::RoundToInt(Shape.Radius), 1, int32(MAX_uint16));
    Frame.ContactHalfHeight = FMath::Clamp(FMath::RoundToInt(Shape.HalfHeight), int32(Frame.ContactRadius), int32(MAX_uint16));
    Frame.AnchorHeight = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(
        Shape.CenterHeightOffset + Shape.HalfHeight - View.MeshOffset.GetLocation().Z), 0, int32(MAX_uint16)));
    Frame.Scale = FVector3f(View.MeshOffset.GetScale3D());
    Frame.Walk = CentimetersPerSecond(Agent->Speed);
    Frame.Run = CentimetersPerSecond(Agent->RunSpeed);
    Frame.Instance = Registry->AllocateAuthorityInstance(Identity.GetEntityId());
    if (!Frame.Instance.IsValid()) return;
    ReadMotion(View, Manager, Entity, *Agent);
    Index(Entity, Views.Add(Entity, MoveTemp(View)));
    if (Body) {
        SetVitality(Entity, Body->Health().GetHealthNormalized());
    } else if (const auto* Row = Manager.GetFragmentDataPtr<FMythicConditionFragment>(Entity);
        Row && Row->Values.MaxHealth > UE_SMALL_NUMBER && Row->Values.Subject == Identity.GetEntityId()) {
        SetVitality(Entity, Living.ReadBodyVitals(Entity, *Row, UMythicClockSubsystem::Now(*GetWorld())).HealthFraction);
    }
}

void UMythicNpcReplicationSubsystem::Update(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPublicFrames);
    const double Now = GetWorld()->GetTimeSeconds();
    const auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    Expired.Reset();
    for (auto& Pair : Views) {
        const auto Entity = Pair.Key;
        auto& View = Pair.Value;
        auto& Frame = View.Frame;
        if (Frame.IsSite()) continue;
        const auto* Agent = Manager.IsEntityActive(Entity) ? Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity) : nullptr;
        if (!Agent || Living.FindEmbodiedActor(Entity)) {
            Expired.Add(Entity);
            continue;
        }
        if (Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
            if (Now >= View.DeathExpires) Expired.Add(Entity);
            continue;
        }
        const FVector Before = Frame.Motion.Location;
        ReadMotion(View, Manager, Entity, *Agent);
        MoveInGrid(Entity, Before, Frame.Motion.Location);
        Frame.Motion.bHasSlot = Agent->bEngaged && Brain
            && Brain->GetEngagements().Holds(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
        const auto& Tuning = EventTuning(Frame);
        Frame.Events.PruneExpired(static_cast<float>(Now), Tuning.EventRetentionSeconds, Tuning.DeathLingerSeconds);
    }
    Forget(Expired);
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
    // The destroy observer cannot see a living NPC shed its agent fragments.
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
                Bubble->Handler().RemoveAgentChecked(Data.Handle);
                bDirty = true;
            }
        }
        Info->HandledEntities.RemoveAllSwap([this](FMassEntityHandle Entity) { return Retired.Contains(Entity); }, EAllowShrinking::No);
        if (bDirty) Bubble->ForceNetUpdate();
    }
#endif
}
