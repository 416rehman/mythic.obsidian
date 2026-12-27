
#include "MythicContainerStock.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Mythic.h"
#include "Rewards/LootReward.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicContainerStock)

double FMythicStockRules::GetNextDelivery(double Now, double Due, bool bEmpty) const {
    if (bOnlyWhenEmpty && !bEmpty) return 0.;
    if (Due > 0.) return Due;
    return Tables.IsEmpty() || RestockSeconds <= 0.f ? 0. : Now + RestockSeconds;
}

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

    void RollTable(const UMythicLootTable &Table, float DefaultChance, FRandomStream &Stream, TArray<FStockRoll> &OutRolls) {
        TArray<FStockEntry> Entries;
        Entries.Reserve(Table.Entries.Num());
        for (const FLootTableEntry &Row : Table.Entries) {
            Entries.Add({Row.OverrideDropChance, Row.StackRange.Min, Row.StackRange.Max, Row.Item && Row.Item->StackSizeMax > 1});
        }
        RollStock(Entries, Table.DropChance, Table.MaxItems, DefaultChance, Stream, OutRolls);
    }

    int32 Fill(UMythicInventoryComponent &Container, const FMythicStockRules &Rules, uint32 Place, double WorldTime,
        TFunctionRef<int32(const UItemDefinition &)> CountLeft) {
        const AActor *Host = Container.GetOwner();
        auto *Loot = Host && Host->HasAuthority() ? Container.GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>() : nullptr;
        if (!Loot) return 0;

        FRandomStream Stream(HashCombine(Place, GetTypeHash(WorldTime)));
        int32 Added = 0;
        TArray<FStockRoll> Rolls;
        for (const UMythicLootTable *Table : Rules.Tables) {
            if (!Table) continue;
            RollTable(*Table, Rules.DefaultRowChance, Stream, Rolls);

            for (const FStockRoll &Roll : Rolls) {
                UItemDefinition *Definition = Table->Entries[Roll.EntryIndex].Item;
                if (!Definition) continue;
                if (!Container.CanAcceptItemType(Definition->ItemType)) {
                    UE_LOG(Myth, Warning, TEXT("%s cannot stock item type %s"), *GetNameSafe(Host), *Definition->ItemType.ToString());
                    continue;
                }
                const int32 Wanted = Rules.bOnlyWhenEmpty ? Roll.Quantity : Roll.Quantity - Container.GetItemCount(Definition);
                const int32 Missing = FMath::Min(Wanted, CountLeft(*Definition));
                if (Missing <= 0) continue;
                UMythicItemInstance *Item = Loot->Create(Definition, Missing, nullptr, FMath::Max(1, Rules.ItemLevel));
                if (!Item) continue;
                const int32 Quantity = Item->GetStacks();
                const int32 Inserted = Container.AddToAnySlot(Item);
                if (Inserted > 0) {
                    Container.NotifyOwnerItemAcquired(Definition, Inserted);
                    ++Added;
                }
                if (Inserted < Quantity) {
                    Item->Destroy();
                    UE_LOG(Myth, Warning, TEXT("%s has no room for %s. Give it more slots or lower Max Items in %s."),
                        *GetNameSafe(Host), *Definition->GetName(), *Table->GetName());
                    return Added;
                }
            }
        }
        return Added;
    }
}
