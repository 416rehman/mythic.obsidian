// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/FrontEnd/MythicTitleScreen.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDirectoryTest, "Mythic.UI.Collections.WorldSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDirectoryTest::RunTest(const FString &) {
    TArray<UObject *> Games;
    TestNull(TEXT("No listed games"), UMythicJourneyVM::Preferred(Games, FString()));
    for (int32 Count : {1, 10, 200, 1000}) {
        while (Games.Num() < Count) {
            auto *Entry = NewObject<UMythicJourneyVM>();
            Entry->Name = FText::FromString(TEXT("Rowan"));
            Entry->Id = FString::FromInt(Games.Num());
            Entry->bAvailable = !Games.IsEmpty();
            Games.Add(Entry);
        }
        auto *Last = CastChecked<UMythicJourneyVM>(Games.Last());
        TestTrue(TEXT("A shared host name does not select another world"),
            UMythicJourneyVM::Preferred(Games, Last->Id) == Last);
        TestTrue(TEXT("When a host leaves, prefer the first available game"),
            UMythicJourneyVM::Preferred(Games, TEXT("gone")) == Games[Count == 1 ? 0 : 1]);
    }
    Games.Swap(0, 999);
    TestTrue(TEXT("Keep a selected world even when it fills"),
        UMythicJourneyVM::Preferred(Games, TEXT("0")) == Games.Last());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCollectionFilterTest, "Mythic.UI.Collections.SearchAndPages",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCollectionFilterTest::RunTest(const FString &) {
    FMythicCollectionChoice Choice(nullptr, NSLOCTEXT("MythicTests", "Item", "Iron axe"));
    Choice.Include(NSLOCTEXT("MythicTests", "Material", "Wood"));
    FMythicCollectionFilter Filter;
    Filter.SetQuery(TEXT("  WooD    IRon  "));
    TestTrue(TEXT("a name and a required material can be found in either order"), Filter.MatchesText(Choice.Search));
    Filter.Group = 0;
    FMythicCollectionGroup Group;
    TestFalse(TEXT("a name match outside the chosen group stays out"), Filter.InGroup(Choice, MakeArrayView(&Group, 1)));
    Filter.SetQuery(FString());
    TestTrue(TEXT("clearing the words stays in the chosen category"), Filter.Words.IsEmpty()
        && Filter.IsActive() && !Filter.InGroup(Choice, MakeArrayView(&Group, 1)));
    Filter.SetQuery(TEXT("iron"));
    Filter.Group = INDEX_NONE;
    TestTrue(TEXT("returning to all groups keeps the same words"), Filter.InGroup(Choice, {}) && Filter.MatchesText(Choice.Search));
    Filter.SetQuery(TEXT("iron axe silver"));
    TestFalse(TEXT("all search words are required"), Filter.MatchesText(Choice.Search));
    Filter.SetQuery(TEXT("   "));
    TestFalse(TEXT("white space is an empty search"), Filter.IsActive());
    for (int32 Count : {0, 1, 10, 30, 100, 200, 500, 1000}) {
        for (int32 Capacity : {1, 7, 15, 24, 48}) {
            int32 Index = Count ? 0 : INDEX_NONE;
            for (int32 Step = 0; Step < FMath::DivideAndRoundUp(Count, Capacity); ++Step) {
                Index = Filter.PageTarget(Index, Count, Capacity, 1);
            }
            TestEqual(TEXT("a partial last page remains reachable"), Index, Count - 1);
            TestEqual(TEXT("paging past the end stays on that choice"), Filter.PageTarget(Index, Count, Capacity, 1), Index);
            TestEqual(TEXT("no negative index at the start"), Filter.PageTarget(0, Count, Capacity, -1), Count ? 0 : INDEX_NONE);
        }
    }
    return true;
}

#if WITH_EDITOR
#include "Engine/GameInstance.h"
#include "Mythic.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Components/ListView.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Settings/MythicPersistenceSettings.h"
#include "Misc/CommandLine.h"
#include "Player/MythicPlayerController.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "UI/Menu/MythicAbilityPickerWidget.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/Widgets/MythicStationMenuWidget.h"
#include "UObject/UObjectIterator.h"

// Repeat real choices to stress the view without inventing new definitions or unlocks.
struct FMythicCollectionStudy {
    template <typename T>
    static T *Active(const UWorld &World) {
        for (TObjectIterator<T> It; It; ++It) {
            if (It->GetWorld() == &World && It->IsActivated()) return *It;
        }
        return nullptr;
    }

    static void Directory(UMythicTitleScreen &Title, int32 Count) {
        // The rows have no session or friend handles. Never mix them with real search results.
        if (Title.Page != EMythicJourneyPage::Join || Title.IsCodePage() || Title.bWaiting || Title.bSearching
            || Title.TurningTo || Title.ActiveListing || Title.CanUseOnlinePlay() || Count > 1000) return;
        const auto HasHandle = [](const UObject *Object) {
            const auto *Row = Cast<UMythicJourneyVM>(Object);
            return Row && (Row->Result || Row->FriendId);
        };
        if (Title.BrowseResults.ContainsByPredicate(HasHandle)
            || Title.Records->GetListItems().ContainsByPredicate(HasHandle)) return;
        TGuardValue<bool> Changing(Title.bChangingPage, true);
        UMythicUIManagerSubsystem::CancelTransition(Title.FindGame);
        Title.FindGame->Reset();
        Title.FindGame->SetVisibility(ESlateVisibility::Collapsed);
        Title.BrowseResults.Reset();
        Title.Records->ClearSelection();
        Title.Records->ClearListItems();
        for (int32 Index = 0; Index < Count; ++Index) {
            const FString Id = FString::FromInt(Index);
            // Duplicate host names, one full world and a unique match at the far end.
            const FString Name = Index == Count - 1 ? FString(TEXT("Goldenleaf")) : Index < 2
                ? FString(TEXT("Rowan")) : FString::Printf(TEXT("Briar %d"), Index + 1);
            const bool bFull = Index == 0 && Count > 1;
            auto *Row = Title.Add(EMythicJourneyRecord::World, Id, FText::FromString(Name),
                FText::FromString(bFull ? TEXT("Full") : TEXT("2 / 4 playing")));
            Row->bAvailable = !bFull;
        }
        Title.bSearching = true;
        Title.SearchFinished(true, FText());
        UE_LOG(Myth, Display, TEXT("Offline Join study with %d rows, %d indexed."), Count, Title.BrowseResults.Num());
    }

    static void Abilities(UMythicAbilityPickerWidget &Picker, int32 Count) {
        auto &List = Picker.Library;
        const int32 Original = List.Num();
        if (!Original) return;
        if (auto *Skills = Picker.FindSkills()) {
            for (const auto &Item : List) Skills->LearnSkill(Item->Definition, false);
        }
        while (List.Num() < Count) {
            auto *Item = NewObject<UMythicAbilityListItem>(&Picker);
            Item->Index = List.Num();
            Item->Picker = &Picker;
            Item->Definition = List[List.Num() % Original]->Definition;
            List.Add(Item);
        }
        Picker.Refresh();
    }

    static void Runes(UMythicRunePickerWidget &Picker, int32 Count) {
        auto &List = Picker.Library;
        const int32 Original = List.Num();
        if (!Original) return;
        List.Reserve(Count);
        while (List.Num() < Count) {
            UMythicRuneDefinition *Rune = List[List.Num() % Original];
            List.Add(Rune);
        }
        Picker.PrepareCells();
        Picker.SelectSocket(Picker.SelectedSlot);
    }

    static void Recipes(UMythicStationMenuWidget &Menu, int32 Count) {
        auto &List = Menu.Recipes;
        const int32 Original = List.Num();
        if (!Original) return;
        while (List.Num() < Count) {
            const auto &Source = *List[List.Num() % Original];
            auto *Line = NewObject<UMythicStationLine>(&Menu);
            Line->Recipe = Source.Recipe;
            Line->Row = Source.Row;
            Line->Row.Slot = List.Num();
            List.Add(Line);
        }
        Menu.Refresh();
    }

    static void Orders(UMythicStationMenuWidget &Menu, AMythicPlayerController &Player, int32 Count) {
        const auto &Station = Menu.GetStation();
        const auto &List = Menu.Recipes;
        if (List.IsEmpty() || Count > Station.GetMaxOrders()) return;
        // Ready recipes of one kind can occupy a whole run in the sorted catalogue.
        while (Station.GetJobs().Num() < Count) {
            const auto Jobs = Station.GetJobs();
            const auto *Choice = List.FindByPredicate([Jobs](const auto &Line) {
                return Line->Affordable && Line->Recipe->Process.Duration > 0
                    && (Jobs.IsEmpty() || Jobs.Last().Recipe != Line->Recipe->RecipeId);
            });
            if (!Choice) break;
            const int32 Before = Jobs.Num();
            Player.ServerStartCrafting((*Choice)->Recipe->RecipeId, 1);
            if (Station.GetJobs().Num() == Before) break;
        }
        Menu.Refresh();
    }

    static void Stock(UMythicVendorInventory &Shop, int32 Count) {
        auto *Factory = Shop.GetWorld()->GetGameInstance()->GetSubsystem<UMythicItemFactorySubsystem>();
        if (!Factory) return;
        TArray<FMythicInventorySlotEntry> Offers;
        for (const auto &Slot : Shop.GetAllSlots()) {
            if (Slot.SlottedItemInstance && Slot.SlotDefinition) Offers.Add(Slot);
        }
        if (!Offers.IsEmpty() && Count > Shop.GetNumSlots() && Count <= UMythicPersistenceSettings::Get().MaxInventorySlots) {
            Shop.AddSlot(Shop.GetAllSlots().Last().SlotDefinition, Count - Shop.GetNumSlots());
        }
        if (Offers.IsEmpty() || Count > Shop.GetNumSlots()) {
            UE_LOG(Myth, Warning, TEXT("Cannot prepare %d offers from %d live stock slots."), Count, Shop.GetNumSlots());
            return;
        }
        int32 Next = Offers.Num();
        for (int32 Slot = 0; Slot < Shop.GetNumSlots() && Next < Count; ++Slot) {
            if (Shop.GetItem(Slot)) continue;
            const auto &Offer = Offers[Next % Offers.Num()];
            FMythicCreateItemRequest Request;
            Request.OwningActor = Shop.GetOwner();
            Request.ItemDefinition = Offer.SlottedItemInstance->GetItemDefinition();
            Request.Quantity = Offer.SlottedItemInstance->GetStacks();
            Request.ItemLevel = Offer.SlottedItemInstance->GetItemLevel();
            const auto Result = Factory->CreateItemReady(Request);
            if (!Result.IsSuccess() || !Shop.ReceiveItem(Result.Item, Slot)) break;
            ++Next;
        }
        UE_LOG(Myth, Display, TEXT("Prepared %d of %d requested offers."), Next, Count);
    }

    static void Run(const TArray<FString> &Args, UWorld *World) {
        FString Profile;
        if (!World || World->WorldType != EWorldType::PIE
            || !FParse::Value(FCommandLine::Get(), TEXT("UserDir="), Profile) || Profile.IsEmpty() || Args.Num() != 2) return;
        int32 Count = 0;
        if (!LexTryParseString(Count, *Args[1]) || Count < 0) return;
        if (Args[0] == TEXT("Join")) {
            if (auto *Title = Active<UMythicTitleScreen>(*World)) Directory(*Title, Count);
            return;
        }
        if (!Count || World->GetNetMode() != NM_Standalone) return;
        auto *Player = Cast<AMythicPlayerController>(World->GetFirstPlayerController());
        if (!Player) return;
        if (auto *Picker = Active<UMythicAbilityPickerWidget>(*World); Picker && Args[0] == TEXT("Abilities")) Abilities(*Picker, Count);
        if (auto *Picker = Active<UMythicRunePickerWidget>(*World); Picker && Args[0] == TEXT("Runes")) Runes(*Picker, Count);
        if (auto *Bench = Active<UMythicStationMenuWidget>(*World)) {
            if (Args[0] == TEXT("Recipes")) Recipes(*Bench, Count);
            if (Args[0] == TEXT("Orders")) Orders(*Bench, *Player, Count);
        }
        if (auto *Shop = Cast<UMythicVendorInventory>(Player->GetOpenContainer()); Shop && Args[0] == TEXT("Stock")) Stock(*Shop, Count);
    }
};

static FAutoConsoleCommandWithWorldAndArgs GMythicCollectionStudy(
    TEXT("Mythic.Test.Collection"),
    TEXT("In isolated PIE, populate offline Join. In standalone PIE, extend Abilities, Runes, Recipes, Stock or Orders. Orders spend materials."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FMythicCollectionStudy::Run), ECVF_Cheat);

#endif
#endif
