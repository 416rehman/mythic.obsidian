#include "Replication/MythicNpcSendProcessor.h"

#include "GameFramework/PlayerController.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "MassExecutionContext.h"
#include "MassLODSubsystem.h"
#include "MassReplicationSubsystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicNpcSendProcessor)

UMythicNpcChooseProcessor::UMythicNpcChooseProcessor() {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server);
    bRequiresGameThreadExecution = true;
    // It reads the public rows, so it has no Mass query of its own.
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UMythicNpcGroundProcessor::StaticClass()->GetFName());
}

void UMythicNpcChooseProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>&) {
    ProcessorRequirements.AddSubsystemRequirement<UMassLODSubsystem>(EMassFragmentAccess::ReadOnly);
    ProcessorRequirements.AddSubsystemRequirement<UMassReplicationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMythicNpcChooseProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSendStart);
    const auto& World = *Manager.GetWorld();
    auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Views) return;
    auto& Sending = Views->GetSending();
    auto& Recipients = Sending.Recipients;
    auto& Replication = Context.GetMutableSubsystemChecked<UMassReplicationSubsystem>();
    const auto& Cameras = Context.GetSubsystemChecked<UMassLODSubsystem>();
    Replication.SynchronizeClientsAndViewers();

    const auto Class = Replication.GetBubbleInfoClassHandle(AMythicNpcBubble::StaticClass());
    int32 Count = 0;
    for (const auto Handle : Replication.GetClientReplicationHandles()) {
        auto* Client = Replication.GetMutableClientReplicationInfo(Handle);
        auto* Bubble = Client ? Replication.GetTypedClientBubble<AMythicNpcBubble>(Class, Handle) : nullptr;
        if (!Bubble) continue;
        if (!Recipients.IsValidIndex(Count)) Recipients.AddDefaulted();
        Recipients[Count++].Begin(World, Cameras, *Views, *Client, *Bubble);
    }
    Recipients.SetNum(Count);
    Sending.Choose(*Views);
#endif
}

UMythicNpcSendProcessor::UMythicNpcSendProcessor() {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server);
    ProcessingPhase = EMassProcessingPhase::PostPhysics;
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
}

void UMythicNpcSendProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>&) {
    ProcessorRequirements.AddSubsystemRequirement<UMassReplicationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMythicNpcSendProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSend);
    if (auto* Views = Manager.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->GetSending().Apply(Manager, *Views);
#endif
}

#if UE_REPLICATION_COMPILE_SERVER_CODE
void FMythicNpcSending::Choose(const UMythicNpcReplicationSubsystem& Views) {
    Wait();
    Choices.Reset();
    Revision = Views.GetRevision();
    for (auto& Recipient : Recipients) {
        Choices.Add(UE::Tasks::Launch(TEXT("MythicNpcSendChoose"), [&Recipient, &Views] { Recipient.Choose(Views); }));
    }
}

void FMythicNpcSending::Wait() const {
    for (const auto& Choice : Choices) Choice.Wait();
}

void FMythicNpcSending::Apply(const FMassEntityManager& Manager, const UMythicNpcReplicationSubsystem& Views) {
    if (Choices.IsEmpty()) return;
    Wait();
    Choices.Reset();
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSendApply);
    Changed.Reset();
    if (Views.GetRevision() != Revision) {
        const auto Briefs = Views.GetBriefs();
        for (int32 Slot = 0; Slot < Briefs.Num(); ++Slot) {
            // Numbers start over after the last one.
            if (static_cast<int32>(Briefs[Slot].Revision - Revision) > 0) Changed.Add(Slot);
        }
    }
    for (auto& Recipient : Recipients) {
        // What was chosen names rows that may be gone, so it is carried out before anything is chosen again.
        Recipient.Apply(Manager, Views);
        if (Changed.IsEmpty()) continue;
        Recipient.Revisit(Views, Changed);
        Recipient.Apply(Manager, Views);
    }
}

void FMythicNpcDetail::Begin(const FMassReplicationParameters& InSettings) {
    Settings = &InSettings;
    Initialize(InSettings.LODDistance, InSettings.BufferHysteresisOnDistancePercentage / 100.f, InSettings.LODMaxCountPerViewer);
    RuntimeData.Reset(BaseLODDistance, VisibleLODDistance);
}

EMassLOD::Type FMythicNpcDetail::Read(EMassLOD::Type Prior, float DistanceSquared) const {
    return ComputeLODFromSettings<false>(Prior, DistanceSquared, false, nullptr, RuntimeData);
}

void FMythicNpcDetail::Count(EMassLOD::Type Prior, float DistanceSquared) {
    AccumulateCountInRuntimeData<false, false>(Read(Prior, DistanceSquared), DistanceSquared, false, RuntimeData);
}

void FMythicNpcDetail::ApplyLimits() {
    AdjustDistancesFromCountForRuntimeData<false>(LODMaxCount, RuntimeData);
}

void FMythicNpcRecipient::Begin(const UWorld& World, const UMassLODSubsystem& LOD, const UMythicNpcReplicationSubsystem& Views,
    FMassClientReplicationInfo& InClient, AMythicNpcBubble& InBubble) {
    Client = &InClient;
    if (Bubble != &InBubble) Glances.Reset();
    Bubble = &InBubble;
    Viewer = Cast<APlayerController>(InBubble.GetOwner());
    const APawn* Pawn = Viewer && InBubble.ArePosesReady() ? Viewer->GetPawn() : nullptr;
    Eye = Pawn ? FMythicMassViewers::Read(World).Find(*Viewer) : nullptr;
    Origin = Pawn ? Pawn->GetActorLocation() : TOptional<FVector>();
    Time = World.GetRealTimeSeconds();
    FastRangeSquared = FMath::Square(GetDefault<UMythicCombatSettings>()->ContactProxy.ActivationDistanceCm);
    const auto& Settings = UMythicPopulationSettings::Get();
    DeferSeconds = Settings.Presentation.RefreshIntervalSeconds;
    // The client checks what is in view this often, and a stride that was put off is checked as often again.
    Lead = Settings.PreparationLookaheadSeconds + 2.f * DeferSeconds;
    FMythicMassViewers::CollectForReplication(LOD, InClient.Handles, Cameras);

    const auto Kinds = Views.GetDetails();
    Details.SetNum(Kinds.Num());
    for (int32 Index = 0; Index < Kinds.Num(); ++Index) Details[Index].Begin(*Kinds[Index]);
}

void FMythicNpcRecipient::Choose(const UMythicNpcReplicationSubsystem& Views) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSendRows);
    const auto Briefs = Views.GetBriefs();
    Glances.SetNum(Briefs.Num(), EAllowShrinking::No);
    DistancesSquared.SetNumUninitialized(Briefs.Num(), EAllowShrinking::No);
    for (int32 Slot = 0; Slot < Briefs.Num(); ++Slot) {
        const auto& Brief = Briefs[Slot];
        if (Brief.Detail == INDEX_NONE) continue;
        DistancesSquared[Slot] = FindDistanceSquared(Brief.Location);
        Details[Brief.Detail].Count(Recall(Slot, Brief.Entity).Level, DistancesSquared[Slot]);
    }
    for (auto& Detail : Details) Detail.ApplyLimits();
    for (int32 Slot = 0; Slot < Briefs.Num(); ++Slot) Look(Views, Slot, DistancesSquared[Slot]);
}

void FMythicNpcRecipient::Revisit(const UMythicNpcReplicationSubsystem& Views, TConstArrayView<int32> Slots) {
    const auto Kinds = Views.GetDetails();
    for (int32 Index = Details.Num(); Index < Kinds.Num(); ++Index) Details.AddDefaulted_GetRef().Begin(*Kinds[Index]);
    const auto Briefs = Views.GetBriefs();
    Glances.SetNum(Briefs.Num(), EAllowShrinking::No);
    for (const int32 Slot : Slots) {
        Recall(Slot, Briefs[Slot].Entity);
        Look(Views, Slot, FindDistanceSquared(Briefs[Slot].Location));
    }
}

float FMythicNpcRecipient::FindDistanceSquared(const FVector& Location) const {
    float DistanceSquared = UE_MAX_FLT;
    for (const auto& Camera : Cameras) {
        DistanceSquared = FMath::Min(DistanceSquared, static_cast<float>(FVector::DistSquared(Camera.Location, Location)));
    }
    return DistanceSquared;
}

FMythicNpcRecipient::FGlance& FMythicNpcRecipient::Recall(int32 Slot, FMassEntityHandle Entity) {
    auto& Glance = Glances[Slot];
    if (Glance.Entity != Entity) {
        const auto* Sent = Client->AgentsData.Find(Entity);
        Glance = {Entity, 0, Sent ? Sent->LOD : EMassLOD::Off};
    }
    return Glance;
}

void FMythicNpcRecipient::Look(const UMythicNpcReplicationSubsystem& Views, int32 Slot, float DistanceSquared) {
    const auto Briefs = Views.GetBriefs();
    const auto& Brief = Briefs[Slot];
    if (Brief.Detail == INDEX_NONE) return;
    auto& Glance = Glances[Slot];
    const auto Level = Details[Brief.Detail].Read(Glance.Level, DistanceSquared);
    const bool bFast = Origin && (Brief.bUrgent || FVector::DistSquared(*Origin, Brief.Location) < FastRangeSquared);
    const bool bStreams = bFast && Brief.bMoves;
    if (!Brief.bPrivate && Brief.Revision == Glance.Revision && Level == Glance.Level && bFast == Glance.bFast
        && bStreams == Glance.bStreams && Time < Glance.Until) return;
    Glance = {Brief.Entity, Brief.Revision, Level, bFast, bStreams};
    const FRow Row{Brief.Entity, Views.Find(Brief.Entity), Client->AgentsData.Find(Brief.Entity), Level, bFast};
    // Finding whose a private row is asks the game world, which only the game thread can do.
    if (Brief.bPrivate) Private.Add(Row);
    else Glance.Until = Decide(Row);
}

double FMythicNpcRecipient::Decide(const FRow& Row) {
    if (Row.Level != EMassLOD::Off && Row.Sent) return Refresh(Row);
    if (Row.Level != EMassLOD::Off) {
        Added.Add(Row);
        return Time;
    }
    if (Row.Sent) Removed.Add(Row.Entity);
    return UE_DOUBLE_BIG_NUMBER;
}

double FMythicNpcRecipient::Refresh(const FRow& Row) {
    Row.Sent->LOD = Row.Level;
    const auto& Frame = Row.View->Frame;
    auto& Item = Bubble->Handler().GetAgentItem(Row.Sent->Handle);
    const auto& Prior = Item.Agent.Snapshot.Read();
    const bool bNewInstance = Prior.Instance != Frame.Instance;
    const bool bNewLook = !Prior.HasSameLook(Frame);
    if (!bNewLook && Frame.IsSite()) return UE_DOUBLE_BIG_NUMBER;
    const bool bEvents = Frame.Events.LatestSequence() != Prior.Events.LatestSequence()
        || Prior.Events.Events.Num() != Frame.Events.Events.Num();
    const bool bOutfit = Prior.Outfit.Revision != Frame.Outfit.Revision;
    const bool bFlightChanged = Prior.Motion.Flight != Frame.Motion.Flight;
    const bool bState = bNewLook || bEvents || bOutfit || bFlightChanged || Prior.Vitality != Frame.Vitality
        || Prior.Motion.bHasSlot != Frame.Motion.bHasSlot;
    const bool bStreaming = Row.bFast && Frame.Vitality && (Frame.Motion.Flight || Frame.Motion.Speed > 0);
    const bool bEndStream = Item.bSentMotion && !bStreaming;
    const float Interval = Details[Row.View->Detail].Interval(Row.bFast ? EMassLOD::High : Row.Level);
    auto& Last = Row.Sent->LastUpdateTime;
    if (!bState && !bEndStream && Time >= Last && Time - Last < Interval) return Last + Interval;
    if (!bState && !Row.bFast && !bEndStream && Eye && Frame.CanDeferStride(Prior, *Eye, Lead)) return Time + DeferSeconds;
    Last = Time;
    const double Next = Time + Interval;
    const auto NetId = Item.Agent.GetNetID();
    const bool bNewEvents = Frame.Events.LatestSequence() > Prior.Events.LatestSequence();
    const bool bUrgent = bNewEvents || bFlightChanged || bEndStream;
    if (Origin && !bNewInstance && (bStreaming || bUrgent)) {
        double Deadline = bUrgent ? Time : Next;
        // The first path sample lets the viewer reconstruct the entire flight. Later samples keep their usual turn.
        if (bFlightChanged && Frame.Motion.Flight) Deadline -= Frame.Motion.Flight->Duration;
        Bubble->Poses.Update(NetId, Frame, Deadline, bNewEvents);
    } else if (bNewInstance || bState || Prior.Motion != Frame.Motion) {
        Bubble->Poses.Remove(NetId);
    }
    if (!bState && bStreaming) {
        Item.bSentMotion = true;
        return Next;
    }
    // Commit the last position on stop or range exit even if the agent returned to its starting point.
    if (!bState && !Item.bSentMotion && Prior.Motion == Frame.Motion) return Next;
    Item.Agent.Snapshot.Publish(Frame, Bubble->MotionSequence(), bEvents, bOutfit);
    Item.bSentMotion = bStreaming;
    Changed.Add(Row.Entity);
    return Next;
}

bool FMythicNpcRecipient::Renew(FRow& Row, const UMythicNpcReplicationSubsystem& Views) const {
    Row.View = Views.Find(Row.Entity);
    Row.Sent = Client->AgentsData.Find(Row.Entity);
    return Row.View != nullptr;
}

void FMythicNpcRecipient::Apply(const FMassEntityManager& Manager, const UMythicNpcReplicationSubsystem& Views) {
    // Rows can come and go while the choice is made, so each one is found again.
    for (auto& Row : Private) {
        if (!Renew(Row, Views)) continue;
        if (!Views.IsFor(*Row.View, Viewer)) Row.Level = EMassLOD::Off;
        Decide(Row);
    }
    auto& Handler = Bubble->Handler();
    for (const auto Entity : Changed) {
        if (const auto* Sent = Client->AgentsData.Find(Entity)) Handler.MarkItemDirty(Handler.GetAgentItem(Sent->Handle));
    }
    for (const auto Entity : Removed) {
        FMassReplicatedAgentData Sent;
        if (Client->AgentsData.RemoveAndCopyValue(Entity, Sent)) Bubble->RemoveAgent(Sent.Handle);
    }
    for (auto& Row : Added) {
        if (!Renew(Row, Views) || Row.Sent) continue;
        const auto& Frame = Row.View->Frame;
        FMythicNpcNetAgent Agent;
        Agent.SetNetID(Manager.GetFragmentDataChecked<FMassNetworkIDFragment>(Row.Entity).NetID);
        Agent.SetTemplateID(Manager.GetFragmentDataChecked<FReplicationTemplateIDFragment>(Row.Entity).ID);
        Agent.Snapshot.Publish(Frame, Bubble->MotionSequence());
        FMassReplicatedAgentData Sent;
        Sent.Handle = Handler.AddAgent(Row.Entity, Agent);
        Sent.LOD = Row.Level;
        // NPCs that arrive together would otherwise be refreshed in the same update forever.
        const float Share = Frame.Phase / static_cast<float>(MAX_uint8);
        Sent.LastUpdateTime = Time - Details[Row.View->Detail].Interval(Row.Level) * Share;
        Client->AgentsData.Add(Row.Entity, Sent);
    }
    if (!Changed.IsEmpty() || !Removed.IsEmpty() || !Added.IsEmpty()) Bubble->ForceNetUpdate();
    Private.Reset();
    Added.Reset();
    Changed.Reset();
    Removed.Reset();
}
#endif
