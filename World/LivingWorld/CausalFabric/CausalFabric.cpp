#include "World/LivingWorld/CausalFabric/CausalFabric.h"

#include "Utility/MythicArchive.h"
#include "Engine/World.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"

#include <atomic>
#include <climits>

namespace MythicWorldRecord {
constexpr uint32 PageSize = sizeof(uint64) * CHAR_BIT;

struct FPageIndex {
    double Earliest = MAX_dbl;
    double Latest = 0.0;
    uint64 Cells[PageSize];
    uint64 Factions[PageSize];
    uint64 Tags[PageSize];
    uint64 Subjects[PageSize];
    uint64 Public;
    uint16 Categories;
    float MaxSignificance;
};

struct FPublicFilter {
    float Significance;
    uint16 Categories;
};

struct FPage {
    FMythicWorldEvent Events[PageSize];
    FPublicFilter Filters[PageSize];
    FPageIndex Index;
    int32 Owners = 0;
    FPage *Next = nullptr;
    uint64 Epoch = 0;
    uint32 Ordinal = 0;

    void Append(uint32 Row, const FMythicWorldEvent &Event) {
        const uint32 Offset = Row % PageSize;
        Events[Offset] = Event;
        Events[Offset].EventId = Row + 1;
        const uint64 Bit = uint64(1) << Offset;
        Index.Cells[GetTypeHash(Event.Cell) % PageSize] |= Bit;
        Index.Factions[Event.PrimaryFaction.Index % PageSize] |= Bit;
        Index.Tags[GetTypeHash(Event.EventTag) % PageSize] |= Bit;
        if (Event.PerpEntityId.IsValid()) {
            Index.Subjects[GetTypeHash(Event.PerpEntityId) % PageSize] |= Bit;
        }
        if (Event.VictimEntityId.IsValid()) {
            Index.Subjects[GetTypeHash(Event.VictimEntityId) % PageSize] |= Bit;
        }
        Index.Categories |= Event.CategoryFlags;
        Index.Earliest = FMath::Min(Index.Earliest, Event.WorldTime);
        Index.Latest = FMath::Max(Index.Latest, Event.WorldTime);
        FPublicFilter &Filter = Filters[Offset];
        Filter.Significance = Event.Significance;
        Filter.Categories = Event.VisibilityGroup ? 0 : Event.CategoryFlags;
        if (Filter.Categories) {
            Index.Public |= Bit;
            Index.MaxSignificance = FMath::Max(Index.MaxSignificance, Filter.Significance);
        }
    }
};

using FSummary = FMythicWorldEventSummary;

struct FSummaryKey : DefaultKeyFuncs<FSummary> {
    static bool Matches(const FSummary &A, const FSummary &B) {
        return A.Cell == B.Cell && A.Subject == B.Subject && A.Faction == B.Faction
            && A.EventTag == B.EventTag && A.VisibilityGroup == B.VisibilityGroup;
    }

    static uint32 GetKeyHash(const FSummary &Key) {
        return HashCombineFast(HashCombineFast(GetTypeHash(Key.Cell), GetTypeHash(Key.Subject)),
                               HashCombineFast(GetTypeHash(Key.Faction), GetTypeHash(Key.EventTag) ^ Key.VisibilityGroup));
    }
};

using FSummaries = TSet<FSummary, FSummaryKey>;

struct FCursor {
    uint32 Last = 0;
    FSummaries Missed;
};

struct FHistory {
    FSummaries Totals;
    FCursor Cursors[static_cast<uint8>(EMythicRecordReader::Count)];
    FPage *NextPage = nullptr;
    uint32 Through = 0;

    void Fold(const FMythicWorldEvent &Event) {
        if (Event.Retention != EMythicRecordRetention::Summary) {
            return;
        }
        FSummary Key;
        Key.Cell = Event.Cell;
        if (Event.bRetainSubject) {
            Key.Subject = Event.Subject();
        }
        Key.VisibilityGroup = Event.VisibilityGroup;
        Key.Faction = Event.PrimaryFaction;
        Key.EventTag = Event.EventTag;
        auto Accumulate = [&](FSummaries &Table) {
            FSummary *Row = Table.Find(Key);
            if (!Row) {
                Row = &Table[Table.Add(Key)];
                Row->FirstEventId = Event.EventId;
            }
            ++Row->Count;
            Row->LastEventId = Event.EventId;
            Row->LastWorldTime = Event.WorldTime;
            Row->LastSignificance = Event.Significance;
            Row->TotalSignificance += Event.Significance;
        };
        Accumulate(Totals);
        for (FCursor &Cursor : Cursors) {
            if (Cursor.Last < Event.EventId) {
                Accumulate(Cursor.Missed);
            }
        }
    }

    static void Copy(const FSummaries &Table, TArray<FSummary> &Out) {
        Out.Reset(Table.Num());
        for (const FSummary &Row : Table) {
            Out.Add(Row);
        }
    }
};

struct FSnapshot {
    std::atomic<uint32> Readers{0};
    uint32 Capacity = 0;
    uint32 Newest = 0;
    uint64 Epoch = 0;
    TArray<FPage *> Pages;
    FPage *FirstPage = nullptr;

    uint32 Count() const { return FMath::Min(Newest, Capacity); }
    uint32 PageCount() const { return Newest / PageSize + (Newest % PageSize != 0); }

    const FPage &PageAt(uint32 Row) const {
        return *Pages[(Row / PageSize) % Pages.Num()];
    }

    const FMythicWorldEvent &EventAt(uint32 Id) const {
        return PageAt(Id - 1).Events[(Id - 1) % PageSize];
    }

    void CopyRange(uint32 Row, uint32 Num, TArray<FMythicWorldEvent> &Out) const {
        Out.Reset(Num);
        while (Num) {
            const uint32 Offset = Row % PageSize;
            const uint32 Run = FMath::Min(Num, PageSize - Offset);
            Out.Append(PageAt(Row).Events + Offset, Run);
            Row += Run;
            Num -= Run;
        }
    }

    uint32 ReadSince(uint32 &Last, TArray<FMythicWorldEvent> &Out, int32 Limit) const {
        if (Last >= Newest || Limit <= 0) {
            Out.Reset();
            return 0;
        }
        const uint32 Start = FMath::Max(Last, Newest - Count());
        const uint32 Lost = Start - Last;
        const uint32 Num = FMath::Min(Newest - Start, static_cast<uint32>(Limit));
        CopyRange(Start, Num, Out);
        Last = Start + Num;
        return Lost;
    }

    void ReadCellSince(FMythicCellRecordRead &Read, double MinTime, double MaxTime, int32 Limit) const {
        Read.Events.Reset();
        Read.LostToRetention = 0;
        if (Read.Epoch != Epoch) {
            Read.Epoch = Epoch;
            Read.LastEventId = 0;
        }
        if (Read.LastEventId >= Newest || Limit <= 0) {
            return;
        }
        const uint32 Start = FMath::Max(Read.LastEventId, Newest - Count());
        Read.LostToRetention = Start - Read.LastEventId;
        const uint32 Bucket = GetTypeHash(Read.Cell) % PageSize;
        for (uint32 Row = Start; Row < Newest;) {
            const auto &Page = PageAt(Row);
            const uint32 First = Row % PageSize;
            const uint32 End = First + FMath::Min(PageSize - First, Newest - Row);
            // Only sealed pages have immutable indices. The open tail is stable through the pinned count.
            uint64 Bits = End == PageSize
                ? (Page.Index.Latest < MinTime ? 0 : Page.Index.Cells[Bucket])
                : (uint64(1) << End) - 1;
            Bits &= MAX_uint64 << First;
            while (Bits) {
                const uint32 Offset = static_cast<uint32>(FMath::CountTrailingZeros64(Bits));
                Bits &= Bits - 1;
                const auto &Event = Page.Events[Offset];
                if (Event.Cell != Read.Cell || Event.WorldTime < MinTime) {
                    continue;
                }
                if (Event.WorldTime > MaxTime) {
                    Read.LastEventId = Event.EventId - 1;
                    return;
                }
                Read.Events.Add(Event);
                if (Read.Events.Num() == Limit) {
                    Read.LastEventId = Event.EventId;
                    return;
                }
            }
            Row += End - First;
        }
        Read.LastEventId = Newest;
    }

    template <typename FPageMask, typename FMatches, typename FVisitor>
    void Visit(int32 Limit, FPageMask Mask, FMatches Matches, FVisitor Visitor) const {
        if (Limit <= 0) {
            return;
        }
        int32 Visited = 0;
        const uint32 Base = Newest - Count();
        for (uint32 End = Newest; End > Base && Visited < Limit;) {
            const FPage &Page = PageAt(End - 1);
            const uint32 Last = (End - 1) % PageSize;
            const uint32 First = Last + 1 - FMath::Min(Last + 1, End - Base);
            // A writer may still extend the tail. Only a sealed page has an immutable index.
            uint64 Bits = Last + 1 == PageSize ? Mask(Page.Index) : (uint64(1) << (Last + 1)) - 1;
            Bits &= MAX_uint64 << First;
            while (Bits && Visited < Limit) {
                const uint32 Offset = static_cast<uint32>(FMath::FloorLog2_64(Bits));
                if (Matches(Page, Offset)) {
                    ++Visited;
                    if (!Visitor(Page.Events[Offset])) {
                        return;
                    }
                }
                Bits ^= uint64(1) << Offset;
            }
            End -= Last + 1;
        }
    }

    template <typename FPageMask, typename FMatches, typename FVisitor>
    void VisitTimeRange(double MinTime, double MaxTime, int32 Limit, FPageMask Mask, FMatches Matches,
                        FVisitor Visitor) const {
        auto InRange = [&](const FPageIndex &Index) {
            return Index.Latest < MinTime || Index.Earliest > MaxTime ? uint64(0) : Mask(Index);
        };
        Visit(Limit, InRange, [&](const FPage &Page, uint32 Offset) {
            const auto &Event = Page.Events[Offset];
            return Matches(Event) && Event.WorldTime >= MinTime && Event.WorldTime <= MaxTime;
        }, Visitor);
    }
};

// Slots live for the fabric's lifetime. The pin and recheck must share the writer's atomic
// order so a reader that pins a retired slot cannot read it during reuse.
class FReadView {
public:
    explicit FReadView(const std::atomic<FSnapshot *> &Published) {
        for (;;) {
            Snapshot = Published.load();
            Snapshot->Readers.fetch_add(1);
            if (Published.load() == Snapshot) {
                return;
            }
            Snapshot->Readers.fetch_sub(1);
        }
    }

    FReadView(const FReadView &) = delete;
    FReadView &operator=(const FReadView &) = delete;
    ~FReadView() { Snapshot->Readers.fetch_sub(1); }

    const FSnapshot *operator->() const { return Snapshot; }
    const FSnapshot &operator*() const { return *Snapshot; }

private:
    FSnapshot *Snapshot;
};
}

struct FMythicWorldRecordPublication {
    using FPage = MythicWorldRecord::FPage;
    using FSnapshot = MythicWorldRecord::FSnapshot;
    static constexpr uint32 PageSize = MythicWorldRecord::PageSize;

    struct FIncidentLink { uint32 Root; uint32 Latest; };

    std::atomic<FSnapshot *> Published{nullptr};
    FSnapshot *Writer = nullptr;
    TMap<FGuid, FIncidentLink> IncidentRoots;
    TArray<TUniquePtr<FSnapshot>> Snapshots;
    TArray<TUniquePtr<FPage>> Storage;
    TArray<FPage *> FreePages;
    TArray<FPage *> Retired;
    uint64 Epoch = 0;
    MythicWorldRecord::FHistory History;
    std::atomic<uint32> ReclaimBefore{0};
    uint32 ReclaimedBefore = 0;

    // The game thread must finish folding each page before the writer can reuse it.
    void Compact(const FSnapshot &View) {
        check(IsInGameThread());
        const uint32 End = View.Newest - View.Count();
        if (History.Through >= End) {
            return;
        }
        if (!History.NextPage) {
            History.NextPage = View.FirstPage;
        }
        while (History.Through < End) {
            const uint32 Offset = History.Through % PageSize;
            const uint32 Run = FMath::Min(End - History.Through, PageSize - Offset);
            for (uint32 Index = Offset; Index < Offset + Run; ++Index) {
                History.Fold(History.NextPage->Events[Index]);
            }
            History.Through += Run;
            if (Offset + Run == PageSize) {
                History.NextPage = History.NextPage->Next;
                ReclaimBefore.store(History.Through / PageSize, std::memory_order_release);
            }
        }
    }

    void Restore(FSnapshot &View, MythicWorldRecord::FHistory &&Saved) {
        History = MoveTemp(Saved);
        IncidentRoots.Reset();
        for (uint32 Row = View.Newest - View.Count(); Row < View.Newest; ++Row) {
            const FMythicWorldEvent &Event = View.EventAt(Row + 1);
            if (Event.IncidentId.IsValid()) {
                IncidentRoots.FindOrAdd(Event.IncidentId,
                    FIncidentLink{Event.ParentEventId ? Event.ParentEventId : Event.EventId, Event.EventId}).Latest = Event.EventId;
            }
        }
        FreePages.Append(Retired);
        Retired.Reset();
        ReclaimedBefore = History.Through / PageSize;
        ReclaimBefore.store(ReclaimedBefore, std::memory_order_release);
        Publish(View);
    }

    FPage *TakePage() {
        if (FreePages.IsEmpty()) {
            const uint32 Before = ReclaimBefore.load(std::memory_order_acquire);
            if (Before != ReclaimedBefore) {
                ReclaimedBefore = Before;
                Retired.RemoveAllSwap([&](FPage *Page) {
                    if (Page->Ordinal >= Before) {
                        return false;
                    }
                    FreePages.Add(Page);
                    return true;
                }, EAllowShrinking::No);
            }
            if (FreePages.IsEmpty()) {
                return Storage.Add_GetRef(MakeUnique<FPage>()).Get();
            }
        }
        return FreePages.Pop(EAllowShrinking::No);
    }

    FSnapshot &AcquireSlot() {
        const FSnapshot *Current = Published.load();
        for (const auto &Slot : Snapshots) {
            if (Slot.Get() != Current && Slot.Get() != Writer && Slot->Readers.load() == 0) {
                return *Slot;
            }
        }
        return *Snapshots.Add_GetRef(MakeUnique<FSnapshot>());
    }

    void ReplacePage(FPage *&Slot, FPage *Next) {
        if (Slot && --Slot->Owners == 0) {
            if (Slot->Epoch == Published.load()->Epoch && Slot->Ordinal >= ReclaimedBefore) {
                Retired.Add(Slot);
            }
            else {
                FreePages.Add(Slot);
            }
        }
        Slot = Next;
        if (Slot) {
            ++Slot->Owners;
        }
    }

    void ResetSlot(FSnapshot &Slot, uint32 Capacity, uint64 NewEpoch) {
        for (FPage *&Page : Slot.Pages) {
            ReplacePage(Page, nullptr);
        }
        // The first and last partial pages can straddle a full ring of events.
        Slot.Pages.SetNumZeroed(FMath::DivideAndRoundUp(Capacity - 1, PageSize) + 1);
        Slot.Epoch = NewEpoch;
        Slot.Capacity = Capacity;
        Slot.Newest = 0;
        Slot.FirstPage = nullptr;
    }

    FSnapshot &BeginRestore(uint32 Capacity) {
        while (Snapshots.Num() < 3) {
            ResetSlot(*Snapshots.Add_GetRef(MakeUnique<FSnapshot>()), Capacity, Epoch + 1);
        }
        FSnapshot &Slot = AcquireSlot();
        ResetSlot(Slot, Capacity, ++Epoch);
        const int32 Reserve = Slot.Pages.Num() * 2;
        FreePages.Reserve(Reserve);
        Retired.Reserve(Reserve);
        while (Storage.Num() < Reserve) {
            FreePages.Add(Storage.Add_GetRef(MakeUnique<FPage>()).Get());
        }
        return Slot;
    }

    FSnapshot &BeginWrite() {
        if (Writer) {
            return *Writer;
        }
        Writer = &AcquireSlot();
        const FSnapshot &Source = *Published.load();
        if (Writer->Epoch != Source.Epoch) {
            ResetSlot(*Writer, Source.Capacity, Source.Epoch);
        }

        // Only pages opened since this slot was last published can have new addresses.
        const uint32 PageCount = Source.PageCount();
        const uint32 RingSize = Source.Pages.Num();
        const uint32 First = FMath::Max(Writer->PageCount(), PageCount - FMath::Min(RingSize, PageCount));
        for (uint32 Page = First; Page < PageCount; ++Page) {
            const uint32 Index = Page % RingSize;
            ReplacePage(Writer->Pages[Index], Source.Pages[Index]);
        }
        Writer->Newest = Source.Newest;
        Writer->FirstPage = Source.FirstPage;
        return *Writer;
    }

    void Append(FSnapshot &Target, const FMythicWorldEvent &Event) {
        const uint32 Offset = Target.Newest % PageSize;
        FPage *&Page = Target.Pages[(Target.Newest / PageSize) % Target.Pages.Num()];
        if (!Offset || !Page) {
            FPage *Previous = Target.FirstPage ? Target.Pages[((Target.Newest - 1) / PageSize) % Target.Pages.Num()] : nullptr;
            ReplacePage(Page, TakePage());
            Page->Index = {};
            Page->Next = nullptr;
            Page->Epoch = Target.Epoch;
            Page->Ordinal = Target.Newest / PageSize;
            if (Previous) {
                Previous->Next = Page;
            }
            else {
                Target.FirstPage = Page;
            }
        }
        Page->Append(Target.Newest, Event);
        ++Target.Newest;
    }

    void Publish(FSnapshot &Slot) {
        Published.exchange(&Slot);
        Writer = nullptr;
    }
};

const FMythicEntityId &FMythicWorldEvent::Subject() const {
    const bool bVictim = (CategoryFlags & EMythicEventCategory::Death) && VictimEntityId.IsValid();
    return bVictim || !PerpEntityId.IsValid() ? VictimEntityId : PerpEntityId;
}

void UMythicCausalFabric::Initialize(int32 InCapacity) {
    check(InCapacity > 0);
    if (!Publication) {
        Publication = MakePimpl<FMythicWorldRecordPublication>();
    }
    Publication->Restore(Publication->BeginRestore(FMath::Max(1, InCapacity)), {});
    ResetIntake();
}

uint32 UMythicCausalFabric::AppendEvent(const FMythicWorldEvent &Event, const FMythicWitnessClaim *Claim) {
    auto &Writer = Publication->BeginWrite();
    if (Writer.Newest == MAX_uint32 || Event.ParentEventId > Writer.Newest) {
        return 0;
    }
    if (Writer.Newest >= Writer.Capacity) {
        const auto &Expired = Writer.EventAt(Writer.Newest - Writer.Capacity + 1);
        if (Expired.IncidentId.IsValid() && Expired.IncidentId != Event.IncidentId) {
            const auto *Link = Publication->IncidentRoots.Find(Expired.IncidentId);
            if (Link && Link->Latest == Expired.EventId) {
                Publication->IncidentRoots.Remove(Expired.IncidentId);
            }
        }
    }
    if (Event.IncidentId.IsValid()) {
        const uint32 NextId = Writer.Newest + 1;
        uint32 *Receipt = Claim ? Claim->Root.Get() : nullptr;
        const uint32 Parent = Receipt && *Receipt ? *Receipt : Event.ParentEventId;
        auto &Link = Publication->IncidentRoots.FindOrAdd(Event.IncidentId,
            FMythicWorldRecordPublication::FIncidentLink{Parent ? Parent : NextId, NextId});
        Link.Latest = NextId;
        FMythicWorldEvent Linked = Event;
        if (Link.Root != NextId && !Linked.ParentEventId) {
            Linked.ParentEventId = Link.Root;
        }
        Publication->Append(Writer, Linked);
        if (Receipt) *Receipt = Link.Root;
    } else {
        Publication->Append(Writer, Event);
    }
    return Writer.Newest;
}

void UMythicCausalFabric::CommitWrites() {
    if (Publication && Publication->Writer) {
        Publication->Publish(*Publication->Writer);
    }
}

uint32 UMythicCausalFabric::GetTotalEventCount() const {
    return Publication ? MythicWorldRecord::FReadView(Publication->Published)->Newest : 0;
}

int32 UMythicCausalFabric::GetCapacity() const {
    return Publication ? static_cast<int32>(MythicWorldRecord::FReadView(Publication->Published)->Capacity) : 0;
}

TOptional<FMythicWorldEvent> UMythicCausalFabric::GetEvent(uint32 EventId) const {
    if (!Publication || !EventId) {
        return {};
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    if (EventId > View->Newest || EventId <= View->Newest - View->Count()) {
        return {};
    }
    return View->EventAt(EventId);
}

uint32 UMythicCausalFabric::ReadSince(uint32 &LastEventId, TArray<FMythicWorldEvent> &OutEvents, int32 MaxResults) const {
    if (!Publication) {
        OutEvents.Reset();
        return 0;
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    return View->ReadSince(LastEventId, OutEvents, MaxResults);
}

void UMythicCausalFabric::ReadCellsSince(TArrayView<FMythicCellRecordRead> Reads,
    double MinTime, double MaxTime, int32 PerCellLimit) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldRecord_ReadCellsSince);
    if (!Publication) {
        for (auto &Read : Reads) {
            Read.Events.Reset();
            Read.LostToRetention = 0;
        }
        return;
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    for (auto &Read : Reads) {
        View->ReadCellSince(Read, MinTime, MaxTime, PerCellLimit);
    }
}

uint32 UMythicCausalFabric::ReadSince(EMythicRecordReader Reader, TArray<FMythicWorldEvent> &OutEvents,
                                      TArray<FMythicWorldEventSummary> &OutSummaries, int32 MaxResults) const {
    check(IsInGameThread());
    OutSummaries.Reset();
    if (!Publication || Reader >= EMythicRecordReader::Count || MaxResults <= 0) {
        OutEvents.Reset();
        return 0;
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    Publication->Compact(*View);
    auto &Cursor = Publication->History.Cursors[static_cast<uint8>(Reader)];
    if (!Cursor.Missed.IsEmpty()) {
        MythicWorldRecord::FHistory::Copy(Cursor.Missed, OutSummaries);
        Cursor.Missed.Reset();
    }
    return View->ReadSince(Cursor.Last, OutEvents, MaxResults);
}

void UMythicCausalFabric::CompactPublishedEvents() {
    if (Publication) {
        const MythicWorldRecord::FReadView View(Publication->Published);
        Publication->Compact(*View);
    }
}

void UMythicCausalFabric::GetCompactedSummaries(TArray<FMythicWorldEventSummary> &OutSummaries) const {
    if (!Publication) {
        OutSummaries.Reset();
        return;
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    Publication->Compact(*View);
    MythicWorldRecord::FHistory::Copy(Publication->History.Totals, OutSummaries);
}

TArray<FMythicWorldEvent> UMythicCausalFabric::GetRecentEvents(int32 MaxCount) const {
    TArray<FMythicWorldEvent> Out;
    if (Publication && MaxCount > 0) {
        const MythicWorldRecord::FReadView View(Publication->Published);
        const uint32 Count = FMath::Min(View->Count(), static_cast<uint32>(MaxCount));
        View->CopyRange(View->Newest - Count, Count, Out);
    }
    return Out;
}

void UMythicCausalFabric::GetRecentPublicEvents(
    uint16 CategoryMask, float MinSignificance, int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const {
    OutEvents.Reset();
    if (!Publication || !CategoryMask || MaxResults <= 0) {
        return;
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    View->Visit(MaxResults,
        [&](const auto &Index) {
            return (Index.Categories & CategoryMask) && Index.MaxSignificance >= MinSignificance ? Index.Public : uint64(0);
        },
        [&](const auto &Page, uint32 Offset) {
            const auto &Filter = Page.Filters[Offset];
            return (Filter.Categories & CategoryMask) && Filter.Significance >= MinSignificance;
        },
        [&OutEvents](const FMythicWorldEvent &Event) {
            OutEvents.Add(Event);
            return true;
        });
}

void UMythicCausalFabric::VisitEventsByTag(
    const FGameplayTag &Tag, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const {
    if (!Publication || !Tag.IsValid() || MaxResults <= 0) {
        return;
    }
    const uint32 Bucket = GetTypeHash(Tag) % MythicWorldRecord::PageSize;
    const MythicWorldRecord::FReadView View(Publication->Published);
    View->VisitTimeRange(MinWorldTime, MaxWorldTime, MaxResults,
        [Bucket](const auto &Index) { return Index.Tags[Bucket]; },
        [&](const auto &Event) { return Event.EventTag == Tag; },
        Visitor);
}

void UMythicCausalFabric::QueryEventsByTag(
    const FGameplayTag &Tag, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const {
    OutEvents.Reset();
    VisitEventsByTag(Tag, MinWorldTime, MaxWorldTime, MaxResults, [&](const FMythicWorldEvent &Event) {
        OutEvents.Add(Event);
        return true;
    });
}

void UMythicCausalFabric::VisitEventsBySubject(
    const FMythicEntityId &Subject, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const {
    if (!Publication || !Subject.IsValid() || MaxResults <= 0) {
        return;
    }
    const uint32 Bucket = GetTypeHash(Subject) % MythicWorldRecord::PageSize;
    const MythicWorldRecord::FReadView View(Publication->Published);
    View->VisitTimeRange(MinWorldTime, MaxWorldTime, MaxResults,
        [Bucket](const auto &Index) { return Index.Subjects[Bucket]; },
        [&](const auto &Event) { return Event.PerpEntityId == Subject || Event.VictimEntityId == Subject; },
        Visitor);
}

void UMythicCausalFabric::QueryEventsBySubject(
    const FMythicEntityId &Subject, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const {
    OutEvents.Reset();
    VisitEventsBySubject(Subject, MinWorldTime, MaxWorldTime, MaxResults, [&](const FMythicWorldEvent &Event) {
        OutEvents.Add(Event);
        return true;
    });
}

void UMythicCausalFabric::VisitEventsByCell(
    const FMythicCellCoord &Cell, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const {
    if (!Publication || MaxResults <= 0) {
        return;
    }
    const uint32 Bucket = GetTypeHash(Cell) % MythicWorldRecord::PageSize;
    const MythicWorldRecord::FReadView View(Publication->Published);
    View->VisitTimeRange(MinWorldTime, MaxWorldTime, MaxResults,
        [Bucket](const auto &Index) { return Index.Cells[Bucket]; },
        [&](const auto &Event) { return Event.Cell == Cell; },
        Visitor);
}

void UMythicCausalFabric::QueryEventsByCell(
    const FMythicCellCoord &Cell, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const {
    OutEvents.Reset();
    VisitEventsByCell(Cell, MinWorldTime, MaxWorldTime, MaxResults, [&](const FMythicWorldEvent &Event) {
        OutEvents.Add(Event);
        return true;
    });
}

void UMythicCausalFabric::VisitEventsByCategory(
    uint16 CategoryMask, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const {
    if (!Publication || !CategoryMask || MaxResults <= 0) {
        return;
    }
    const MythicWorldRecord::FReadView View(Publication->Published);
    View->VisitTimeRange(MinWorldTime, MaxWorldTime, MaxResults,
        [CategoryMask](const auto &Index) { return (Index.Categories & CategoryMask) ? MAX_uint64 : uint64(0); },
        [&](const auto &Event) { return (Event.CategoryFlags & CategoryMask) != 0; },
        Visitor);
}

void UMythicCausalFabric::QueryEventsByCategory(
    uint16 CategoryMask, double MinWorldTime, double MaxWorldTime,
    int32 MaxResults, TArray<FMythicWorldEvent> &OutEvents) const {
    OutEvents.Reset();
    VisitEventsByCategory(CategoryMask, MinWorldTime, MaxWorldTime, MaxResults, [&](const FMythicWorldEvent &Event) {
        OutEvents.Add(Event);
        return true;
    });
}

void UMythicCausalFabric::VisitEventsByFaction(
    const FMythicFactionId &Faction, int32 MaxResults, TFunctionRef<bool(const FMythicWorldEvent &)> Visitor) const {
    if (!Publication || !Faction.IsValid() || MaxResults <= 0) {
        return;
    }
    const uint32 Bucket = Faction.Index % MythicWorldRecord::PageSize;
    const MythicWorldRecord::FReadView View(Publication->Published);
    View->Visit(MaxResults,
        [Bucket](const auto &Index) { return Index.Factions[Bucket]; },
        [&](const auto &Page, uint32 Offset) { return Page.Events[Offset].PrimaryFaction == Faction; },
        Visitor);
}

void UMythicCausalFabric::QueryEventsByFaction(
    const FMythicFactionId &Faction, TArray<FMythicWorldEvent> &OutEvents, int32 MaxResults) const {
    OutEvents.Reset();
    VisitEventsByFaction(Faction, MaxResults, [&](const FMythicWorldEvent &Event) {
        OutEvents.Add(Event);
        return true;
    });
}

namespace {
void SerializeWorldRecordEvent(FArchive &Ar, FMythicWorldEvent &Event) {
    Ar << Event.ParentEventId << Event.IncidentId << Event.WorldTime << Event.Strikes << Event.HealthLost;
    Ar << Event.Cell.X << Event.Cell.Y;
    Ar << Event.PrimaryFaction.Index << Event.SecondaryFaction.Index;
    Ar << Event.EventTag;
    bool bSuccess = false;
    if (!Event.PerpEntityId.NetSerialize(Ar, nullptr, bSuccess) || !bSuccess
        || !Event.VictimEntityId.NetSerialize(Ar, nullptr, bSuccess) || !bSuccess) {
        Ar.SetError();
        return;
    }
    Ar << Event.PerpNameSeed << Event.VictimNameSeed;
    Ar << Event.Significance << Event.CategoryFlags << Event.ActionCategory << Event.VisibilityGroup << Event.Retention << Event.bRetainSubject;
    for (float &Value : Event.MoralVector.AxisValues) {
        Ar << Value;
    }
}

void SerializeSummaries(FArchive &Ar, MythicWorldRecord::FSummaries &Rows, uint32 After, uint32 Through) {
    int32 Count = Rows.Num();
    Ar << Count;
    const uint32 Range = Through - FMath::Min(After, Through);
    if (Ar.IsError() || Count < 0 || static_cast<uint32>(Count) > Range) {
        Ar.SetError();
        return;
    }
    auto SerializeRow = [&](FMythicWorldEventSummary &Row) {
        Ar << Row.Cell.X << Row.Cell.Y << Row.Faction.Index << Row.EventTag;
        bool bSuccess = false;
        if (!Row.Subject.NetSerialize(Ar, nullptr, bSuccess) || !bSuccess) {
            Ar.SetError();
            return;
        }
        Ar << Row.FirstEventId << Row.LastEventId << Row.Count << Row.LastWorldTime << Row.TotalSignificance;
        Ar << Row.LastSignificance << Row.VisibilityGroup;
    };
    if (Ar.IsSaving()) {
        for (auto &Row : Rows) {
            SerializeRow(Row);
        }
        return;
    }
    uint32 Remaining = Range;
    for (int32 Index = 0; Index < Count; ++Index) {
        FMythicWorldEventSummary Row;
        SerializeRow(Row);
        if (Ar.IsError() || !Row.Count || Row.Count > Remaining || Row.FirstEventId <= After
            || Row.FirstEventId > Row.LastEventId || Row.LastEventId > Through
            || Row.Count > Row.LastEventId - Row.FirstEventId + 1 || Rows.Contains(Row)
            || !FMath::IsFinite(Row.LastWorldTime) || !FMath::IsFinite(Row.LastSignificance) || !FMath::IsFinite(Row.TotalSignificance)) {
            Ar.SetError();
            return;
        }
        Remaining -= Row.Count;
        Rows.Add(Row);
    }
}

void SerializeWitnessClaims(FArchive &Ar, TArray<FMythicPendingActionEvent> &Rows, uint32 Newest) {
    int32 Count = Rows.Num();
    uint16 ShortCount = static_cast<uint16>(FMath::Min<int32>(Count, MAX_uint16));
    Ar << ShortCount;
    if (ShortCount == MAX_uint16) {
        Ar << Count;
        if (Count < MAX_uint16) Ar.SetError();
    } else {
        Count = ShortCount;
    }
    if (Ar.IsError()) return;
    if (Ar.IsLoading()) Rows.Reset();
    for (int32 Index = 0; Index < Count; ++Index) {
        auto &Row = Ar.IsLoading() ? Rows.AddDefaulted_GetRef() : Rows[Index];
        auto &Event = Row.WorldEvent;
        SerializeWorldRecordEvent(Ar, Event);
        Ar << Row.Land.Index << Row.IncidentLocation << Row.bRepeat << Row.WitnessRadius << Row.StealthPerceptionScale;
        MythicArchive::VisitRows(Ar, Row.Verdicts, sizeof(uint8) + sizeof(float) + sizeof(int32), [&Ar, &Event](FMythicVerdict &Verdict) {
            uint8 bWronged = Verdict.bWronged;
            Ar << Verdict.Faction.Index;
            MythicArchive::VisitTag(Ar, Verdict.Crime);
            Ar << bWronged << Verdict.Standing << Verdict.Price;
            Verdict.bWronged = bWronged != 0;
            Verdict.Incident = Event.IncidentId;
            Verdict.Culprit = Event.PerpEntityId;
            Verdict.Subject = Event.VictimEntityId;
            Verdict.Act = Event.EventTag;
            Verdict.Cell = Event.Cell;
            Verdict.Time = Event.WorldTime;
            if (!Verdict.Faction.IsValid() || !Verdict.Crime.IsValid() || !FMath::IsFinite(Verdict.Standing) || Verdict.Price < 0) Ar.SetError();
        });
        if (Ar.IsError() || !Event.IncidentId.IsValid() || !Event.ParentEventId || Event.ParentEventId > Newest
            || Event.ActionCategory >= EMythicActionCategory::COUNT || !Event.EventTag.IsValid()
            || !FMath::IsFinite(Event.WorldTime) || Event.WorldTime < 0.0 || !FMath::IsFinite(Event.Significance)
            || !FMath::IsFinite(Event.HealthLost) || Event.HealthLost < 0.0 || Row.IncidentLocation.ContainsNaN()
            || !FMath::IsFinite(Row.WitnessRadius) || Row.WitnessRadius < 0.f
            || !FMath::IsFinite(Row.StealthPerceptionScale) || Row.StealthPerceptionScale < 0.f
            || Row.Verdicts.IsEmpty() || !Event.PerpEntityId.IsValid()) {
            Ar.SetError();
            return;
        }
        for (float Moral : Event.MoralVector.AxisValues) {
            if (!FMath::IsFinite(Moral)) {
                Ar.SetError();
                return;
            }
        }
    }
}

void SerializeHistory(FArchive &Ar, MythicWorldRecord::FHistory &History, uint32 Newest) {
    SerializeSummaries(Ar, History.Totals, 0, History.Through);
    for (auto &Cursor : History.Cursors) {
        Ar << Cursor.Last;
        if (Ar.IsError() || Cursor.Last > Newest) {
            Ar.SetError();
            return;
        }
        SerializeSummaries(Ar, Cursor.Missed, Cursor.Last, History.Through);
    }
}
}

struct FMythicWorldRecordRestore {
    uint32 Capacity = 0;
    MythicWorldRecord::FHistory History;
    TArray<FMythicWorldEvent> Events;
    TArray<FMythicPendingActionEvent> Claims;
};

void UMythicCausalFabric::Serialize(FArchive &Ar) {
    FCheckpoint Pending;
    if (Ar.IsSaving() && !CaptureCheckpoint(Pending)) {
        Ar.SetError();
        return;
    }
    SerializeCheckpoint(Ar, Pending);
    if (Ar.IsLoading() && !Ar.IsError()) InstallCheckpoint(MoveTemp(Pending));
}

bool UMythicCausalFabric::CaptureCheckpoint(FCheckpoint &Pending) {
    check(IsInGameThread());
    if (!Publication) return false;
    FlushIntake();
    CommitWrites();
    const MythicWorldRecord::FReadView View(Publication->Published);
    Publication->Compact(*View);
    Pending = MakeShared<FMythicWorldRecordRestore>();
    Pending->Capacity = View->Capacity;
    Pending->History = Publication->History;
    // The publication cursor belongs to the live page chain. Only the folded rows cross threads.
    Pending->History.NextPage = nullptr;
    View->CopyRange(View->Newest - View->Count(), View->Count(), Pending->Events);
    if (const auto *Actions = UWorld::GetSubsystem<UMythicActionEventSubsystem>(GetBoundWorld())) {
        const auto *Living = Actions->LivingWorldSubsystem.Get();
        if (Living && Living->GetCausalFabric() == this) {
            // The worker has drained every accepted row. Unpublished attacks have no parent id to preserve.
            for (const auto &Row : Actions->PendingEvents) {
                if (Row.bFullyProcessed || !Row.Claim.GetAct() || Row.DefenseFaction.IsValid() || Row.Verdicts.IsEmpty()) continue;
                auto &Saved = Pending->Claims.Add_GetRef(Row);
                Saved.WorldEvent.ParentEventId = Row.Claim.GetAct();
                Saved.Claim = {};
                Saved.Perpetrator.Reset();
                Saved.Victim.Reset();
            }
        }
    }
    return true;
}

void UMythicCausalFabric::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    if (!Ar.IsSaving() && !Ar.IsLoading()) {
        return;
    }
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsError() || Version != SaveVersion) {
        Ar.SetError();
        return;
    }

    if (Ar.IsSaving()) {
        uint32 Newest = Pending->History.Through + static_cast<uint32>(Pending->Events.Num());
        Ar << Pending->Capacity << Newest;
        SerializeHistory(Ar, Pending->History, Newest);
        if (!Ar.IsError()) SerializeWitnessClaims(Ar, Pending->Claims, Newest);
        for (auto &Event : Pending->Events) {
            if (Ar.IsError()) break;
            SerializeWorldRecordEvent(Ar, Event);
        }
        return;
    }

    uint32 Capacity = 0;
    uint32 Newest = 0;
    Ar << Capacity << Newest;
    if (Ar.IsError() || !Capacity || Capacity - 1 > MAX_uint16) {
        Ar.SetError();
        return;
    }
    MythicWorldRecord::FHistory History;
    History.Through = Newest - FMath::Min(Capacity, Newest);
    SerializeHistory(Ar, History, Newest);
    if (Ar.IsError()) {
        return;
    }
    Pending = MakeShared<FMythicWorldRecordRestore>();
    Pending->Capacity = Capacity;
    SerializeWitnessClaims(Ar, Pending->Claims, Newest);
    if (Ar.IsError()) return;
    Pending->Events.Reserve(Newest - History.Through);
    for (uint32 Row = History.Through; Row < Newest; ++Row) {
        auto &Event = Pending->Events.AddDefaulted_GetRef();
        SerializeWorldRecordEvent(Ar, Event);
        const bool bRetained = Event.Retention == EMythicRecordRetention::Summary || Event.Retention == EMythicRecordRetention::Hot;
        if (Ar.IsError() || !bRetained || Event.ParentEventId > Row || !FMath::IsFinite(Event.WorldTime) || Event.WorldTime < 0.0
            || !FMath::IsFinite(Event.HealthLost) || Event.HealthLost < 0.
            || Event.ActionCategory >= EMythicActionCategory::COUNT || !FMath::IsFinite(Event.Significance)) {
            Ar.SetError();
            return;
        }
    }
    for (const auto &Claim : Pending->Claims) {
        const uint32 Root = Claim.WorldEvent.ParentEventId;
        if (Root <= History.Through) continue;
        const auto &Parent = Pending->Events[Root - History.Through - 1];
        if (Parent.ParentEventId || Parent.IncidentId != Claim.WorldEvent.IncidentId) {
            Ar.SetError();
            return;
        }
    }
    Pending->History = MoveTemp(History);
}

void UMythicCausalFabric::InstallCheckpoint(FCheckpoint &&Pending) {
    if (!Publication) Initialize(static_cast<int32>(Pending->Capacity));
    auto &Restored = Publication->BeginRestore(Pending->Capacity);
    Restored.Newest = Pending->History.Through;
    for (const auto &Event : Pending->Events) Publication->Append(Restored, Event);
    Publication->Restore(Restored, MoveTemp(Pending->History));
    ResetIntake();
    if (auto *Actions = UWorld::GetSubsystem<UMythicActionEventSubsystem>(GetBoundWorld())) {
        const auto *Living = Actions->LivingWorldSubsystem.Get();
        if (Living && Living->GetCausalFabric() == this) {
            for (auto &Row : Pending->Claims) {
                Row.Claim = FMythicWitnessClaim::On(Row.WorldEvent.ParentEventId);
                Row.WorldEvent.ParentEventId = 0;
            }
            Actions->InstallWitnessClaims(MoveTemp(Pending->Claims));
        }
    }
}
