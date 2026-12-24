#if WITH_DEV_AUTOMATION_TESTS

#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Vendor/MythicVendorComponent.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/Vendor/MythicWorldVendors.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntitySubsystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"

namespace {
constexpr float HalfLifeSeconds = 100.f;
constexpr int32 BuybackCapacity = 2;

/** Sends the keeper to work or home, as the schedule does. */
void SetWorking(FStorageStudy &Study, bool bWorking) {
    const auto Keeper = Study.Living->GetVendors()->GetKeeper(Study.Id);
    auto *Posts = Study.Living->GetDesignerSpawnerRegistry();
    auto &Manager = Study.World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Posts->FindEntity(Keeper)).Phase =
        bWorking ? EMythicSchedulePhase::Work : EMythicSchedulePhase::Rest;
    Posts->NotifyDuty(Keeper);
}

/** Puts down a stall with a merchant at work. */
UMythicVendorComponent *PlaceStall(FStorageStudy &Study) {
    auto *Stall = NewObject<UMythicVendorComponent>();
    Stall->KeeperAssignment = FGameplayTag::RequestGameplayTag(TEXT("Npc.Trait.Assignment.Merchant"));
    Stall->Terms.CurrencyItemDefinition = FStorageStudy::LoadItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Currency/Gold.Gold"));
    Stall->Terms.SellPressurePerUnit = 0.1f;
    Stall->Terms.SellPressureHalfLifeSeconds = HalfLifeSeconds;
    Stall->Terms.BuybackCapacity = BuybackCapacity;
    Stall->Stock.RestockSeconds = 600.f;
    Stall->Stock.bOnlyWhenEmpty = false;
    if (!Study.Place(*Stall, TEXT("DA_Identity_MarketStall"), 40)
        || !Study.Test.TestTrue(TEXT("a merchant keeps the stall"), Study.Living->GetVendors()->GetKeeper(Study.Id).IsValid())) return nullptr;
    SetWorking(Study, true);
    return Stall;
}

UMythicItemInstance *Give(FStorageStudy &Study, AMythicPlayerController &Player, const TCHAR *Path, int32 Quantity) {
    auto *Bag = Player.GetInventoryView()[0];
    FMythicCreateItemRequest Request;
    Request.ItemDefinition = FStorageStudy::LoadItem(Path);
    Request.OwningActor = Bag->GetOwner();
    Request.Quantity = Quantity;
    const auto Created = Study.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
    auto *Item = Created.IsSuccess() ? Created.Item.Get() : nullptr;
    return Item && Bag->AddToAnySlot(Item) > 0 ? Item : nullptr;
}

void CheckStall(FStorageStudy &Study) {
    auto &Test = Study.Test;
    if (!PlaceStall(Study)) return;
    auto &Storage = *Study.Living->GetStorage();
    auto &Vendors = *Study.Living->GetVendors();
    auto &Clock = *Study.World->GetSubsystem<UMythicClockSubsystem>();
    const auto Keeper = Vendors.GetKeeper(Study.Id);
    const auto Duty = Vendors.FindDuty(Study.Id);
    if (!Test.TestTrue(TEXT("the stall is open while they work"), Duty.IsSet() && Duty->Faction.IsValid())) return;

    auto *First = Study.Join(8);
    auto *Second = Study.Join(8);
    auto *Goods = Cast<UMythicVendorInventory>(Study.Open(*First));
    if (!Test.TestTrue(TEXT("the merchant's own goods are for sale"), Goods && !Goods->IsEmpty() && Goods->GetKeeper() == Keeper)) return;
    Test.TestTrue(TEXT("a second customer sees the same goods"), Study.Open(*Second) == Goods);
    const int32 Slot = Goods->GetAllSlots().IndexOfByPredicate([](const auto &Row) { return Row.SlottedItemInstance != nullptr; });
    const auto *Offer = Goods->GetItem(Slot);
    auto *Kind = Offer->GetItemDefinition();
    const int32 Offered = Goods->GetItemCount(Kind);
    First->SetAsLocalPlayerController();
    FMythicInventoryActionReceipt Receipt;
    First->ConsumeReceivedInventoryActionReceipt(First->SubmitInventoryTransfer(Goods->LocateItem(Slot), nullptr), Receipt);
    Test.TestTrue(TEXT("a customer cannot take goods without paying"),
        Receipt.Result == EMythicInventoryActionResult::UnauthorizedInventory && Goods->GetItemCount(Kind) == Offered);
    Test.TestTrue(TEXT("an empty purse buys nothing"),
        Goods->Server_ExecuteBuy(First, Slot, 1).Result == EMythicTradeResult::InsufficientFunds && Goods->GetItemCount(Kind) == Offered);
    constexpr int32 Purse = 5000;
    First->GrantCurrencyOfDefinition(Goods->GetTerms().CurrencyItemDefinition, Purse);
    const int32 Price = Goods->GetBuyPriceForSlot(Slot, 1, First);
    const auto Bought = Goods->Server_ExecuteBuy(First, Slot, 1);
    Test.TestTrue(TEXT("a purchase moves one unit and its price"), Bought.Result == EMythicTradeResult::Success
        && First->GetCarriedCurrency() == Purse - Price && Goods->GetItemCount(Kind) == Offered - 1);

    const double Delivery = Study.Record()->RestockTime;
    Test.TestTrue(TEXT("more goods are on the way"), Delivery > Clock.GetWorldTime());
    SetWorking(Study, false);
    Test.TestTrue(TEXT("the keeper going home closes the stall for everybody"), !First->GetOpenContainer() && !Second->GetOpenContainer()
        && Storage.CountOpen() == 0 && !Storage.Open(Study.Id));
    Test.TestTrue(TEXT("an order sent as the stall closed is refused"),
        !First->CanUseOpenContainer(Goods) && First->GetCarriedCurrency() == Purse - Price);
    Test.TestEqual(TEXT("the delivery keeps its time overnight"), Study.Record()->RestockTime, Delivery);

    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*First));
    Test.TestTrue(TEXT("the same goods are out in the morning"), Goods && Goods->GetItemCount(Kind) == Offered - 1);

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    Test.TestTrue(TEXT("a loaded stall has the same keeper"), !Reader.IsError() && Vendors.GetKeeper(Study.Id) == Keeper);
    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*First));
    Test.TestTrue(TEXT("the saved goods are back"), Goods && Goods->GetItemCount(Kind) == Offered - 1);
    Study.Living->GetSites()->Remove(Study.Id);
    Test.TestTrue(TEXT("a stall that unloads closes and lets go of its keeper"),
        !First->GetOpenContainer() && !Vendors.GetKeeper(Study.Id).IsValid());
}

void CheckSales(FStorageStudy &Study) {
    auto &Test = Study.Test;
    if (!PlaceStall(Study)) return;
    auto &Clock = *Study.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Player = Study.Join(8);
    auto *Bag = Player->GetInventoryView()[0];
    auto *Goods = Cast<UMythicVendorInventory>(Study.Open(*Player));
    if (!Test.TestNotNull(TEXT("an open stall"), Goods)) return;

    constexpr const TCHAR *BladePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Weapons/Sword_Wayfarer.Sword_Wayfarer");
    auto *Sample = Give(Study, *Player, BladePath, 1);
    if (!Test.TestNotNull(TEXT("a blade to compare prices with"), Sample)) return;
    const int32 Usual = Goods->GetSalePriceForItem(Sample, 1, Player);
    struct FSale {
        FGuid Item;
        int32 Price = 0;
    };
    TArray<FSale> Sales;
    for (int32 Index = 0; Index <= BuybackCapacity; ++Index) {
        auto *Blade = Give(Study, *Player, BladePath, 1);
        if (!Test.TestNotNull(TEXT("a blade to sell"), Blade)) return;
        const FGuid Item = Blade->GetItemInstanceGuid();
        const auto Plan = Goods->Server_ExecuteSell(Player, Bag, Blade->GetSlot(), 1);
        if (!Test.TestTrue(TEXT("the merchant buys it"), Plan.Result == EMythicTradeResult::Success && Plan.TotalPrice > 0)) return;
        Sales.Add({Item, Plan.TotalPrice});
    }
    Test.TestTrue(TEXT("every blade sold makes the next one worth less"), Sales[1].Price < Sales[0].Price && Sales[2].Price < Sales[1].Price
        && Goods->GetSalePriceForItem(Sample, 1, Player) < Usual);

    const auto FindGoods = [&Goods](const FGuid &Item) -> UMythicItemInstance * {
        const auto *Slot = Goods->GetAllSlots().FindByPredicate([&Item](const auto &Row) {
            return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemInstanceGuid() == Item;
        });
        return Slot ? Slot->SlottedItemInstance.Get() : nullptr;
    };
    const auto CheckMemory = [&](const TCHAR *When) {
        Test.TestTrue(FString::Printf(TEXT("the oldest sale is no longer offered back %s"), When),
            FindGoods(Sales[0].Item) && Goods->GetBuybackPrice(FindGoods(Sales[0].Item)) == 0);
        for (int32 Index = 1; Index < Sales.Num(); ++Index) {
            Test.TestEqual(FString::Printf(TEXT("sale %d comes back at its price %s"), Index, When),
                Goods->GetBuybackPrice(FindGoods(Sales[Index].Item)), Sales[Index].Price);
        }
    };
    CheckMemory(TEXT("right away"));

    const int32 Lowered = Goods->GetSalePriceForItem(Sample, 1, Player);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*Player));
    if (!Test.TestTrue(TEXT("the stall opens in the loaded world"), !Reader.IsError() && Goods)) return;
    CheckMemory(TEXT("after a load"));
    Test.TestEqual(TEXT("a load does not reset the price"), Goods->GetSalePriceForItem(Sample, 1, Player), Lowered);
    Clock.Restore(Clock.GetWorldTime() + HalfLifeSeconds * 10.);
    Test.TestNearlyEqual(TEXT("the price recovers with time"), float(Goods->GetSalePriceForItem(Sample, 1, Player)), float(Usual), 1.f);

    const auto &Last = Sales.Last();
    const int32 Purse = Player->GetCarriedCurrency();
    const auto Plan = Goods->Server_ExecuteBuyback(Player, FindGoods(Last.Item));
    const bool bReturned = Bag->GetAllSlots().ContainsByPredicate([&Last](const auto &Row) {
        return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemInstanceGuid() == Last.Item;
    });
    Test.TestTrue(TEXT("the very same blade comes back for what it was sold for"), Plan.Result == EMythicTradeResult::Success
        && bReturned && !FindGoods(Last.Item) && Player->GetCarriedCurrency() == Purse - Last.Price);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorStallTest, "Mythic.Itemization.Vendor.Stall",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorStallTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckStall));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorSalesTest, "Mythic.Itemization.Vendor.Sales",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorSalesTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckSales));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorWholeStackTest, "Mythic.Itemization.Vendor.WholeStack",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorWholeStackTest::RunTest(const FString &) {
    TestTrue(TEXT("one of one"), UMythicVendorInventory::TradeConsumesWholeStack(1, 1));
    TestTrue(TEXT("more than there is"), UMythicVendorInventory::TradeConsumesWholeStack(5, 3));
    TestFalse(TEXT("part of a stack"), UMythicVendorInventory::TradeConsumesWholeStack(2, 3));
    TestFalse(TEXT("nothing asked for"), UMythicVendorInventory::TradeConsumesWholeStack(0, 3));
    TestFalse(TEXT("nothing there"), UMythicVendorInventory::TradeConsumesWholeStack(3, 0));
    return true;
}

#endif
