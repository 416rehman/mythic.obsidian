#include "Itemization/Conversion/MythicCraftingOrder.h"

#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Player/MythicPlayerController.h"

FMythicCraftingOrder::FMythicCraftingOrder(const UConversionRecipe &Recipe, TConstArrayView<UMythicItemInstance *> Pack, int32 Pieces) {
    TArray<int32, TInlineAllocator<32>> Free;
    for (const UMythicItemInstance *Item : Pack) Free.Add(Item->GetStacks());

    const auto Claim = [&](const FConversionIngredient &What, int64 Need, int32 Index, bool bMend) {
        FNeed Row{&What, Need, 0};
        for (int32 Stack = 0; Stack < Pack.Num(); ++Stack) {
            UMythicItemInstance *Item = Pack[Stack];
            if (!Free[Stack] || !What.MatchesInstance(Item) || (bMend && !Item->GetFragment<UDurabilityFragment>())) continue;
            const int32 Used = static_cast<int32>(FMath::Min<int64>(Free[Stack], FMath::Max<int64>(Need - Row.Have, 0)));
            Row.Have += Free[Stack];
            Free[Stack] -= Used;
            if (Used && (What.bConsumed || Index == Fuel)) Takes.Add({Item, Used, Index});
        }
        return Row;
    };

    TArray<int32, TInlineAllocator<4>> Mended;
    const auto Transformed = Recipe.FindTransformedInputs();
    for (int32 Index = 0; Index < Transformed.Num(); ++Index) {
        if (Recipe.Products[Index].bRepairToFull) Mended.Add(Transformed[Index]);
    }
    Needs.SetNum(Recipe.Inputs.Num());
    // A tool must be left over once the materials are taken.
    for (const bool bConsumed : {true, false}) {
        for (int32 Index = 0; Index < Recipe.Inputs.Num(); ++Index) {
            const FConversionIngredient &What = Recipe.Inputs[Index];
            if (What.bConsumed != bConsumed) continue;
            const int64 Need = static_cast<int64>(What.RequiredAmount) * (bConsumed ? Pieces : 1);
            Needs[Index] = Claim(What, Need, Index, Mended.Contains(Index));
        }
    }
    if (!Recipe.Process.bRequiresFuel || Recipe.Process.AcceptedFuels.IsEmpty()) return;

    const double Seconds = static_cast<double>(Recipe.Process.Duration) * Pieces;
    const auto *Chosen = Recipe.Process.AcceptedFuels.FindByPredicate([&](const FFuelDefinition &Candidate) {
        int64 Have = 0;
        for (int32 Stack = 0; Stack < Pack.Num(); ++Stack) {
            if (Candidate.FuelMatch.MatchesInstance(Pack[Stack])) Have += Free[Stack];
        }
        return Have >= CountBurned(Seconds, Candidate.BurnSecondsPerUnit);
    });
    if (!Chosen) Chosen = &Recipe.Process.AcceptedFuels[0];
    BurnSeconds = Chosen->BurnSecondsPerUnit;
    Needs.Add(Claim(Chosen->FuelMatch, CountBurned(Seconds, BurnSeconds), Fuel, false));
}

bool FMythicCraftingOrder::IsCovered() const {
    return !Needs.ContainsByPredicate([](const FNeed &Row) { return Row.Have < Row.Need; });
}

TArray<UMythicItemInstance *> FMythicCraftingOrder::FindStacks(const AMythicPlayerController &Player) {
    TArray<UMythicItemInstance *> Stacks;
    for (const UMythicInventoryComponent *Bag : Player.GetInventoryView()) {
        if (!Bag) continue;
        for (const FMythicInventorySlotEntry &Slot : Bag->GetAllSlots()) {
            UMythicItemInstance *Item = Slot.SlottedItemInstance;
            if (Item && !Slot.IsGearSlot() && Slot.bCanPlayerTake) Stacks.Add(Item);
        }
    }
    return Stacks;
}

int32 FMythicCraftingOrder::CountAffordable(const UConversionRecipe &Recipe, TConstArrayView<UMythicItemInstance *> Pack) {
    if (!FMythicCraftingOrder(Recipe, Pack, 1).IsCovered()) return 0;
    int32 Covered = 1;
    int32 Most = 1;
    if (Recipe.Inputs.ContainsByPredicate([](const FConversionIngredient &Input) { return Input.bConsumed; })) {
        // Every piece takes at least one unit.
        int64 Units = 0;
        for (const UMythicItemInstance *Item : Pack) Units += Item->GetStacks();
        Most = static_cast<int32>(FMath::Min<int64>(Units, MAX_int32));
    }
    while (Covered < Most) {
        const int32 Tried = Most - (Most - Covered) / 2;
        if (FMythicCraftingOrder(Recipe, Pack, Tried).IsCovered()) {
            Covered = Tried;
        } else {
            Most = Tried - 1;
        }
    }
    return Covered;
}

int64 FMythicCraftingOrder::CountBurned(double Seconds, float BurnSeconds) {
    return BurnSeconds > 0.f ? FMath::CeilToInt64(Seconds / BurnSeconds) : 0;
}
