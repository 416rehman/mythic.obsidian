#include "World/LivingWorld/Social/SocialGraph.h"
#include "Settings/MythicKnowledgeSettings.h"

void UMythicSocialGraph::Initialize(int32 InMaxEdgesPerEntity, float InPruneStrengthThreshold, float InEdgeDecayRate) {
    ResetForLivingWorldRestore();
    MaxEdgesPerEntity = FMath::Max(1, InMaxEdgesPerEntity);
    PruneStrengthThreshold = FMath::Clamp(InPruneStrengthThreshold, 0.f, 1.f);
    EdgeDecayRate = FMath::Max(InEdgeDecayRate, 0.f);
}

void UMythicSocialGraph::ResetForLivingWorldRestore() {
    check(IsInGameThread());
    RowBySource.Reset();
    Sources.Reset();
    Edges.Reset();
    FirstIncoming.Reset();
    Incoming.Reset();
    EdgeCount = 0;
    NextPruneTime = 0;
    PruneCursor = 0;
}

TConstArrayView<FMythicSocialEdge> UMythicSocialGraph::Outgoing(FMassEntityHandle Source) const {
    check(IsInGameThread());
    if (const int32 *Row = RowBySource.Find(Source)) {
        return {Edges.GetData() + *Row * MaxEdgesPerEntity, Sources[*Row].Count};
    }
    return {};
}

FMythicSocialStrengths UMythicSocialGraph::CaptureStrengths(FMassEntityHandle Source, double WorldTime) const {
    FMythicSocialStrengths Result;
    for (const auto &Edge : Outgoing(Source)) {
        const uint8 Relation = static_cast<uint8>(Edge.Relation);
        Result.Present |= 1u << Relation;
        float &Peak = Result.Peak[Relation];
        if (Edge.Strength > Peak) {
            Peak = FMath::Max(Peak, ApplyDecay(Edge, WorldTime, EdgeDecayRate));
        }
    }
    return Result;
}

void UMythicSocialGraph::AddOrStrengthenEdge(
    FMassEntityHandle Source, FMassEntityHandle Target, EMythicSocialRelation Relation,
    float InitStrength, double WorldTime, FMythicFactionId TargetFaction) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSocialGraph_AddOrStrengthen);
    check(IsInGameThread());
    if (!Source.IsValid() || !Target.IsValid() || Source == Target || Relation >= EMythicSocialRelation::COUNT
        || !MaxEdgesPerEntity || !FMath::IsFinite(InitStrength) || !FMath::IsFinite(WorldTime)) {
        return;
    }

    const int32 Row = RowBySource.FindOrAdd(Source, Sources.Num());
    if (Row == Sources.Num()) {
        Sources.Add(FSourceRow{Source});
        Edges.AddDefaulted(MaxEdgesPerEntity);
        Incoming.AddDefaulted(MaxEdgesPerEntity);
    }
    int32 &Count = Sources[Row].Count;
    const int32 Start = Row * MaxEdgesPerEntity;
    for (int32 Index = Start; Index < Start + Count; ++Index) {
        auto &Edge = Edges[Index];
        if (Edge.TargetEntity == Target) {
            // The elapsed decay belongs to the old interaction, before today's contribution.
            Edge.Strength = FMath::Clamp(ApplyDecay(Edge, WorldTime, EdgeDecayRate) + InitStrength, 0.f, 1.f);
            Edge.LastInteractionTime = FMath::Max(Edge.LastInteractionTime, WorldTime);
            Edge.Relation = Relation;
            Edge.TargetFaction = TargetFaction;
            return;
        }
    }

    int32 Slot = Start + Count;
    if (Count == MaxEdgesPerEntity) {
        Slot = Start;
        float Weakest = ApplyDecay(Edges[Start], WorldTime, EdgeDecayRate);
        for (int32 Index = Start + 1; Index < Start + Count; ++Index) {
            const float Strength = ApplyDecay(Edges[Index], WorldTime, EdgeDecayRate);
            if (Strength < Weakest) {
                Slot = Index;
                Weakest = Strength;
            }
        }
        DetachIncoming(Slot);
    } else {
        ++Count;
        ++EdgeCount;
    }

    Edges[Slot] = {Target, Relation, TargetFaction, FMath::Clamp(InitStrength, 0.f, 1.f), WorldTime};
    int32 &Head = FirstIncoming.FindOrAdd(Target, INDEX_NONE);
    Incoming[Slot] = {INDEX_NONE, Head};
    if (Head != INDEX_NONE) {
        Incoming[Head].Previous = Slot;
    }
    Head = Slot;
}

void UMythicSocialGraph::DetachIncoming(int32 Slot) {
    const auto &Link = Incoming[Slot];
    if (Link.Previous != INDEX_NONE) {
        Incoming[Link.Previous].Next = Link.Next;
    } else if (Link.Next != INDEX_NONE) {
        FirstIncoming.FindChecked(Edges[Slot].TargetEntity) = Link.Next;
    } else {
        FirstIncoming.Remove(Edges[Slot].TargetEntity);
    }
    if (Link.Next != INDEX_NONE) {
        Incoming[Link.Next].Previous = Link.Previous;
    }
}

void UMythicSocialGraph::MoveSlot(int32 From, int32 To) {
    Edges[To] = Edges[From];
    Incoming[To] = Incoming[From];
    const auto &Link = Incoming[To];
    if (Link.Previous != INDEX_NONE) {
        Incoming[Link.Previous].Next = To;
    } else {
        FirstIncoming.FindChecked(Edges[To].TargetEntity) = To;
    }
    if (Link.Next != INDEX_NONE) {
        Incoming[Link.Next].Previous = To;
    }
}

void UMythicSocialGraph::RemoveSlot(int32 Slot) {
    DetachIncoming(Slot);
    --EdgeCount;
    const int32 Row = Slot / MaxEdgesPerEntity;
    --Sources[Row].Count;
    const int32 Last = Row * MaxEdgesPerEntity + Sources[Row].Count;
    if (Last != Slot) {
        MoveSlot(Last, Slot);
    }
    if (Sources[Row].Count) {
        return;
    }

    RowBySource.Remove(Sources[Row].Source);
    const int32 Tail = Sources.Num() - 1;
    if (Row != Tail) {
        for (int32 Index = 0; Index < Sources[Tail].Count; ++Index) {
            MoveSlot(Tail * MaxEdgesPerEntity + Index, Row * MaxEdgesPerEntity + Index);
        }
        RowBySource.FindChecked(Sources[Tail].Source) = Row;
    }
    Sources.RemoveAtSwap(Row, 1, EAllowShrinking::No);
    Edges.SetNum(Tail * MaxEdgesPerEntity, EAllowShrinking::No);
    Incoming.SetNum(Edges.Num(), EAllowShrinking::No);
    PruneCursor = FMath::Min(PruneCursor, Tail);
}

bool UMythicSocialGraph::RemoveEdge(FMassEntityHandle Source, FMassEntityHandle Target) {
    for (const auto &Edge : Outgoing(Source)) {
        if (Edge.TargetEntity == Target) {
            RemoveSlot(static_cast<int32>(&Edge - Edges.GetData()));
            return true;
        }
    }
    return false;
}

void UMythicSocialGraph::RemoveAllEdges(FMassEntityHandle Entity, TArray<FMassEntityHandle> &OutSeveredConnections) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSocialGraph_RemoveAllEdges);
    check(IsInGameThread());
    OutSeveredConnections.Reset();
    if (const int32 *Row = RowBySource.Find(Entity)) {
        const int32 Start = *Row * MaxEdgesPerEntity;
        for (int32 Slot = Start + Sources[*Row].Count - 1; Slot >= Start; --Slot) {
            const auto Other = Edges[Slot].TargetEntity;
            // A reciprocal connection is reported once, when the reverse edge is severed.
            if (!Outgoing(Other).ContainsByPredicate([Entity](const auto &Edge) { return Edge.TargetEntity == Entity; })) {
                OutSeveredConnections.Add(Other);
            }
            RemoveSlot(Slot);
        }
    }
    while (const int32 *Slot = FirstIncoming.Find(Entity)) {
        OutSeveredConnections.Add(Sources[*Slot / MaxEdgesPerEntity].Source);
        RemoveSlot(*Slot);
    }
}

int32 UMythicSocialGraph::CopyEdges(FMassEntityHandle Source, TOptional<EMythicSocialRelation> Relation,
                                   double WorldTime, TArray<FMythicSocialEdge> &OutEdges) const {
    const auto Row = Outgoing(Source);
    OutEdges.Reset(Row.Num());
    for (const auto &Edge : Row) {
        if (!Relation || Edge.Relation == *Relation) {
            OutEdges.Add_GetRef(Edge).Strength = ApplyDecay(Edge, WorldTime, EdgeDecayRate);
        }
    }
    return OutEdges.Num();
}

int32 UMythicSocialGraph::GetEdges(FMassEntityHandle Source, double WorldTime, TArray<FMythicSocialEdge> &OutEdges) const {
    return CopyEdges(Source, {}, WorldTime, OutEdges);
}

int32 UMythicSocialGraph::GetEdgesByRelation(
    FMassEntityHandle Source, EMythicSocialRelation Relation, double WorldTime, TArray<FMythicSocialEdge> &OutEdges) const {
    return CopyEdges(Source, Relation, WorldTime, OutEdges);
}

bool UMythicSocialGraph::HasEdge(FMassEntityHandle Source, FMassEntityHandle Target, double WorldTime, FMythicSocialEdge &OutEdge) const {
    for (const auto &Edge : Outgoing(Source)) {
        if (Edge.TargetEntity == Target) {
            OutEdge = Edge;
            OutEdge.Strength = ApplyDecay(Edge, WorldTime, EdgeDecayRate);
            return true;
        }
    }
    return false;
}

int32 UMythicSocialGraph::GetTotalEdgeCount() const {
    check(IsInGameThread());
    return EdgeCount;
}

int32 UMythicSocialGraph::GetEntityCount() const {
    check(IsInGameThread());
    return Sources.Num();
}

void UMythicSocialGraph::PruneDue(double WorldTime, const UMythicKnowledgeSettings &Settings) {
    check(IsInGameThread());
    if (Sources.IsEmpty() || WorldTime < NextPruneTime) {
        return;
    }
    PruneStaleEdges(WorldTime, Settings.SocialPruneEntitiesPerTick);
    if (!PruneCursor) {
        NextPruneTime = WorldTime + Settings.SocialPruneIntervalSeconds;
    }
}

int32 UMythicSocialGraph::PruneStaleEdges(double WorldTime, int32 MaxEntitiesPerCall) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSocialGraph_PruneStaleEdges);
    check(IsInGameThread());
    const int32 Before = EdgeCount;
    if (!PruneCursor) {
        PruneCursor = Sources.Num();
    }
    // Descending passes never revisit a tail row swapped into a vacated slot.
    const int32 Budget = FMath::Min(PruneCursor, MaxEntitiesPerCall);
    for (int32 Index = 0; Index < Budget; ++Index) {
        const int32 Row = --PruneCursor;
        const int32 Start = Row * MaxEdgesPerEntity;
        for (int32 Slot = Start + Sources[Row].Count - 1; Slot >= Start; --Slot) {
            if (ApplyDecay(Edges[Slot], WorldTime, EdgeDecayRate) < PruneStrengthThreshold) {
                RemoveSlot(Slot);
            }
        }
    }
    return Before - EdgeCount;
}

float UMythicSocialGraph::ApplyDecay(const FMythicSocialEdge &Edge, double WorldTime, float DecayRate) {
    if (DecayRate <= 0.0f || WorldTime <= Edge.LastInteractionTime) {
        return Edge.Strength;
    }
    const double Elapsed = WorldTime - Edge.LastInteractionTime;
    return Edge.Strength * FMath::Exp(-DecayRate * static_cast<float>(Elapsed));
}
