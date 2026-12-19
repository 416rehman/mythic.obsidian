#include "Replication/MythicNpcReplication.h"

#include "HAL/IConsoleManager.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityUtils.h"
#include "MassExecutionContext.h"
#include "MassLODSubsystem.h"
#include "MassReplicationGridProcessor.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Replication/MythicMassViewers.h"

UMythicNpcGatherProcessor::UMythicNpcGatherProcessor() : Rows(*this) {
    bAutoRegisterWithProcessingPhases = false;
    ExecutionOrder.ExecuteAfter.Add(UMassReplicationGridProcessor::StaticClass()->GetFName());
}

void UMythicNpcGatherProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Super::ConfigureQueries(Manager);
    Rows = EntityQuery;
    GetMutableDefault<UMythicNpcReplicator>()->AddRequirements(Rows);
    Rows.AddRequirement<FMassReplicationViewerInfoFragment>(EMassFragmentAccess::ReadWrite);
}

#if UE_REPLICATION_COMPILE_SERVER_CODE
namespace {
bool NeedsDefaultReplication(FMassEntityManager& Manager) {
#if WITH_MASSGAMEPLAY_DEBUG
    static const auto* Debug = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.debug.ClientReplicationLOD"));
    if (Debug && Debug->GetInt() >= 0) return true;
#endif
    bool bMixed = false;
    Manager.ForEachSharedFragment<FMassReplicationSharedFragment>([&](FMassReplicationSharedFragment& Shared) {
        if (!Shared.IsValid() || !Shared.CachedReplicator->IsA<UMythicNpcReplicator>()) bMixed = true;
    });
    return bMixed;
}
}

bool UMythicNpcGatherProcessor::Gather(FMassEntityManager& Manager, FMassClientReplicationInfo& Client) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcGather);
    float Range = 0.f;
    Manager.ForEachSharedFragment<FMassReplicationSharedFragment>([&](FMassReplicationSharedFragment& Shared) {
        Shared.LODCollector.PrepareExecution(Viewers);
        Shared.LODCalculator.PrepareExecution(Viewers);
        Range = FMath::Max(Range, Shared.LODCalculator.GetMaxLODDistance());
    });

    const FVector Extent(Range, Range, 0.);
    Candidates.Reset();
    for (const auto& Viewer : Viewers) {
        ReplicationSubsystem->GetGrid().Query(FBox(Viewer.Location - Extent, Viewer.Location + Extent), Candidates);
    }
    Candidates.Append(Client.HandledEntities);
    // The same handles in a different order can produce different chunk visits.
    const bool bReuse = !Previous.IsEmpty() && Previous == Candidates
        && !Sets.ContainsByPredicate([](const auto& Set) { return !Set.IsUpToDate(); });
    if (!bReuse) {
        Sets.Reset();
        UE::Mass::Utils::CreateEntityCollections(Manager, Candidates, FMassArchetypeEntityCollection::FoldDuplicates, Sets);
        Swap(Previous, Candidates);
    }
    return bReuse;
}

void UMythicNpcGatherProcessor::Select(FMassExecutionContext& Context, FMassClientReplicationInfo& Client) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSelect);
    Slots.Reset(Previous.Num());
    Rows.ForEachEntityChunkInCollections(Sets, Context, [&](FMassExecutionContext& Chunk) {
        auto Agents = Chunk.GetMutableFragmentView<FMassReplicatedAgentFragment>();
        auto Levels = Chunk.GetMutableFragmentView<FMassReplicationLODFragment>();
        for (auto It = Chunk.CreateEntityIterator(); It; ++It) {
            const auto Slot = Client.AgentsData.FindId(Chunk.GetEntity(It));
            Slots.Add(Slot);
            auto& Data = Agents[It].AgentData;
            if (Slot.IsValidId()) Data = Client.AgentsData.Get(Slot).Value;
            else Data.Invalidate();
            Levels[It].LOD = Data.LOD;
        }
        auto& Shared = Chunk.GetMutableSharedFragment<FMassReplicationSharedFragment>();
        auto Info = Chunk.GetMutableFragmentView<FMassReplicationViewerInfoFragment>();
        Shared.LODCollector.CollectLODInfo(Chunk, Chunk.GetFragmentView<FTransformFragment>(), Info, Info);
        const TConstArrayView<FMassReplicationViewerInfoFragment> Read = Info;
        Shared.LODCalculator.CalculateLOD(Chunk, Read, Levels, Read);
    });
}

void UMythicNpcGatherProcessor::Send(FMassExecutionContext& Context, FMassClientReplicationInfo& Client, FMassReplicationContext& Replication) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSend);
    NewAgents.Reset();
    Withdrawn.Reset();
    // Keep out-of-range agents only through their last update. The grid will find them again if they return.
    Client.HandledEntities.Reset(Client.AgentsData.Num());
    int32 Row = 0;
    Rows.ForEachEntityChunkInCollections(Sets, Context, [&](FMassExecutionContext& Chunk) {
        auto& Shared = Chunk.GetMutableSharedFragment<FMassReplicationSharedFragment>();
        if (Shared.bHasAdjustedDistancesFromCount) {
            const auto Info = Chunk.GetFragmentView<FMassReplicationViewerInfoFragment>();
            Shared.LODCalculator.AdjustLODFromCount(Chunk, Info, Chunk.GetMutableFragmentView<FMassReplicationLODFragment>(), Info);
        }
        Shared.CachedReplicator->ProcessClientReplication(Chunk, Replication);

        const auto Agents = Chunk.GetFragmentView<FMassReplicatedAgentFragment>();
        for (auto It = Chunk.CreateEntityIterator(); It; ++It) {
            const auto Entity = Chunk.GetEntity(It);
            const auto Slot = Slots[Row++];
            const auto& Data = Agents[It].AgentData;
            if (Data.LOD == EMassLOD::Off || Data.bPendingDestruction) {
                check(!Data.Handle.IsValid());
                if (Slot.IsValidId()) Withdrawn.Add(Entity);
                continue;
            }
            Client.HandledEntities.Add(Entity);
            if (Slot.IsValidId()) {
                auto& Prior = Client.AgentsData.Get(Slot);
                checkSlow(Prior.Key == Entity);
                Prior.Value = Data;
            } else {
                NewAgents.Emplace(Entity, Data);
            }
        }
    });
    check(Row == Slots.Num());
    // Adding or removing a key invalidates the saved map slots.
    for (const auto Entity : Withdrawn) Client.AgentsData.Remove(Entity);
    for (const auto& Entry : NewAgents) Client.AgentsData.Add(Entry.Key, Entry.Value);
}

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
bool UMythicNpcGatherProcessor::ReadReference(FMassExecutionContext& Context, const FMassClientReplicationInfo& Client,
        FMassClientHandle Handle) {
    auto& Manager = Context.GetEntityManagerChecked();
    TArray<FMassArchetypeEntityCollection> Fresh;
    UE::Mass::Utils::CreateEntityCollections(Manager, Previous, FMassArchetypeEntityCollection::FoldDuplicates, Fresh);
    if (Fresh.Num() != Sets.Num()) return false;
    for (int32 I = 0; I < Fresh.Num(); ++I) {
        if (!Fresh[I].IsSame(Sets[I])) return false;
    }

    // Unreal revisits every previous row, including those already out of range.
    const auto Class = ReplicationSubsystem->GetBubbleInfoClassHandle(AMythicNpcBubble::StaticClass());
    auto* Bubble = ReplicationSubsystem->GetTypedClientBubble<AMythicNpcBubble>(Class, Handle);
    if (!Bubble) return false;
    auto& Full = Bubble->ReferenceHandled;
    const bool bExtra = !Full.IsEmpty() && Full != Client.HandledEntities;
    TSet<FMassEntityHandle> Kept;
    if (bExtra) {
        Kept.Reserve(Previous.Num());
        for (const auto Entity : Previous) Kept.Add(Entity);
        TArray<FMassEntityHandle> Native;
        Native.Append(Previous.GetData(), Previous.Num() - Client.HandledEntities.Num());
        Native.Append(Full);
        Fresh.Reset();
        UE::Mass::Utils::CreateEntityCollections(Manager, Native, FMassArchetypeEntityCollection::FoldDuplicates, Fresh);
    }
    Full.Reset();
    for (const auto& Set : Fresh) Set.ExportEntityHandles(Full);

    // Keep the engine's separate passes as the reference. Never send a second update.
    SyncClientData.ForEachEntityChunkInCollections(Fresh, Context, [&](FMassExecutionContext& Chunk) {
        auto Levels = Chunk.GetMutableFragmentView<FMassReplicationLODFragment>();
        for (auto It = Chunk.CreateEntityIterator(); It; ++It) {
            const auto* Prior = Client.AgentsData.Find(Chunk.GetEntity(It));
            Levels[It].LOD = Prior ? Prior->LOD : EMassLOD::Off;
        }
    });
    CollectViewerInfoQuery.ForEachEntityChunkInCollections(Fresh, Context, [](FMassExecutionContext& Chunk) {
        auto Info = Chunk.GetMutableFragmentView<FMassReplicationViewerInfoFragment>();
        auto& Collector = Chunk.GetMutableSharedFragment<FMassReplicationSharedFragment>().LODCollector;
        Collector.CollectLODInfo(Chunk, Chunk.GetFragmentView<FTransformFragment>(), Info, Info);
    });
    CalculateLODQuery.ForEachEntityChunkInCollections(Fresh, Context, [](FMassExecutionContext& Chunk) {
        const auto Info = Chunk.GetFragmentView<FMassReplicationViewerInfoFragment>();
        auto& Calculator = Chunk.GetMutableSharedFragment<FMassReplicationSharedFragment>().LODCalculator;
        Calculator.CalculateLOD(Chunk, Info, Chunk.GetMutableFragmentView<FMassReplicationLODFragment>(), Info);
    });
    Manager.ForEachSharedFragment<FMassReplicationSharedFragment>([](FMassReplicationSharedFragment& Shared) {
        Shared.bHasAdjustedDistancesFromCount = Shared.LODCalculator.AdjustDistancesFromCount();
    });
    AdjustLODDistancesQuery.ForEachEntityChunkInCollections(Fresh, Context, [](FMassExecutionContext& Chunk) {
        const auto Info = Chunk.GetFragmentView<FMassReplicationViewerInfoFragment>();
        auto& Calculator = Chunk.GetMutableSharedFragment<FMassReplicationSharedFragment>().LODCalculator;
        Calculator.AdjustLODFromCount(Chunk, Info, Chunk.GetMutableFragmentView<FMassReplicationLODFragment>(), Info);
    });
    Reference.Reset(Previous.Num());
    SyncClientData.ForEachEntityChunkInCollections(Fresh, Context, [&](FMassExecutionContext& Chunk) {
        const auto Levels = Chunk.GetFragmentView<FMassReplicationLODFragment>();
        for (auto It = Chunk.CreateEntityIterator(); It; ++It) {
            if (bExtra && Levels[It].LOD == EMassLOD::Off && !Kept.Contains(Chunk.GetEntity(It))) continue;
            Reference.Emplace(Chunk.GetEntity(It), Levels[It].LOD.GetValue());
        }
    });
    if (auto* Views = Manager.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        Views->GatherStats.Offscreen += Full.Num() - Reference.Num();
    }
    Manager.ForEachSharedFragment<FMassReplicationSharedFragment>([&](FMassReplicationSharedFragment& Shared) {
        Shared.LODCollector.PrepareExecution(Viewers);
        Shared.LODCalculator.PrepareExecution(Viewers);
    });
    return true;
}

bool UMythicNpcGatherProcessor::Matches(FMassExecutionContext& Context, const FMassClientReplicationInfo& Client) {
    if (Client.AgentsData.Num() != Client.HandledEntities.Num() || Reference.Num() != Slots.Num()) return false;
    int32 Row = 0;
    int32 Saved = 0;
    bool bMatch = true;
    Rows.ForEachEntityChunkInCollections(Sets, Context, [&](FMassExecutionContext& Chunk) {
        const auto Agents = Chunk.GetFragmentView<FMassReplicatedAgentFragment>();
        const auto Levels = Chunk.GetFragmentView<FMassReplicationLODFragment>();
        for (auto It = Chunk.CreateEntityIterator(); It; ++It) {
            const auto& Data = Agents[It].AgentData;
            if (!Reference.IsValidIndex(Row) || Reference[Row].Key != Chunk.GetEntity(It)
                || Reference[Row].Value != Levels[It].LOD) bMatch = false;
            ++Row;
            const auto* Entry = Client.AgentsData.Find(Chunk.GetEntity(It));
            if (Data.LOD == EMassLOD::Off || Data.bPendingDestruction) {
                if (Entry) bMatch = false;
            } else {
                if (!Client.HandledEntities.IsValidIndex(Saved) || Client.HandledEntities[Saved] != Chunk.GetEntity(It)
                    || !Entry || Entry->Handle != Data.Handle || Entry->LOD != Data.LOD
                    || Entry->LastUpdateTime != Data.LastUpdateTime || Entry->bPendingDestruction) bMatch = false;
                ++Saved;
            }
        }
    });
    return bMatch && Row == Reference.Num() && Saved == Client.AgentsData.Num();
}
#endif
#endif

void UMythicNpcGatherProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    if (GetDefault<UMassReplicationProcessor>()->ShouldAutoAddToGlobalList()) return;
    if (NeedsDefaultReplication(Manager)) {
        Super::Execute(Manager, Context);
        return;
    }
    PrepareExecution(Manager);
    const auto& LOD = Context.GetSubsystemChecked<UMassLODSubsystem>();
    FMassReplicationContext Replication(*Manager.GetWorld(), LOD, *ReplicationSubsystem);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    static const bool bVerify = FParse::Param(FCommandLine::Get(), TEXT("MythicVerifyGather"));
    auto* Views = Replication.World.GetSubsystem<UMythicNpcReplicationSubsystem>();
#endif
    for (const auto Handle : ReplicationSubsystem->GetClientReplicationHandles()) {
        auto* Client = ReplicationSubsystem->GetMutableClientReplicationInfo(Handle);
        if (!Client) continue;
        FMythicMassViewers::CollectForReplication(LOD, Client->Handles, Viewers);
        [[maybe_unused]] const bool bReused = Gather(Manager, *Client);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        const bool bHaveReference = bVerify && ReadReference(Context, *Client, Handle);
#endif
        Select(Context, *Client);
        Manager.ForEachSharedFragment<FMassReplicationSharedFragment>([&](FMassReplicationSharedFragment& Shared) {
            Shared.CurrentClientHandle = Handle;
            Shared.bHasAdjustedDistancesFromCount = Shared.LODCalculator.AdjustDistancesFromCount();
        });
        Send(Context, *Client, Replication);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        if (Views) {
            auto& Stats = Views->GatherStats;
            ++Stats.Batches;
            Stats.Reused += bReused;
            Stats.Recipients += Slots.Num();
            if (bVerify) {
                ++Stats.Verified;
                if (!bHaveReference || !Matches(Context, *Client)) ++Stats.Different;
            }
        }
#endif
    }
    // A following frame may have retired an identity or moved its chunk.
    Previous.Reset();
    Sets.Reset();
    Viewers.Reset();
#endif
}
