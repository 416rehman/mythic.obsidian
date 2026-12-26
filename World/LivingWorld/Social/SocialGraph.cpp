#include "World/LivingWorld/Social/SocialGraph.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/LivingWorld/Social/MythicSavedPeople.h"

void UMythicSocialGraph::Initialize(int32 InMaxEdgesPerEntity, float InPruneStrengthThreshold, float InEdgeDecayRate) {
    Reset();
    MaxEdgesPerEntity = FMath::Max(1, InMaxEdgesPerEntity);
    PruneStrengthThreshold = FMath::Clamp(InPruneStrengthThreshold, 0.f, 1.f);
    EdgeDecayRate = FMath::Max(InEdgeDecayRate, 0.f);
}

void UMythicSocialGraph::Reset() {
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

TConstArrayView<FMythicSocialEdge> UMythicSocialGraph::Outgoing(const FMythicEntityId& Source) const {
    if (const int32 *Row = RowBySource.Find(Source)) {
        return {Edges.GetData() + *Row * MaxEdgesPerEntity, Sources[*Row].Count};
    }
    return {};
}

FMythicSocialStrengths UMythicSocialGraph::CaptureStrengths(const FMythicEntityId& Source, double WorldTime) const {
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

void UMythicSocialGraph::VisitIncoming(const FMythicEntityId& Target,
    TFunctionRef<void(const FMythicEntityId&, const FMythicSocialEdge&)> Visit) const {
    const int32* Head = FirstIncoming.Find(Target);
    for (int32 Slot = Head ? *Head : INDEX_NONE; Slot != INDEX_NONE; Slot = Incoming[Slot].Next) {
        Visit(Sources[Slot / MaxEdgesPerEntity].Source, Edges[Slot]);
    }
}

void UMythicSocialGraph::AddOrStrengthenEdge(const FMythicEntityId& Source, const FMythicEntityId& Target,
    EMythicSocialRelation Relation, float InitStrength, double WorldTime, bool bLasting) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSocialGraph_AddOrStrengthen);
    check(IsInGameThread());
    if (!Source.IsValid() || !Target.IsValid() || Source == Target || Relation >= EMythicSocialRelation::COUNT
        || !MaxEdgesPerEntity || !FMath::IsFinite(InitStrength) || !FMath::IsFinite(WorldTime)) {
        return;
    }

    if (const auto* Known = FindEdge(Source, Target)) {
        auto& Edge = Edges[static_cast<int32>(Known - Edges.GetData())];
        // The elapsed decay belongs to the old interaction, before today's contribution.
        const float Current = ApplyDecay(Edge, WorldTime, EdgeDecayRate);
        const bool bTurns = (Edge.Relation == EMythicSocialRelation::Rival) != (Relation == EMythicSocialRelation::Rival);
        const float Strength = bTurns ? Current - InitStrength : Current + InitStrength;
        // A grudge uses up a friendship before it takes its place. Kin who fall out stay kin.
        if (!Edge.bLasting && (!bTurns || Strength < 0.f)) Edge.Relation = Relation;
        Edge.Strength = FMath::Clamp(Edge.bLasting ? Strength : FMath::Abs(Strength), 0.f, 1.f);
        Edge.LastInteractionTime = FMath::Max(Edge.LastInteractionTime, WorldTime);
        if (bLasting) {
            Edge.Relation = Relation;
            Edge.bLasting = true;
        }
        return;
    }

    const int32* Known = RowBySource.Find(Source);
    int32 Slot = INDEX_NONE;
    if (Known && Sources[*Known].Count == MaxEdgesPerEntity) {
        const int32 Start = *Known * MaxEdgesPerEntity;
        float Weakest = TNumericLimits<float>::Max();
        for (int32 Index = Start; Index < Start + MaxEdgesPerEntity; ++Index) {
            if (Edges[Index].bLasting) continue;
            const float Strength = ApplyDecay(Edges[Index], WorldTime, EdgeDecayRate);
            if (Strength < Weakest) {
                Slot = Index;
                Weakest = Strength;
            }
        }
        if (Slot == INDEX_NONE) return;
        DetachIncoming(Slot);
    } else {
        const int32 Row = Known ? *Known : Sources.Num();
        if (!Known) {
            RowBySource.Add(Source, Row);
            Sources.Add(FSourceRow{Source});
            Edges.AddDefaulted(MaxEdgesPerEntity);
            Incoming.AddDefaulted(MaxEdgesPerEntity);
        }
        Slot = Row * MaxEdgesPerEntity + Sources[Row].Count++;
        ++EdgeCount;
    }

    Edges[Slot] = {Target, WorldTime, FMath::Clamp(InitStrength, 0.f, 1.f), Relation, bLasting};
    int32& Head = FirstIncoming.FindOrAdd(Target, INDEX_NONE);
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
        FirstIncoming.FindChecked(Edges[Slot].Target) = Link.Next;
    } else {
        FirstIncoming.Remove(Edges[Slot].Target);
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
        FirstIncoming.FindChecked(Edges[To].Target) = To;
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

const FMythicSocialEdge* UMythicSocialGraph::FindEdge(const FMythicEntityId& Source, const FMythicEntityId& Target) const {
    return Outgoing(Source).FindByPredicate([&Target](const auto& Edge) { return Edge.Target == Target; });
}

bool UMythicSocialGraph::RemoveEdge(const FMythicEntityId& Source, const FMythicEntityId& Target) {
    check(IsInGameThread());
    const auto* Edge = FindEdge(Source, Target);
    if (!Edge) return false;
    RemoveSlot(static_cast<int32>(Edge - Edges.GetData()));
    return true;
}

void UMythicSocialGraph::RemoveOutgoing(const FMythicEntityId& Person) {
    check(IsInGameThread());
    while (const int32* Row = RowBySource.Find(Person)) RemoveSlot(*Row * MaxEdgesPerEntity + Sources[*Row].Count - 1);
}

void UMythicSocialGraph::RemoveAllEdges(const FMythicEntityId& Person) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSocialGraph_RemoveAllEdges);
    RemoveOutgoing(Person);
    while (const int32* Slot = FirstIncoming.Find(Person)) RemoveSlot(*Slot);
}

void UMythicSocialGraph::PartWith(const FMythicEntityId& Person, double WorldTime) {
    RemoveOutgoing(Person);
    const int32* Head = FirstIncoming.Find(Person);
    for (int32 Slot = Head ? *Head : INDEX_NONE; Slot != INDEX_NONE; Slot = Incoming[Slot].Next) {
        if (!Edges[Slot].bLasting) continue;
        Edges[Slot].bLasting = false;
        Edges[Slot].LastInteractionTime = WorldTime;
    }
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
    if (Edge.bLasting || DecayRate <= 0.0f || WorldTime <= Edge.LastInteractionTime) {
        return Edge.Strength;
    }
    const double Elapsed = WorldTime - Edge.LastInteractionTime;
    return Edge.Strength * FMath::Exp(-DecayRate * static_cast<float>(Elapsed));
}

bool UMythicSocialGraph::CaptureCheckpoint(FCheckpoint& Pending) const {
    check(IsInGameThread());
    Pending.Sources.Reserve(Sources.Num());
    Pending.Edges.Reserve(EdgeCount);
    for (int32 Row = 0; Row < Sources.Num(); ++Row) {
        Pending.Sources.Emplace(Sources[Row].Source, Sources[Row].Count);
        Pending.Edges.Append(Edges.GetData() + Row * MaxEdgesPerEntity, Sources[Row].Count);
    }
    return true;
}

void UMythicSocialGraph::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    FMythicSavedPeople People;
    if (Ar.IsSaving()) {
        for (const auto& [Source, Count] : Pending.Sources) People.Add(Source);
        for (const auto& Edge : Pending.Edges) People.Add(Edge.Target);
    }
    People.VisitAll(Ar);
    MythicArchive::VisitRows(Ar, Pending.Sources, 2 * sizeof(uint8), [&](TPair<FMythicEntityId, int32>& Row) {
        People.Visit(Ar, Row.Key);
        uint32 Count = Row.Value;
        Ar.SerializeIntPacked(Count);
        Row.Value = static_cast<int32>(Count);
        if (!Row.Key.IsValid() || Row.Value <= 0) Ar.SetError();
    });
    MythicArchive::VisitRows(Ar, Pending.Edges, 2 * sizeof(uint8) + sizeof(float), [&](FMythicSocialEdge& Edge) {
        People.Visit(Ar, Edge.Target);
        // The relation and whether it lasts share a byte.
        uint8 Kind = 2 * static_cast<uint8>(Edge.Relation) + Edge.bLasting;
        Ar << Kind << Edge.Strength;
        Edge.bLasting = Kind % 2 != 0;
        Edge.Relation = static_cast<EMythicSocialRelation>(Kind / 2);
        // A lasting tie never needs to know when it was last strengthened.
        if (!Edge.bLasting) Ar << Edge.LastInteractionTime;
        if (!Edge.Target.IsValid() || Edge.Relation >= EMythicSocialRelation::COUNT || !(Edge.Strength >= 0.f && Edge.Strength <= 1.f)
            || !FMath::IsFinite(Edge.LastInteractionTime)) Ar.SetError();
    });
    int64 Ties = 0;
    for (const auto& [Source, Count] : Pending.Sources) Ties += Count;
    if (Ties != Pending.Edges.Num()) Ar.SetError();
}

void UMythicSocialGraph::InstallCheckpoint(FCheckpoint&& Pending) {
    Reset();
    int32 Next = 0;
    for (const auto& [Source, Count] : Pending.Sources) {
        for (const int32 End = Next + Count; Next < End; ++Next) {
            const auto& Edge = Pending.Edges[Next];
            AddOrStrengthenEdge(Source, Edge.Target, Edge.Relation, Edge.Strength, Edge.LastInteractionTime, Edge.bLasting);
        }
    }
}
