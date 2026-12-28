#if WITH_DEV_AUTOMATION_TESTS

#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Conversion/MythicCraftingOrder.h"
#include "Itemization/Conversion/MythicStationComponent.h"
#include "Itemization/Conversion/MythicStationInventory.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/MythicTags_Conversion.h"
#include "Itemization/Sockets/MythicSocketComponent.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "World/Clock/MythicClockSubsystem.h"
#if WITH_EDITOR
#include "World/Props/MythicPropCellTransformer.h"
#endif

namespace {
constexpr const TCHAR *TimberPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");
constexpr const TCHAR *MetalPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Metal.Metal");
constexpr const TCHAR *OrePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/MetalOre.MetalOre");
constexpr const TCHAR *AxePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Tools/Tool_IronAxe.Tool_IronAxe");

/** A bench, and what its two test recipes take. */
struct FBench {
    FStorageStudy &Study;
    const UConversionRecipe *Axe = nullptr;
    const UConversionRecipe *Ingot = nullptr;

    FBench(FStorageStudy &InStudy, int32 TraySlots) : Study(InStudy) {
        auto *Settings = NewObject<UMythicStationComponent>();
        Settings->StationTags.AddTag(ITEMIZATION_STATION_CRAFTINGBENCH);
        Settings->StationTags.AddTag(ITEMIZATION_STATION_FORGE);
        Settings->MaxOrders = 2;
        const auto &Recipes = *Study.Game->GetSubsystem<UConversionSubsystem>();
        Axe = Recipes.GetRecipeById(FGameplayTag::RequestGameplayTag(TEXT("Itemization.Recipe.IronAxe")));
        Ingot = Recipes.GetRecipeById(FGameplayTag::RequestGameplayTag(TEXT("Itemization.Recipe.IronIngot")));
        if (!Study.Place(*Settings, TEXT("DA_Identity_Workbench"), TraySlots) || !Study.Test.TestTrue(TEXT("both recipes load"), Axe && Ingot)) {
            Axe = nullptr;
        }
    }

    bool IsReady() const { return Axe != nullptr; }

    UMythicStationInventory *Open(AMythicPlayerController &Player) const {
        return Cast<UMythicStationInventory>(Study.Open(Player));
    }

    static int32 Count(const UMythicInventoryComponent &Inventory, const TCHAR *Path) {
        return Inventory.GetItemCount(FStorageStudy::LoadItem(Path));
    }

    static int32 Count(const AMythicPlayerController &Player, const TCHAR *Path) { return Count(*Player.GetInventoryView()[0], Path); }

    void WalkAway(AMythicPlayerController &Player) const {
        Player.GetPawn()->SetActorLocation(Study.Living->GetSites()->Find(Study.Id)->Pose.GetLocation() + FVector(5000., 0., 0.));
    }

    void WalkBack(AMythicPlayerController &Player) const {
        Player.GetPawn()->SetActorLocation(Study.Living->GetSites()->Find(Study.Id)->Pose.GetLocation() + FVector(100., 0., 0.));
    }
};

void CheckOrders(FStorageStudy &Study) {
    auto &Test = Study.Test;
    const FBench Bench(Study, 4);
    if (!Bench.IsReady()) return;
    auto *First = Study.Join(8);
    auto *Second = Study.Join(8);
    Study.Give(*First, MetalPath, 4);
    Study.Give(*First, TimberPath, 40);
    Study.Give(*First, OrePath, 6);
    auto *Mine = Bench.Open(*First);
    auto *Theirs = Bench.Open(*Second);
    if (!Test.TestTrue(TEXT("each player has a tray of their own"),
        Mine && Theirs && Mine != Theirs && Study.Living->GetStorage()->CountOpen() == 2)) return;

    Test.TestEqual(TEXT("a forge recipe tag cannot turn a bench into a jeweller"),
        UMythicSocketComponent::RecoveryFee(*First), 0);

    const auto Pack = FMythicCraftingOrder::FindStacks(*First);
    Test.TestEqual(TEXT("metal for two axes"), FMythicCraftingOrder::CountAffordable(*Bench.Axe, Pack), 2);
    Test.TestEqual(TEXT("ore for three ingots, with wood to burn"), FMythicCraftingOrder::CountAffordable(*Bench.Ingot, Pack), 3);
    Test.TestTrue(TEXT("an order takes its materials at once"), Mine->Start(*FMythicActionStudy(*First).Act(), Bench.Axe->RecipeId, 1)
        && Bench.Count(*First, MetalPath) == 2 && Bench.Count(*First, TimberPath) == 35);
    Test.TestFalse(TEXT("nobody crafts from another player's pack"), Theirs->Start(*FMythicActionStudy(*Second).Act(), Bench.Axe->RecipeId, 1));
    Test.TestTrue(TEXT("the fuel comes out of the pack too"), Mine->Start(*FMythicActionStudy(*First).Act(), Bench.Ingot->RecipeId, 2)
        && Bench.Count(*First, OrePath) == 2 && Bench.Count(*First, TimberPath) == 31);
    Test.TestTrue(TEXT("one more of the same joins the last order"), Mine->Start(*FMythicActionStudy(*First).Act(), Bench.Ingot->RecipeId, 1)
        && Mine->GetJobs().Num() == 2 && Mine->GetJobs()[1].Left == 3 && Bench.Count(*First, OrePath) == 0);
    Test.TestTrue(TEXT("a full list takes no other order and keeps no materials"), !Mine->Start(*FMythicActionStudy(*First).Act(), Bench.Axe->RecipeId, 1)
        && !Mine->HasRoomFor(Bench.Axe->RecipeId) && Bench.Count(*First, MetalPath) == 2);
    Test.TestFalse(TEXT("more pieces than the pack covers are refused"), Mine->Start(*FMythicActionStudy(*First).Act(), Bench.Ingot->RecipeId, 1));

    Study.Give(*Second, MetalPath, 2);
    Study.Give(*Second, TimberPath, 5);
    Test.TestTrue(TEXT("a second player orders at the same bench"), Theirs->Start(*FMythicActionStudy(*Second).Act(), Bench.Axe->RecipeId, 1));
    Study.Wait(Bench.Axe->Process.Duration);
    Test.TestEqual(TEXT("the first player has their axe"), Bench.Count(*First, AxePath), 1);
    Test.TestEqual(TEXT("the second player waited for nobody"), Bench.Count(*Second, AxePath), 1);
    const int32 Metal = Bench.Count(*First, MetalPath);
    const int32 PerPiece = Bench.Ingot->Products[0].Quantity;
    Study.Wait(Bench.Ingot->Process.Duration);
    Test.TestEqual(TEXT("the next order follows piece by piece"), Bench.Count(*First, MetalPath), Metal + PerPiece);
    Test.TestTrue(TEXT("two pieces are left"), Mine->GetJobs().Num() == 1 && Mine->GetJobs()[0].Left == 2);
    Study.Wait(Bench.Ingot->Process.Duration * 2.);
    Test.TestEqual(TEXT("time that passes at once finishes everything it covers"), Bench.Count(*First, MetalPath), Metal + 3 * PerPiece);
    Test.TestTrue(TEXT("nothing is left at the bench"), Mine->GetJobs().IsEmpty() && Mine->IsEmpty());
}

void CheckReturns(FStorageStudy &Study) {
    auto &Test = Study.Test;
    const FBench Bench(Study, 4);
    if (!Bench.IsReady()) return;
    auto *Player = Study.Join(8);
    auto *Ore = Study.Give(*Player, OrePath, 6);
    if (!Test.TestNotNull(TEXT("ore to smelt"), Ore)) return;
    const FGuid Stack = Ore->GetItemInstanceGuid();
    Study.Give(*Player, TimberPath, 20);
    auto *Station = Bench.Open(*Player);
    if (!Test.TestTrue(TEXT("three ingots are ordered"), Station && Station->Start(*FMythicActionStudy(*Player).Act(), Bench.Ingot->RecipeId, 3))) return;
    const float BurnSeconds = Bench.Ingot->Process.AcceptedFuels[0].BurnSecondsPerUnit;
    Study.Wait(Bench.Ingot->Process.Duration);
    // One second into the second unit of fuel for the piece in hand.
    Study.Wait(BurnSeconds + 1.);
    Station->Cancel(Station->GetJobs()[0].Number);
    const int32 Burned = FMath::CeilToInt32((Bench.Ingot->Process.Duration + BurnSeconds + 1.f) / BurnSeconds);
    Test.TestTrue(TEXT("a cancelled order keeps only what it finished and burned"), Station->GetJobs().IsEmpty()
        && Bench.Count(*Player, MetalPath) == Bench.Ingot->Products[0].Quantity
        && Bench.Count(*Player, OrePath) == 4 && Bench.Count(*Player, TimberPath) == 20 - Burned);
    Test.TestTrue(TEXT("the same stack comes back"), Player->GetInventoryView()[0]->GetAllSlots().ContainsByPredicate([Stack](const auto &Slot) {
        return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == Stack;
    }));

    // A repair hands the player's own item back.
    auto *Recipe = const_cast<UConversionRecipe *>(Bench.Axe);
    FConversionIngredient Worn;
    Worn.ExactItem = FStorageStudy::LoadItem(AxePath);
    FConversionProduct Mended;
    Mended.Mode = EConversionProductMode::Transform;
    Mended.bRepairToFull = true;
    TGuardValue<TArray<FConversionIngredient>> Inputs(Recipe->Inputs, {Worn});
    TGuardValue<TArray<FConversionProduct>> Products(Recipe->Products, {Mended});
    auto *Axe = Study.Give(*Player, AxePath);
    auto *Edge = Axe ? const_cast<UDurabilityFragment *>(Axe->GetFragment<UDurabilityFragment>()) : nullptr;
    if (!Test.TestNotNull(TEXT("an axe that wears"), Edge)) return;
    const FGuid Tool = Axe->GetItemInstanceGuid();
    Edge->ServerApplyWear(Edge->GetMaxDurability() / 2);
    Test.TestTrue(TEXT("the worn axe is taken"), Station->Start(*FMythicActionStudy(*Player).Act(), Recipe->RecipeId, 1) && Bench.Count(*Player, AxePath) == 0);
    Study.Wait(Recipe->Process.Duration);
    const auto *Back = Player->GetInventoryView()[0]->GetAllSlots().FindByPredicate([Tool](const auto &Slot) {
        return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == Tool;
    });
    const auto *Whole = Back ? Back->SlottedItemInstance->GetFragment<UDurabilityFragment>() : nullptr;
    Test.TestTrue(TEXT("the same axe comes back whole"), Whole && Whole->GetCurrentDurability() == Whole->GetMaxDurability());
}

void CheckAbsence(FStorageStudy &Study) {
    auto &Test = Study.Test;
    const FBench Bench(Study, 1);
    if (!Bench.IsReady()) return;
    auto &Storage = *Study.Living->GetStorage();
    auto &Clock = *Study.World->GetSubsystem<UMythicClockSubsystem>();
    const FGuid Character = FGuid::NewGuid();
    auto *Player = Study.Join(8, Character);
    const auto Holder = Player->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId();
    Study.Give(*Player, MetalPath, 8);
    Study.Give(*Player, TimberPath, 20);
    auto *Station = Bench.Open(*Player);
    if (!Test.TestTrue(TEXT("two axes are ordered"), Station && Station->Start(*FMythicActionStudy(*Player).Act(), Bench.Axe->RecipeId, 2))) return;
    const float PieceSeconds = Bench.Axe->Process.Duration;

    Bench.WalkAway(*Player);
    Test.TestTrue(TEXT("walking away closes the window and the work goes on"), !Player->GetOpenContainer() && Storage.CountOpen() == 1);
    Study.Wait(PieceSeconds * 2.);
    const auto *Record = Storage.FindRecord({Study.Id, Holder});
    Test.TestTrue(TEXT("finished goods wait at the bench, saved"), Storage.CountOpen() == 0 && Record && !Record->Contents.IsEmpty()
        && Bench.Count(*Player, AxePath) == 0);
    Bench.WalkBack(*Player);
    Station = Bench.Open(*Player);
    if (!Test.TestTrue(TEXT("a tray with one place holds one axe, and the other waits for room"),
        Station && Bench.Count(*Station, AxePath) == 1 && Station->IsTrayFull())) return;
    int32 Moved = 0;
    Station->TryTransferPlayerItemToAnySlot(Station->LocateItem(0), Player->GetInventoryView()[0], Moved);
    Study.Wait(0.);
    Test.TestTrue(TEXT("room in the tray lets the other one through"), Bench.Count(*Player, AxePath) == 2 && !Station->IsTrayFull());

    // Save in the middle of a piece, let it finish, then return to the save.
    Station->Start(*FMythicActionStudy(*Player).Act(), Bench.Axe->RecipeId, 1);
    Study.Wait(PieceSeconds / 2.);
    const double Saved = Clock.GetWorldTime();
    const int32 Timber = Bench.Count(*Player, TimberPath);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    Study.Wait(PieceSeconds);
    Test.TestEqual(TEXT("the third axe is done"), Bench.Count(*Player, AxePath), 3);
    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    Clock.Restore(Saved);
    Station = Bench.Open(*Player);
    Test.TestTrue(TEXT("a loaded save has the order as it was"), !Reader.IsError() && Station && Station->GetJobs().Num() == 1
        && Station->GetJobs()[0].Left == 1 && Bench.Count(*Player, TimberPath) == Timber);
    Study.Wait(PieceSeconds / 2.);
    Test.TestTrue(TEXT("it finishes on time"), Station && Station->GetJobs().IsEmpty() && Bench.Count(*Player, AxePath) == 4);

    // An order outlasts its player's stay.
    if (!Station || !Test.TestTrue(TEXT("a last order"), Station->Start(*FMythicActionStudy(*Player).Act(), Bench.Axe->RecipeId, 1))) return;
    APawn *Body = Player->GetPawn();
    Player->Destroy();
    if (IsValid(Body)) Body->Destroy();
    Study.Wait(PieceSeconds);
    Test.TestTrue(TEXT("the bench keeps the order of a player who left"), Storage.CountOpen() == 0 && Storage.FindRecord({Study.Id, Holder}));
    Player = Study.Join(8, Character);
    Station = Bench.Open(*Player);
    Test.TestTrue(TEXT("the finished axe is there when they return"), Station && Station->GetJobs().IsEmpty() && Bench.Count(*Station, AxePath) == 1);
    int32 Collected = 0;
    if (Station) Station->TryTransferPlayerItemToAnySlot(Station->LocateItem(0), Player->GetInventoryView()[0], Collected);
    Player->CloseContainer();
    Test.TestTrue(TEXT("an emptied tray leaves nothing behind"), Collected == 1 && !Storage.FindRecord({Study.Id, Holder}));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStationOrderTest, "Mythic.Itemization.Station.Orders",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStationOrderTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckOrders));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStationReturnTest, "Mythic.Itemization.Station.Returns",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStationReturnTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckReturns));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStationAbsenceTest, "Mythic.Itemization.Station.Absence",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStationAbsenceTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckAbsence));
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStationPlacedTest, "Mythic.Itemization.Station.Placed",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicStationPlacedTest::RunTest(const FString &) {
    UClass *BenchClass = LoadClass<AActor>(nullptr, TEXT("/Game/Mythic/Loot/Crafting/BP_CraftingStation.BP_CraftingStation_C"));
    if (!TestNotNull(TEXT("the authored bench"), BenchClass)) return false;
    TArray<FText> Problems;
    UMythicPropCellTransformer::FindProblems(*BenchClass->GetDefaultObject<AActor>(), Problems);
    for (const FText &Problem : Problems) AddError(Problem.ToString());

    FStorageStudy Study(*this);
    if (!Study.Start()) return false;
    const auto *Bench = Study.World->SpawnActor<AActor>(BenchClass);
    const auto *Station = Bench ? Bench->FindComponentByClass<UMythicStationComponent>() : nullptr;
    if (!TestNotNull(TEXT("a placed bench"), Station)) return false;
    TestTrue(TEXT("a line of sight to the prompt clears the bench by a centimeter"),
        Station->MakeSpot(*Bench).Anchor.Z >= Bench->GetComponentsBoundingBox().Max.Z + 1.);
    return true;
}
#endif

#endif
