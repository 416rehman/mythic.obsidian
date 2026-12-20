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

bool FMythicNpcSelection::Matches(const TArray<FMassEntityHandle>& Candidates) const {
    // Removing a different NPC can move these same identities to new positions in their chunk.
    return !Sets.IsEmpty() && Previous == Candidates
        && !Sets.ContainsByPredicate([](const auto& Set) { return !Set.IsUpToDate(); });
}

bool FMythicNpcSelection::CanRetain(FMassClientHandle Client, const TArray<FMassEntityHandle>& Candidates) const {
    return Client.IsValid() && Owner == Client && Matches(Candidates);
}

void FMythicNpcSelection::Reset() {
    Owner = {};
    Previous.Reset();
    Sets.Reset();
}

namespace {
// The grid and the previous list often name the same NPC. Keep each first appearance so archetype order cannot change.
void KeepFirstVisit(TConstArrayView<FMassEntityHandle> Raw, TArray<FMassEntityHandle>& Out, FHashTable& Seen) {
    Out.Reset(Raw.Num());
    if (Raw.IsEmpty()) return;
    if (uint32(Raw.Num()) > Seen.GetIndexSize()) {
        const uint32 Capacity = FMath::RoundUpToPowerOfTwo(uint32(Raw.Num()));
        Seen.Clear(Capacity, Capacity);
    } else {
        Seen.Clear();
    }
    for (const auto Entity : Raw) {
        const auto Hash = GetTypeHash(Entity);
        uint32 I = Seen.First(Hash);
        while (Seen.IsValid(I) && Out[I] != Entity) I = Seen.Next(I);
        if (!Seen.IsValid(I)) Seen.Add(Hash, Out.Add(Entity));
    }
}
}

void FMythicNpcSelection::Rebuild(FMassEntityManager& Manager, TArray<FMassEntityHandle>& Candidates,
        FMassClientHandle Client, FHashTable* Seen) {
    Sets.Reset();
    Swap(Previous, Candidates);
    if (Seen) {
        KeepFirstVisit(Previous, Candidates, *Seen);
        UE::Mass::Utils::CreateEntityCollections(Manager, Candidates, FMassArchetypeEntityCollection::NoDuplicates, Sets);
    } else {
        UE::Mass::Utils::CreateEntityCollections(Manager, Previous, FMassArchetypeEntityCollection::FoldDuplicates, Sets);
    }
    Owner = Client;
    // A reserved entity could enter its first chunk without changing any of the recorded chunks.
    if (Owner.IsValid() && Previous.ContainsByPredicate([&](auto Entity) { return !Manager.IsEntityActive(Entity); })) {
        Owner = {};
    }
}

UMythicNpcGatherProcessor::ESelection UMythicNpcGatherProcessor::Gather(FMassEntityManager& Manager,
        const FMassClientReplicationInfo& Client, int32 Slot, FMassClientHandle Owner, FHashTable* Seen) {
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
    if (Current != INDEX_NONE && Selections[Current].Matches(Candidates)) {
        if (Current != Slot) Selections[Slot].Reset();
        return ESelection::Shared;
    }
    Current = Slot;
    auto& Selection = Selections[Slot];
    if (Selection.CanRetain(Owner, Candidates)) return ESelection::Retained;
    Selection.Rebuild(Manager, Candidates, Owner, Seen);
    return ESelection::Fresh;
}

void UMythicNpcGatherProcessor::Select(FMassExecutionContext& Context, FMassClientReplicationInfo& Client) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcSelect);
    const auto& Selection = Selections[Current];
    Slots.Reset(Selection.Previous.Num());
    Rows.ForEachEntityChunkInCollections(Selection.Sets, Context, [&](FMassExecutionContext& Chunk) {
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
    Rows.ForEachEntityChunkInCollections(Selections[Current].Sets, Context, [&](FMassExecutionContext& Chunk) {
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
    const auto& Previous = Selections[Current].Previous;
    const auto& Sets = Selections[Current].Sets;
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
    Rows.ForEachEntityChunkInCollections(Selections[Current].Sets, Context, [&](FMassExecutionContext& Chunk) {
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
        Selections.Reset();
        Super::Execute(Manager, Context);
        return;
    }
    PrepareExecution(Manager);
    const auto& LOD = Context.GetSubsystemChecked<UMassLODSubsystem>();
    FMassReplicationContext Replication(*Manager.GetWorld(), LOD, *ReplicationSubsystem);
    const auto& Clients = ReplicationSubsystem->GetClientReplicationHandles();
    Current = INDEX_NONE;
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    static const bool bVerify = FParse::Param(FCommandLine::Get(), TEXT("MythicVerifyGather"));
    static const bool bRemember = bVerify || FParse::Param(FCommandLine::Get(), TEXT("MythicRememberGather"));
    static const bool bDistinct = bVerify || FParse::Param(FCommandLine::Get(), TEXT("MythicDistinctGather"));
    auto* Seen = bDistinct ? &FirstVisits : nullptr;
    auto* Views = Replication.World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    Selections.SetNum(bRemember ? Clients.Num() : 1, EAllowShrinking::No);
    int32 Used = 0;
#else
    Selections.SetNum(1, EAllowShrinking::No);
#endif
    for (const auto Handle : Clients) {
        auto* Client = ReplicationSubsystem->GetMutableClientReplicationInfo(Handle);
        if (!Client) continue;
        FMythicMassViewers::CollectForReplication(LOD, Client->Handles, Viewers);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
        const auto Selection = Gather(Manager, *Client, bRemember ? Used++ : 0,
            bRemember ? Handle : FMassClientHandle{}, Seen);
        const bool bHaveReference = bVerify && ReadReference(Context, *Client, Handle);
#else
        Gather(Manager, *Client, 0, {}, nullptr);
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
            Stats.Reused += Selection != ESelection::Fresh;
            Stats.Retained += Selection == ESelection::Retained;
            Stats.Recipients += Slots.Num();
            if (Seen && Selection == ESelection::Fresh) {
                const int32 Raw = Selections[Current].Previous.Num();
                Stats.Raw += Raw;
                Stats.Duplicates += Raw - Candidates.Num();
                Stats.IndexBytes = FMath::Max(Stats.IndexBytes, int64(FMythicNpcSelection::IndexBytes(*Seen)));
            }
            if (bVerify) {
                ++Stats.Verified;
                if (!bHaveReference || !Matches(Context, *Client)) ++Stats.Different;
            }
        }
#endif
    }
    Viewers.Reset();
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    if (bRemember) Selections.SetNum(Used, EAllowShrinking::No);
    if (Views) {
        int64 Bytes = Selections.GetAllocatedSize();
        for (const auto& Selection : Selections) {
            Bytes += Selection.Previous.GetAllocatedSize() + Selection.Sets.GetAllocatedSize();
        }
        auto& Stats = Views->GatherStats;
        if (bRemember) Stats.SelectionBytes = FMath::Max(Stats.SelectionBytes, Bytes);
        Bytes += Candidates.GetAllocatedSize();
        Stats.WorkBytes = FMath::Max(Stats.WorkBytes, Bytes);
    }
    if (bRemember) return;
#endif
    Selections[0].Reset();
#endif
}
