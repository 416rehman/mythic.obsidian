
#include "MythicContainerStock.h"

namespace MythicContainerStock {
    void RollStock(TConstArrayView<FStockEntry> Entries, float TableDropChance, int32 MaxItems,
                   float DefaultChance, FRandomStream &Stream, TArray<FStockRoll> &OutRolls) {
        OutRolls.Reset();

        if (Entries.IsEmpty() || MaxItems <= 0 || Stream.FRand() >= TableDropChance) return;

        TArray<int32, TInlineAllocator<16>> Winners;
        Winners.Reserve(Entries.Num());
        int32 Staples = 0;
        for (int32 i = 0; i < Entries.Num(); ++i) {
            const float Override = Entries[i].OverrideDropChance;
            const float Chance = Override > 0.f ? Override : DefaultChance;
            if (Stream.FRand() >= Chance) continue;
            Winners.Add(i);
            // A guaranteed offer must survive the random selection of the remaining goods.
            if (Override >= 1.f) Winners.Swap(Staples++, Winners.Num() - 1);
        }
        if (Winners.IsEmpty()) return;

        const int32 Limit = FMath::Min(MaxItems, Winners.Num());
        const int32 Count = Staples < Limit ? Stream.RandRange(FMath::Max(1, Staples), Limit) : Limit;
        OutRolls.Reserve(Count);
        for (int32 Picked = 0; Picked < Count; ++Picked) {
            if (Picked >= Staples) Winners.Swap(Picked, Stream.RandRange(Picked, Winners.Num() - 1));

            const FStockEntry &Entry = Entries[Winners[Picked]];

            FStockRoll Roll;
            Roll.EntryIndex = Winners[Picked];
            Roll.Quantity = 1;
            if (Entry.bStackable) {
                const int32 Min = FMath::Max(1, FMath::Min(Entry.StackMin, Entry.StackMax));
                const int32 Max = FMath::Max(Min, FMath::Max(Entry.StackMin, Entry.StackMax));
                Roll.Quantity = Stream.RandRange(Min, Max);
            }
            OutRolls.Add(Roll);
        }
    }
}
