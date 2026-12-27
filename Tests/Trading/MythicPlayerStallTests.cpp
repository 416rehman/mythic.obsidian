#if WITH_DEV_AUTOMATION_TESTS

#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Vendor/MythicPlayerStallComponent.h"
#include "Misc/DataValidation.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Trading/MythicTags_Trading.h"

namespace {
constexpr const TCHAR *WoodPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");
constexpr const TCHAR *OrePath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/MetalOre.MetalOre");
constexpr const TCHAR *GoldPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Currency/Gold.Gold");
constexpr const TCHAR *StallPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Deployables/MarketStall.MarketStall");

/** Puts down a stall for a player who is not in the world yet. */
bool PutDownStall(FStorageStudy &Study, const FGuid &Character) {
    Study.World->BeginPlay();
    auto *Kit = FStorageStudy::LoadItem(StallPath);
    const auto *Placeable = Kit ? UItemDefinition::GetFragment<UPlaceableFragment>(Kit) : nullptr;
    if (!Study.Test.TestTrue(TEXT("a stall to put down"), Placeable && Placeable->DeployedActorClass.LoadSynchronous())) return false;
    FMythicCreateItemRequest Request;
    Request.ItemDefinition = Kit;
    Request.OwningActor = Study.World->SpawnActor<AActor>();
    Request.Quantity = 1;
    auto *Item = Study.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request).Item.Get();
    const auto Owner = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, Character);
    if (Item) Study.Id = Study.Living->GetPlacedProps()->Place(Owner, *Item, FTransform(FVector(35000., 42000., 15000.)));
    return Study.Test.TestTrue(TEXT("the stall stands"), Study.Id.IsValid());
}

EMythicInventoryActionResult Move(AMythicPlayerController &Player, UMythicItemInstance *Item, UMythicInventoryComponent *Target) {
    FMythicInventoryActionReceipt Receipt;
    const auto Source = Item->GetInventoryComponent()->LocateItem(Item->GetSlot());
    Player.ConsumeReceivedInventoryActionReceipt(Player.SubmitInventoryTransfer(Source, Target), Receipt);
    return Receipt.Result;
}

int32 FindGoods(const UMythicInventoryComponent &Goods) {
    return Goods.GetAllSlots().IndexOfByPredicate([](const auto &Row) { return Row.SlottedItemInstance != nullptr; });
}

UMythicPlayerStallInventory *OpenStall(const FStorageStudy &Study, AMythicPlayerController &Player) {
    return Cast<UMythicPlayerStallInventory>(Study.Open(Player));
}

void CheckOwner(FStorageStudy &Study) {
    auto &Test = Study.Test;
    const FGuid Character = FGuid::NewGuid();
    if (!PutDownStall(Study, Character)) return;
    auto &Storage = *Study.Living->GetStorage();
    auto *Owner = Study.Join(8, Character);
    auto *Buyer = Study.Join(8);
    Owner->SetAsLocalPlayerController();

    auto *Goods = OpenStall(Study, *Owner);
    if (!Test.TestTrue(TEXT("the owner opens an empty stall that asks what goods are worth"), Goods && Goods->IsEmpty() && Goods->GetAskingPrice() == 1.f)) return;
    constexpr int32 Units = 4;
    auto *Ore = Study.Give(*Owner, OrePath, Units);
    if (!Test.TestNotNull(TEXT("ore"), Ore)) return;
    const FGuid OreId = Ore->GetItemInstanceGuid();
    if (!Test.TestTrue(TEXT("the owner puts ore on sale"), Move(*Owner, Ore, Goods) == EMythicInventoryActionResult::Succeeded
        && Goods->GetItemCount(Ore->GetItemDefinition()) == Units)) return;
    int32 Slot = FindGoods(*Goods);
    const int32 Worth = Goods->GetBuyPriceForSlot(Slot, 1, {});
    Test.TestTrue(TEXT("the owner cannot buy their own goods"), Goods->Server_ExecuteBuy(Owner, Slot, 1).Result != EMythicTradeResult::Success);

    const auto &Range = Goods->GetPriceRange();
    const int32 Steps = FMath::CeilToInt32((Range.Highest - Range.Lowest) / Range.Step);
    for (int32 Step = 0; Step <= Steps; ++Step) Owner->ServerStepStallPrice_Implementation(false);
    Test.TestEqual(TEXT("the price stops at the lowest"), Goods->GetAskingPrice(), Range.Lowest);
    for (int32 Step = 0; Step <= Steps; ++Step) Owner->ServerStepStallPrice_Implementation(true);
    Test.TestEqual(TEXT("the price stops at the highest"), Goods->GetAskingPrice(), Range.Highest);
    const int32 Asked = Goods->GetBuyPriceForSlot(Slot, 1, {});
    Test.TestEqual(TEXT("ore costs what the owner asks"), Asked, FMath::RoundToInt32(Worth * Range.Highest));

    Test.TestTrue(TEXT("a buyer sees the same goods"), OpenStall(Study, *Buyer) == Goods);
    Buyer->ServerStepStallPrice_Implementation(false);
    Test.TestEqual(TEXT("a buyer cannot change the price"), Goods->GetAskingPrice(), Range.Highest);
    Owner->CloseContainer();
    Buyer->SetAsLocalPlayerController();
    Test.TestTrue(TEXT("a buyer cannot take goods without paying"),
        Move(*Buyer, Goods->GetItem(Slot), nullptr) == EMythicInventoryActionResult::UnauthorizedInventory && Goods->GetItem(Slot));
    auto *Junk = Study.Give(*Buyer, WoodPath);
    Test.TestTrue(TEXT("a buyer cannot leave goods here"),
        Junk && Move(*Buyer, Junk, Goods) == EMythicInventoryActionResult::UnauthorizedInventory);
    constexpr int32 Purse = 500;
    const auto *Gold = Study.Give(*Buyer, GoldPath, Purse);
    Test.TestTrue(TEXT("coins have no price"), Gold && Goods->GetBuyPriceForItem(Gold, 1, {}) == 0);
    const auto Bought = Goods->Server_ExecuteBuy(Buyer, Slot, Units);
    const int32 Paid = Units * Asked;
    Test.TestTrue(TEXT("a buyer pays into the till"), Bought.Result == EMythicTradeResult::Success && Bought.TotalPrice == Paid
        && Buyer->GetCarriedCurrency() == Purse - Paid && Goods->GetTill() == Paid && Goods->IsEmpty());
    Test.TestTrue(TEXT("a whole stack stays the same item"), Buyer->GetInventoryView()[0]->GetAllSlots().ContainsByPredicate([&OreId](const auto &Row) {
        return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemInstanceGuid() == OreId;
    }));
    Buyer->CloseContainer();
    Test.TestTrue(TEXT("coins in the till keep the stall in place"), Storage.CountOpen() == 0 && !Storage.IsEmpty(Study.Id));

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    Goods = OpenStall(Study, *Owner);
    Test.TestTrue(TEXT("after a load the owner collects their coins and the price is the same"), !Reader.IsError() && Goods && Goods->GetTill() == 0
        && Owner->GetCarriedCurrency() == Paid && Goods->GetAskingPrice() == Range.Highest);
    Owner->CloseContainer();
    Test.TestTrue(TEXT("a remembered price does not keep the stall in place"), Storage.IsEmpty(Study.Id));
}

void CheckResidents(FStorageStudy &Study) {
    auto &Test = Study.Test;
    const FGuid Character = FGuid::NewGuid();
    if (!PutDownStall(Study, Character)) return;
    auto &Clock = *Study.World->GetSubsystem<UMythicClockSubsystem>();
    auto &Grid = *Study.Living->GetTerritoryGrid();
    const FVector Place = Study.Living->GetSites()->Find(Study.Id)->Pose.GetLocation();
    FMythicFactionId Faction;
    Faction.Index = 0;
    Grid.SetCellInfluence(Grid.WorldToCell(Place), Faction, 1.f);
    Grid.CommitWrites();
    auto *Owner = Study.Join(8, Character);
    Owner->SetAsLocalPlayerController();
    auto *Goods = OpenStall(Study, *Owner);
    if (!Test.TestTrue(TEXT("the stall stands on a faction's land"), Goods && Goods->GetFaction() == Faction)) return;
    constexpr int32 Units = 100;
    auto *Ore = Study.Give(*Owner, OrePath, Units);
    if (!Test.TestTrue(TEXT("ore on sale"), Ore && Move(*Owner, Ore, Goods) == EMythicInventoryActionResult::Succeeded)) return;
    UItemDefinition *Kind = Goods->GetItem(FindGoods(*Goods))->GetItemDefinition();
    const int32 Price = Goods->GetBuyPriceForSlot(FindGoods(*Goods), 1, {});
    Owner->CloseContainer();

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    const double Start = Clock.GetWorldTime();
    constexpr int32 Rounds = 24;
    const double Round = GetDefault<UMythicWorldSimulationSettings>()->Trading.StallDrainIntervalSeconds;
    auto &Storage = *Study.Living->GetStorage();
    const auto &Trading = UMythicWorldSimulationSettings::Get().Trading;
    const auto Before = Study.Living->GetStores(Faction);
    const auto Look = [&] {
        auto *Seen = Cast<UMythicPlayerStallInventory>(Storage.Open(Study.Id));
        const TPair<int32, int32> Found(Seen->GetItemCount(Kind), Seen->GetTill());
        Seen->PutAwayIfUnused();
        return Found;
    };
    for (int32 Step = 1; Step <= Rounds; ++Step) {
        Clock.Restore(Start + Step * Round);
        Study.Living->OnWorldSimCommitted.Broadcast();
    }
    const auto Watched = Look();
    const int32 Sold = Units - Watched.Key;
    Test.TestTrue(TEXT("residents buy some of it while nobody looks"), Sold > 0 && Sold < Rounds);
    Test.TestEqual(TEXT("the till has the price of every unit"), Watched.Value, Sold * Price);

    const auto Now = Study.Living->GetStores(Faction);
    Test.TestTrue(TEXT("what they bought is theirs, and so was the money"),
        FMath::IsNearlyEqual(Now.Materials - Before.Materials, Sold / Trading.GoodsPerUnit, .01f)
        && FMath::IsNearlyEqual(Before.Wealth - Now.Wealth, Sold * Price / Trading.CoinsPerUnit, .01f));

    // A save waits until the world has heard of everything before it.
    TArray<uint8> After;
    FMemoryWriter AfterWriter(After);
    Study.Living->SaveLivingWorld(AfterWriter);
    TArray<FMythicWorldEvent> Events;
    Study.Living->GetCausalFabric()->QueryEventsByTag(TAG_TRADING_EVENT_STALL_SALE, 0., UE_DOUBLE_BIG_NUMBER, MAX_int32, Events);
    Test.TestTrue(TEXT("the world hears of the sales where they happened"), !Events.IsEmpty() && Events[0].PrimaryFaction == Faction
        && Events[0].Cell == Grid.WorldToCell(Place) && Events[0].PerpEntityId == Study.Living->GetPlacedProps()->Find(Study.Id)->Owner);

    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    Clock.Restore(Start + Rounds * Round);
    Test.TestTrue(TEXT("one long absence sells the same goods"), !Reader.IsError() && Look() == Watched);

    Goods = OpenStall(Study, *Owner);
    if (!Test.TestTrue(TEXT("the owner collects"), Goods && Goods->GetTill() == 0 && Owner->GetCarriedCurrency() == Watched.Value)) return;
    while (Goods->GetAskingPrice() < Goods->GetPriceRange().Highest) Goods->StepPrice(true);
    Owner->CloseContainer();
    Clock.Restore(Start + 2 * Rounds * Round);
    Test.TestTrue(TEXT("nobody pays twice what goods are worth"), Look() == TPair<int32, int32>(Watched.Key, 0));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerStallOwnerTest, "Mythic.Trading.PlayerStall.Owner",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerStallOwnerTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckOwner));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerStallResidentsTest, "Mythic.Trading.PlayerStall.Residents",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerStallResidentsTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckResidents));
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerStallSettingsTest, "Mythic.Trading.PlayerStall.Settings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPlayerStallSettingsTest::RunTest(const FString &) {
    auto *Stall = NewObject<UMythicPlayerStallComponent>();
    Stall->Slots = FStorageStudy::MakeSlots(*Stall, 1);
    const auto Mentions = [Stall](const TCHAR *Word) {
        FDataValidationContext Context;
        Stall->IsDataValid(Context);
        TArray<FText> Warnings, Errors;
        Context.SplitIssues(Warnings, Errors);
        return Errors.ContainsByPredicate([Word](const FText &Error) { return Error.ToString().Contains(Word); });
    };
    TestFalse(TEXT("the usual prices are accepted"), Mentions(TEXT("Lowest")));
    Stall->Prices.Step = 0.f;
    TestTrue(TEXT("a price that cannot move is refused"), Mentions(TEXT("Lowest")));
    Stall->Prices = {};
    Stall->Prices.Highest = Stall->Prices.Lowest / 2.f;
    TestTrue(TEXT("a highest price below the lowest is refused"), Mentions(TEXT("Lowest")));
    TestFalse(TEXT("slots that players can use are accepted"), Mentions(TEXT("Can Player Put")));
    for (auto &[Tag, Group] : Stall->Slots->SlotGroups) Group.bCanPlayerPut = false;
    TestTrue(TEXT("a shelf that nobody can stock is refused"), Mentions(TEXT("Can Player Put")));
    return true;
}
#endif

#endif
