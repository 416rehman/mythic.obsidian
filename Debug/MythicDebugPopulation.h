#pragma once

#include "CoreMinimal.h"
#include "Algo/Reverse.h"
#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "World/LivingWorld/LivingWorldTypes.h"

struct FMassEntityManager;

struct FMythicPopulationSample {
    int32 Records = 0;
    int32 Hydrated = 0;
    int32 Agents = 0;
    int32 NpcPawns = 0;
    int32 Obstacles = 0;
    int32 Moving = 0;
    int32 Resting = 0;
    int32 Queued = 0;
    int32 Pending = 0;
    double DistanceMeters = 0.;

    static bool IsNpcPawn(const AActor& Actor);
    static int32 CountNpcPawns(UWorld& World);
    static FMythicPopulationSample Read(FMassEntityManager& Manager, TMap<FMassEntityHandle, FVector>* Previous = nullptr);
};

#if WITH_GAMEPLAY_DEBUGGER
enum class EMythicPopulationOrder : uint8 { Representative, Forward, Backward };

struct FMythicPopulationPage {
    EMythicPopulationOrder Order = EMythicPopulationOrder::Representative;
    int32 Cursor = INDEX_NONE;
    int32 First = INDEX_NONE;
    int32 Last = INDEX_NONE;
    int32 Before = 0;
    int32 After = 0;

    void Advance(bool bForward) {
        if (Order == EMythicPopulationOrder::Representative) {
            Order = bForward ? EMythicPopulationOrder::Forward : EMythicPopulationOrder::Backward;
            Cursor = bForward ? INDEX_NONE : MAX_int32;
        } else if (bForward ? After == 0 : Before == 0) {
            *this = {};
        } else {
            Order = bForward ? EMythicPopulationOrder::Forward : EMythicPopulationOrder::Backward;
            Cursor = bForward ? Last : First;
        }
    }
};

template<typename Subject>
class TMythicDebugPopulationSample {
    struct FEntry {
        Subject Value;
        double Distance;
        int32 Index;
    };

public:
    TMythicDebugPopulationSample(int32 InLimit, const FMythicPopulationPage& Page = {})
        : Limit(FMath::Max(0, InLimit)), Order(Page.Order), Cursor(Page.Cursor) {}

    void Add(const Subject& Value, double Distance, int32 Index, FGameplayTag Kind, uint8 Tier, bool bAgent) {
        ++Total;
        if (!Limit) return;
        if ((Order == EMythicPopulationOrder::Forward && Index <= Cursor)
            || (Order == EMythicPopulationOrder::Backward && Index >= Cursor)) {
            ++Skipped;
            return;
        }
        FEntry Entry{Value, Distance, Index};
        if (Order == EMythicPopulationOrder::Representative) {
            KeepNearest(ByKindAndTier.FindOrAdd(TPair<FGameplayTag, uint8>(Kind, Tier)), Entry);
            KeepNearest(ByBody[static_cast<int32>(bAgent)], Entry);
        }
        const auto Worse = [this](const FEntry& A, const FEntry& B) { return Earlier(B, A); };
        if (Heap.Num() == Limit) {
            if (!Earlier(Entry, Heap.HeapTop())) return;
            Heap.HeapPopDiscard(Worse, EAllowShrinking::No);
        }
        Heap.HeapPush(MoveTemp(Entry), Worse);
    }

    void Finish(TArray<Subject>& Out, FMythicPopulationPage* Page = nullptr) {
        Heap.Sort([this](const FEntry& A, const FEntry& B) { return Earlier(A, B); });
        if (Order == EMythicPopulationOrder::Representative && Total > Limit) {
            TArray<FEntry> Representatives;
            for (const auto& Slot : ByBody) {
                if (Slot.IsSet()) Representatives.Add(Slot.GetValue());
            }
            for (const auto& Pair : ByKindAndTier) Representatives.Add(Pair.Value.GetValue());
            Representatives.Sort(Nearer);
            TSet<int32> Reserved;
            int32 Count = 0;
            for (const auto& Candidate : Representatives) {
                if (Count == Limit) break;
                bool bSeen = false;
                Reserved.Add(Candidate.Index, &bSeen);
                if (!bSeen) Representatives[Count++] = Candidate;
            }
            Heap.RemoveAll([&](const FEntry& E) { return Reserved.Contains(E.Index); });
            Heap.SetNum(FMath::Min(Heap.Num(), Limit - Count), EAllowShrinking::No);
            Heap.Append(Representatives.GetData(), Count);
            Heap.Sort(Nearer);
        } else if (Order == EMythicPopulationOrder::Backward) {
            Algo::Reverse(Heap);
        }
        Out.Reset(Heap.Num());
        for (const auto& Entry : Heap) Out.Add(Entry.Value);
        if (Page && Order != EMythicPopulationOrder::Representative) {
            Page->First = Heap.IsEmpty() ? Cursor : Heap[0].Index;
            Page->Last = Heap.IsEmpty() ? Cursor : Heap.Last().Index;
            Page->Before = Order == EMythicPopulationOrder::Forward ? Skipped : Total - Skipped - Heap.Num();
            Page->After = Total - Page->Before - Heap.Num();
        }
    }

    int32 NumMatches() const { return Total; }

private:
    static bool Nearer(const FEntry& A, const FEntry& B) {
        return A.Distance != B.Distance ? A.Distance < B.Distance : A.Index < B.Index;
    }
    static void KeepNearest(TOptional<FEntry>& Slot, const FEntry& Candidate) {
        if (!Slot.IsSet() || Nearer(Candidate, Slot.GetValue())) Slot = Candidate;
    }
    bool Earlier(const FEntry& A, const FEntry& B) const {
        if (Order == EMythicPopulationOrder::Representative) return Nearer(A, B);
        return Order == EMythicPopulationOrder::Forward ? A.Index < B.Index : A.Index > B.Index;
    }

    int32 Limit;
    EMythicPopulationOrder Order;
    int32 Cursor;
    int32 Total = 0;
    int32 Skipped = 0;
    TMap<TPair<FGameplayTag, uint8>, TOptional<FEntry>> ByKindAndTier;
    TOptional<FEntry> ByBody[2];
    TArray<FEntry> Heap;
};
#endif
