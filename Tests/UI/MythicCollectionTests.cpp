// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/FrontEnd/MythicTitleScreen.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDirectoryTest, "Mythic.UI.Collections.WorldSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDirectoryTest::RunTest(const FString &) {
    TArray<UObject *> Games;
    TestNull(TEXT("No listed games"), UMythicJourneyVM::Preferred(Games, FString()));
    for (int32 Count : {1, 10, 200, 1000, 5000}) {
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
    Games.Swap(0, Games.Num() - 1);
    TestTrue(TEXT("Keep a selected world even when it fills"),
        UMythicJourneyVM::Preferred(Games, TEXT("0")) == Games.Last());
    auto *Nearest = CastChecked<UMythicJourneyVM>(Games[0]);
    auto *Largest = CastChecked<UMythicJourneyVM>(Games[1]);
    Largest->Places = 3;
    Largest->Latency = 98;
    Nearest->Places = 1;
    Nearest->Latency = 12;
    Largest->Name = FText::FromString(TEXT("Ash"));
    UMythicJourneyVM::SortGames(Games, EMythicGameOrder::Connection);
    TestTrue(TEXT("known connections in latency order before other hosts"), Games[0] == Nearest && Games[1] == Largest);
    UMythicJourneyVM::SortGames(Games, EMythicGameOrder::Places);
    TestTrue(TEXT("free places high to low"), Games[0] == Largest && Games[1] == Nearest);
    UMythicJourneyVM::SortGames(Games, EMythicGameOrder::Name);
    TestTrue(TEXT("alphabetical order preserves a distant target"), Games[0] == Largest &&
        UMythicJourneyVM::Preferred(Games, Nearest->Id) == Nearest);

    const TArray<UObject *> Expected = Games;
    UMythicJourneyVM::DistinguishHosts(Games);
    Games.Swap(1, 10);
    UMythicJourneyVM::SortGames(Games, EMythicGameOrder::Name);
    TestTrue(TEXT("Duplicate names keep their assigned number order across a refresh"), Games == Expected);
    const auto *Earlier = CastChecked<UMythicJourneyVM>(Games[1]);
    const auto *Later = CastChecked<UMythicJourneyVM>(Games[10]);
    TestTrue(TEXT("Equal host names still follow session order"), Earlier->Id < Later->Id
        && !Earlier->Name.EqualTo(Later->Name) && Earlier->SharedHostName.EqualTo(Later->SharedHostName));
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
    TestTrue(TEXT("a lone item needs no filter"), Filter.CanHideShelfControls(1, 0, false, false));
    TestTrue(TEXT("a single row fits the current width"), Filter.CanHideShelfControls(4, 4, false, false));
    TestFalse(TEXT("a narrow window can require more rows"), Filter.CanHideShelfControls(4, 3, false, false));
    TestFalse(TEXT("distinct groups remain available"), Filter.CanHideShelfControls(4, 4, true, false));
    TestFalse(TEXT("the last sale cannot remove the focused control"), Filter.CanHideShelfControls(0, 4, false, true));
    Filter.SetQuery(TEXT("wood"));
    TestFalse(TEXT("a single matching item keeps the clear action"), Filter.CanHideShelfControls(1, 4, false, false));
    Filter.SetQuery(FString());
    TestEqual(TEXT("the first down after a drag uses the first visible game"), Filter.PageEdge(3241, 5000, 10, 1), 3241);
    TestEqual(TEXT("the first up uses the last visible game"), Filter.PageEdge(3241, 5000, 10, -1), 3250);
    TestEqual(TEXT("an overscroll cannot select past the end"), Filter.PageEdge(5000, 5000, 10, -1), 4999);
    TestEqual(TEXT("empty lists have no edge"), Filter.PageEdge(0, 0, 10, 1), INDEX_NONE);
    TestEqual(TEXT("a partially filled last row keeps its leading tile"), Filter.PageEdge(3, 7, 6, 1), 3);
    TestEqual(TEXT("a short list stays in bounds"), Filter.PageEdge(5, 3, 10, -1), 2);
    const auto PocketStep = [](int32 From, EUINavigation Direction) {
        return UMythicBackpackWidget::NextOccupied(From, 11, 4, Direction, [](int32 Index) {
            return Index == 0 || Index == 2 || Index == 8 || Index == 9;
        });
    };
    TestEqual(TEXT("skip a gap on the way to stock"), PocketStep(0, EUINavigation::Right), 2);
    TestEqual(TEXT("return across the same gap"), PocketStep(2, EUINavigation::Left), 0);
    TestEqual(TEXT("another row does not block the way to stock"), PocketStep(2, EUINavigation::Right), INDEX_NONE);
    TestEqual(TEXT("skip a vacant row into the nearest occupied pocket"), PocketStep(2, EUINavigation::Down), 9);
    TestEqual(TEXT("stay in the same column on return"), PocketStep(8, EUINavigation::Up), 0);
    TestEqual(TEXT("the short final row leads down to the belt"), PocketStep(8, EUINavigation::Down), INDEX_NONE);
    const FMythicCollectionPage Middle(3241, 10, 5000, 5000);
    TestTrue(TEXT("the first and last visible games are one based"), Middle.First == 3242 && Middle.Last == 3251);
    const FMythicCollectionPage Filtered(99, 9, 105, 5000);
    TestTrue(TEXT("the final partial row counts matches and keeps the whole catalogue"),
        Filtered.First == 100 && Filtered.Last == 105 && Filtered.Matches == 105 && Filtered.Total == 5000);
    TestTrue(TEXT("both visible ends belong to this page"), Middle.HasIndex(3241) && Middle.HasIndex(3250)
        && !Middle.HasIndex(3240) && !Middle.HasIndex(3251));
    TestTrue(TEXT("the last partial page ends at the last match"), Filtered.HasIndex(104) && !Filtered.HasIndex(105));
    TestTrue(TEXT("the first game in a short reply stays visible after a long search"),
        FMythicCollectionPage(0, 1, 1, 1).HasIndex(0));
    const FMythicCollectionPage Small(0, 10, 2, 5000);
    TestTrue(TEXT("a short search has no offscreen matches"), Small.HasIndex(0) && Small.HasIndex(1) && !Small.HasIndex(INDEX_NONE));
    TestTrue(TEXT("while paging, use the search size as the denominator"),
        Filtered.Caption().EqualTo(FMythicCollectionPage(99, 9, 105, 105).Caption()));
    TestEqual(TEXT("no pages for a single screen"), FMythicCollectionPage(0, 10, 10, 10).First, 0);
    TestEqual(TEXT("an empty search has no position"), FMythicCollectionPage(0, 10, 0, 5000).First, 0);
    for (int32 Count : {0, 1, 10, 30, 100, 200, 500, 1000, 5000}) {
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
#include "CommonSessionSubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "UI/Menu/MythicAbilityPickerWidget.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/Widgets/MythicStationMenuWidget.h"
#include "UObject/UObjectIterator.h"

// Repeat real choices to stress the view without inventing new definitions or unlocks.
struct FMythicCollectionStudy {
    static constexpr const TCHAR *Given[] = {TEXT("Thora"), TEXT("Rúna"), TEXT("Fen"), TEXT("Briar"), TEXT("Willow"),
        TEXT("Bran"), TEXT("Idris"), TEXT("Tamsin"), TEXT("Nessa"), TEXT("Éira"), TEXT("Vera"), TEXT("Oren")};
    static constexpr const TCHAR *Family[] = {TEXT("Hollow"), TEXT("Snow"), TEXT("Reed"), TEXT("Sage"), TEXT("Dale"),
        TEXT("Grey"), TEXT("Thorn"), TEXT("Brook"), TEXT("Stone"), TEXT("Gale"), TEXT("Wood")};

    template <typename T>
    static T *Active(const UWorld &World) {
        for (TObjectIterator<T> It; It; ++It) {
            if (It->GetWorld() == &World && It->IsActivated()) return *It;
        }
        return nullptr;
    }

    static FString StudyName(int32 Index, int32 Count) {
        if (Index == Count - 1) return TEXT("Goldenleaf");
        if (Index < 2) return TEXT("Rowan");
        if (Index == 2) return TEXT("Old Keep beyond the White Mountains of the East");
        if (Index == 3) return TEXT("Old Keep beyond the White Mountains of the West");
        return FString::Printf(TEXT("%s %s"), Given[Index % UE_ARRAY_COUNT(Given)], Family[Index % UE_ARRAY_COUNT(Family)]);
    }

    static void Directory(UMythicTitleScreen &Title, int32 Count, const FString &Reply) {
        // The rows have no session or friend handles. Never mix them with real search results.
        if (Title.Page != EMythicJourneyPage::Join || Title.IsCodePage() || Title.bWaiting || Title.bSearching
            || Title.TurningTo || Title.ActiveListing || (Title.CanUseOnlinePlay() && !Title.OnLocalNetwork())
            || Count > 5000) return;
        const auto HasHandle = [](const UObject *Object) {
            const auto *Row = Cast<UMythicJourneyVM>(Object);
            return Row && (Row->Result || Row->FriendId);
        };
        if (Title.BrowseResults.ContainsByPredicate(HasHandle)
            || Title.GameList->GetListItems().ContainsByPredicate(HasHandle)) return;
        TGuardValue<bool> Changing(Title.bChangingPage, true);
        UMythicUIManagerSubsystem::CancelTransition(Title.DirectoryTools);
        Title.DirectoryTools->SetVisibility(ESlateVisibility::Collapsed);
        Title.LastQuery.Reset();
        Title.ListingNote = FText();
        Title.FindGame->Reset();
        Title.FindGame->SetVisibility(ESlateVisibility::Collapsed);
        Title.BrowseResults.Reset();
        Title.GameList->ClearSelection();
        Title.GameList->ClearListItems();
        for (int32 Index = 0; Index < Count; ++Index) {
            const FString Id = FString::FromInt(Index);
            const FString Name = StudyName(Index, Count);
            const int32 Capacity = 4;
            const int32 Places = Count > 1 && Index % 13 == 0 ? 0 : 1 + Index % (Capacity - 1);
            auto *Row = Title.Add(EMythicJourneyRecord::World, Id, FText::FromString(Name),
                Places ? FText() : NSLOCTEXT("MythicTitle", "Full", "Full"));
            Row->Capacity = Capacity;
            Row->Players = Capacity - Places;
            Row->Places = Places;
            Row->Latency = Index % 7 ? 18 + Index * 31 % 166 : INDEX_NONE;
            Row->bAvailable = Places > 0;
        }
        Title.bSearching = true;
        auto *Search = NewObject<UCommonSession_SearchSessionRequest>();
        Search->bIncomplete = Reply == TEXT("Partial");
        Title.SearchFinished(Reply != TEXT("Failure"), FText(), Search);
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
        if (!World || !FParse::Value(FCommandLine::Get(), TEXT("UserDir="), Profile) || Profile.IsEmpty() || Args.Num() < 2) return;
        if (Args.Num() > 2 && (Args.Num() != 3 || Args[0] != TEXT("Join")
            || (Args[2] != TEXT("Partial") && Args[2] != TEXT("Failure")))) return;
        int32 Count = 0;
        if (!LexTryParseString(Count, *Args[1]) || Count < 0) return;
        if (World->WorldType != EWorldType::PIE && !(World->WorldType == EWorldType::Game
            && Args[0] == TEXT("Join") && World->GetNetMode() == NM_Standalone
            && FParse::Param(FCommandLine::Get(), TEXT("MythicDirectoryStudy")))) return;
        if (Args[0] == TEXT("Join")) {
            const FString Reply = Args.Num() > 2 ? Args[2] : FString();
            if (auto *Title = Active<UMythicTitleScreen>(*World)) Directory(*Title, Reply == TEXT("Failure") ? 0 : Count, Reply);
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
    TEXT("In isolated PIE or a standalone -MythicDirectoryStudy, populate an empty local directory with Join N [Partial|Failure]. In standalone PIE, extend Abilities, Runes, Recipes, Stock or Orders. Orders spend materials."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FMythicCollectionStudy::Run), ECVF_Cheat);

#endif
#endif
