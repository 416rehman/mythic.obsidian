#if WITH_DEV_AUTOMATION_TESTS

#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicTags_Stats.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/Sockets/MythicSocketComponent.h"
#include "Itemization/Vendor/MythicVendorComponent.h"
#include "Itemization/Vendor/MythicVendorInventory.h"
#include "Itemization/Vendor/MythicWorldVendors.h"
#include "Itemization/Vendor/ViewModels/VendorViewModels.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntitySubsystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Changes/MythicWorldChange.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/Trading/MythicTags_Trading.h"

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
UMythicVendorComponent *PlaceStall(FStorageStudy &Study, int32 RecoveryFee = 0) {
    auto *Stall = NewObject<UMythicVendorComponent>();
    Stall->OpenAction = LoadObject<UMythicContextActionDefinition>(nullptr,
        TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_Trade.DA_Action_Trade"));
    if (!Study.Test.TestNotNull(TEXT("the market publishes the trade action"), Stall->OpenAction.Get())) return nullptr;
    Stall->KeeperAssignment = FGameplayTag::RequestGameplayTag(TEXT("Npc.Trait.Assignment.Merchant"));
    Stall->Terms.CurrencyItemDefinition = FStorageStudy::LoadItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Currency/Gold.Gold"));
    Stall->Terms.StoneRecoveryFee = RecoveryFee;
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
    const auto Visitor = First->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId();
    auto Customer = FMythicParticipant::Find(*Study.World, Visitor);
    FMythicEntityId Counter;
    if (!Test.TestTrue(TEXT("the listener has a position in the market"), Customer.IsValid())) return;
    const auto Trade = Vendors.FindTrade(Keeper, *Customer, Counter);
    if (!Test.TestTrue(TEXT("the on-duty speaker offers the counter the player can reach"), Trade.IsSet() && Counter == Study.Id)) return;
    const auto Standing = First->GetPawn()->GetActorLocation();
    First->GetPawn()->SetActorLocation(Standing + FVector::ForwardVector * Trade->Definition->MaximumRangeCentimeters);
    FMythicEntityId BeyondReach;
    Test.TestFalse(TEXT("a market beyond reach has no reply"), Vendors.FindTrade(Keeper, *Customer, BeyondReach).IsSet());
    First->GetPawn()->SetActorLocation(Standing);
    FGameplayTag Reason;
    Test.TestTrue(TEXT("talk and the stall perform the same offer"),
        Study.Living->GetWorldActions()->Perform(Visitor, Counter, Trade->Definition->ActionTag, Trade->Revision, Reason));
    auto *Goods = Cast<UMythicVendorInventory>(First->GetOpenContainer());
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
    const int32 Price = Goods->GetBuyPriceForSlot(Slot, 1, Goods->FindPatron(First));
    FMythicVendorOffer Other;
    Other.Source = Goods->LocateItem(Slot);
    Other.Quantity = 1;
    Other.Gold = Goods->GetBuyPriceForSlot(Slot, 1, Goods->FindPatron(Second));
    Other.Visit = Second->GetContainerVisit().Number;
    Test.TestTrue(TEXT("both visitors start with the same stock"), Goods->MatchesSource(*Second, Other, true));
    auto Held = Other;
    Test.TestTrue(TEXT("repainting the same quote permits a click"), Held.SameOffer(Other));
    ++Held.Gold;
    Test.TestFalse(TEXT("a price change cancels a held press"), Held.SameOffer(Other));
    Held = Other;
    ++Held.Source.ExpectedQuantity;
    Test.TestFalse(TEXT("replenishing the same stack invalidates the held quantity"), Held.SameOffer(Other));
    const auto Costlier = Goods->Server_ExecuteBuy(First, Slot, 1, Price + 1);
    Test.TestTrue(TEXT("a changed price spends nothing"), Costlier.Result == EMythicTradeResult::Changed
        && First->GetCarriedCurrency() == Purse && Goods->GetItemCount(Kind) == Offered);
    const auto Bought = Goods->Server_ExecuteBuy(First, Slot, 1, Price);
    Test.TestFalse(TEXT("the second visitor must see the new stock before buying"), Goods->MatchesSource(*Second, Other, true));
    Test.TestTrue(TEXT("a purchase moves one unit and its price"), Bought.Result == EMythicTradeResult::Success
        && First->GetCarriedCurrency() == Purse - Price && Goods->GetItemCount(Kind) == Offered - 1);

    const double Delivery = Study.Record()->RestockTime;
    Test.TestTrue(TEXT("more goods are on the way"), Delivery > Clock.GetWorldTime());
    SetWorking(Study, false);
    Test.TestFalse(TEXT("the old reply is no longer offered"), Vendors.FindTrade(Keeper, *Customer, Counter).IsSet());
    Test.TestFalse(TEXT("an earlier reply cannot reopen the closed stall"),
        Study.Living->GetWorldActions()->Perform(Visitor, Study.Id, Trade->Definition->ActionTag, Trade->Revision, Reason));
    Test.TestTrue(TEXT("the keeper going home closes the stall for everybody"), !First->GetOpenContainer() && !Second->GetOpenContainer()
        && Storage.CountOpen() == 0 && !Storage.Open(Study.Id));
    Test.TestTrue(TEXT("both visitors can tell the stall closed"),
        First->GetContainerVisit().bSiteClosed && Second->GetContainerVisit().bSiteClosed);
    Test.TestTrue(TEXT("an order sent as the stall closed is refused"),
        !First->CanUseOpenContainer(Goods) && First->GetCarriedCurrency() == Purse - Price);
    Test.TestEqual(TEXT("the delivery keeps its time overnight"), Study.Record()->RestockTime, Delivery);

    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*First));
    if (!Test.TestTrue(TEXT("the same goods are out in the morning"), Goods && Goods->GetItemCount(Kind) == Offered - 1)) return;

    Test.TestFalse(TEXT("a reopened stall has no old warning"), First->GetContainerVisit().bSiteClosed);

    const int32 Original = Goods->GetNumSlots();
    const int32 Source = Goods->GetAllSlots().IndexOfByPredicate([](const auto &Row) { return Row.SlottedItemInstance != nullptr; });
    if (!Test.TestTrue(TEXT("there is stock to put on the extended shelf"), Source != INDEX_NONE)) return;
    const FGuid Moved = Goods->GetItem(Source)->GetItemInstanceGuid();
    Goods->AddSlot(Goods->GetAllSlots().Last().SlotDefinition, 2);
    if (!Test.TestTrue(TEXT("the second extra space stays empty"),
        Goods->GetNumSlots() == Original + 2 && Goods->SetItemInSlot(Original, Goods->ReleaseFromSlot(Source)))) return;

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    Test.TestTrue(TEXT("a loaded stall has the same keeper"), !Reader.IsError() && Vendors.GetKeeper(Study.Id) == Keeper);
    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*First));
    Test.TestTrue(TEXT("the saved goods are back"), Goods && Goods->GetItemCount(Kind) == Offered - 1);
    Test.TestTrue(TEXT("the offer keeps its identity while unused space falls away"), Goods
        && Goods->GetNumSlots() == Original + 1 && Goods->GetItem(Original)
        && Goods->GetItem(Original)->GetItemInstanceGuid() == Moved && !Goods->GetItem(Source));
    Study.Living->GetSites()->Remove(Study.Id);
    Test.TestTrue(TEXT("a stall that unloads closes and lets go of its keeper"),
        !First->GetOpenContainer() && !Vendors.GetKeeper(Study.Id).IsValid());
}

/** Somebody without a player buys, sells and has gear mended at the same stall, at the same prices. */
void CheckNpcCustomer(FStorageStudy &Study) {
    auto &Test = Study.Test;
    auto *Stall = PlaceStall(Study);
    if (!Stall) return;
    Stall->Terms.bCanRepair = true;
    const auto Action = Stall->OpenAction->ActionTag;
    auto &Living = *Study.Living;
    auto &Manager = Study.World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Npc = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::CivilianRole(), MythicTestIdentity::CivicFaction(Living),
        Living.GetSites()->Find(Study.Id)->Anchor);
    if (!Test.TestTrue(TEXT("a customer"), Npc.IsSet())) return;
    FMythicActionStudy Customer(Living, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Npc).GetEntityId());
    const auto User = Customer.Act();
    if (!Test.TestTrue(TEXT("a customer who can use things"), User.IsValid())) return;
    const auto Hand = [&](const TCHAR *Path, int32 Quantity) {
        auto *Item = Study.World->GetSubsystemChecked<UMythicLootManagerSubsystem>()->Create(FStorageStudy::LoadItem(Path), Quantity, nullptr, 1);
        return Item && User->Keep(*Item, true) == Quantity;
    };
    const auto Count = [&](const UItemDefinition *Goods) {
        int32 Total = 0;
        User->VisitCarried([&](const FMythicCarriedStack &Stack) {
            if (Stack.Definition == Goods) Total += Stack.Quantity;
            return true;
        });
        return Total;
    };
    const auto Find = [&](FGameplayTag Way, const UItemDefinition *Goods) {
        TArray<FMythicWorldActionOffer> Choices;
        Customer.Actions.GatherChoices(*User, Study.Id, Choices);
        const auto *Row = Choices.FindByPredicate([&](const auto &Offer) {
            return Offer.Choice.Way == Way && (!Goods || Offer.Choice.Goods == Goods->GetFName());
        });
        return Row ? TOptional<FMythicWorldActionOffer>(*Row) : TOptional<FMythicWorldActionOffer>();
    };
    const auto Trade = [&](const FMythicWorldActionOffer &Offer) { return Customer.Do(Study.Id, Action, Offer.Choice); };

    // A stall that nobody has opened offers what it usually sells. After that it offers what lies there.
    auto *Shelf = Living.GetStorage()->Open(Study.Id);
    if (!Test.TestTrue(TEXT("goods on the shelf"), Shelf && !Shelf->IsEmpty())) return;
    Shelf->PutAwayIfUnused();

    const auto *Gold = Stall->Terms.CurrencyItemDefinition.Get();
    auto Buy = Find(TAG_TRADING_CHOICE_BUY, nullptr);
    if (!Test.TestTrue(TEXT("goods are offered, and lack of money is the only obstacle"), Buy && !Buy->IsAvailable() && Buy->NeedsOnlyGoods())) return;
    Test.TestTrue(TEXT("an empty purse buys nothing"), !Trade(*Buy) && Count(Gold) == 0);
    constexpr int32 Purse = 5000;
    if (!Test.TestTrue(TEXT("a full purse"), Hand(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Currency/Gold.Gold"), Purse))) return;
    Buy = Find(TAG_TRADING_CHOICE_BUY, nullptr);
    if (!Test.TestTrue(TEXT("now they can afford it"), Buy && Buy->IsAvailable() && Buy->Effect.Pays > 0)) return;
    const auto *Goods = Buy->Effect.Goods[0].Definition;
    const int32 Before = Count(Goods);
    Test.TestTrue(TEXT("they buy it"), Trade(*Buy));
    const int32 Bought = Count(Goods) - Before;
    Test.TestTrue(TEXT("and pay for each one"), Bought > 0 && Count(Gold) == Purse - Bought * Buy->Effect.Pays);
    Test.TestTrue(TEXT("nobody pays coins for coins"), !Find(TAG_TRADING_CHOICE_SELL, Gold) && !Find(TAG_TRADING_CHOICE_BUY, Gold));

    constexpr const TCHAR *ToolPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Tools/Tool_IronAxe.Tool_IronAxe");
    const auto *Axe = FStorageStudy::LoadItem(ToolPath);
    if (!Test.TestTrue(TEXT("an axe"), Hand(ToolPath, 1))) return;
    Test.TestFalse(TEXT("nothing to mend on a new axe"), Find(TAG_TRADING_CHOICE_REPAIR, Axe).IsSet());
    const auto Read = [&] { return User->FindCarried([Axe](const auto &Stack) { return Stack.Definition == Axe; }); };
    User->WearOut(*Read(), 5);
    const auto Mend = Find(TAG_TRADING_CHOICE_REPAIR, Axe);
    int32 Coins = Count(Gold);
    Test.TestTrue(TEXT("a worn one is mended for money"), Read()->Condition < Read()->MaxCondition && Mend && Trade(*Mend)
        && Read()->Condition == Read()->MaxCondition && Count(Gold) == Coins - Mend->Effect.Pays);
    Coins = Count(Gold);
    const auto Sell = Find(TAG_TRADING_CHOICE_SELL, Axe);
    Test.TestTrue(TEXT("and can be sold"), Sell && Trade(*Sell) && Count(Axe) == 0 && Count(Gold) == Coins + Sell->Effect.Goods[0].Count);
    const auto Again = Find(TAG_TRADING_CHOICE_BUY, Axe);
    Test.TestTrue(TEXT("buying it back costs more"), !Again || Again->Effect.Pays > Sell->Effect.Goods[0].Count);

    TArray<FMythicWorldActionOffer> Own;
    const auto KeeperId = Living.GetVendors()->GetKeeper(Study.Id);
    MythicNpcSpawner::ActivateAgents(Manager, Living, {{Living.GetDesignerSpawnerRegistry()->FindEntity(KeeperId), User->GetLocation()}});
    const auto Keeper = FMythicActionStudy(Living, KeeperId).Act();
    if (Keeper) Customer.Actions.GatherChoices(*Keeper, Study.Id, Own);
    Test.TestTrue(TEXT("the merchant does not trade with themselves"), Keeper && Own.IsEmpty());
    SetWorking(Study, false);
    Test.TestTrue(TEXT("a merchant off duty sells nothing"), !Find(TAG_TRADING_CHOICE_BUY, nullptr) && !Trade(*Buy));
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
    auto *Sample = Study.Give(*Player, BladePath);
    if (!Test.TestNotNull(TEXT("a blade to compare prices with"), Sample)) return;
    const int32 Usual = Goods->QuoteSale(*Sample, 1, Goods->FindPatron(Player), MAX_int32).TotalPrice;
    Sample->SetStolenFrom(Study.Living->GetFactionDatabase()->FindTag(Study.Living->GetVendors()->FindDuty(Study.Id)->Faction));
    const auto Refusal = Goods->QuoteSale(*Sample, 1, Goods->FindPatron(Player), MAX_int32);
    Test.TestTrue(TEXT("they recognize their own goods before a sale is offered"),
        Refusal.Result == EMythicTradeResult::Stolen && !Refusal.Quantity && !Refusal.TotalPrice);
    Test.TestTrue(TEXT("a merchant refuses what was stolen from their side"),
        Goods->Server_ExecuteSell(Player, Bag, Sample->GetSlot(), 1).Result == EMythicTradeResult::Stolen && Sample->GetSlot() != INDEX_NONE);
    Sample->SetStolenFrom({});
    struct FSale {
        FGuid Item;
        int32 Price = 0;
    };
    TArray<FSale> Sales;
    for (int32 Index = 0; Index <= BuybackCapacity; ++Index) {
        auto *Blade = Study.Give(*Player, BladePath);
        if (!Test.TestNotNull(TEXT("a blade to sell"), Blade)) return;
        const FGuid Item = Blade->GetItemInstanceGuid();
        const auto Plan = Goods->Server_ExecuteSell(Player, Bag, Blade->GetSlot(), 1);
        if (!Test.TestTrue(TEXT("the merchant buys it"), Plan.Result == EMythicTradeResult::Success && Plan.TotalPrice > 0)) return;
        Sales.Add({Item, Plan.TotalPrice});
    }
    Test.TestTrue(TEXT("every blade sold makes the next one worth less"), Sales[1].Price < Sales[0].Price && Sales[2].Price < Sales[1].Price
        && Goods->QuoteSale(*Sample, 1, Goods->FindPatron(Player), MAX_int32).TotalPrice < Usual);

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

    const int32 Lowered = Goods->QuoteSale(*Sample, 1, Goods->FindPatron(Player), MAX_int32).TotalPrice;
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living->SaveLivingWorld(Writer);
    FMemoryReader Reader(Bytes);
    Study.Living->LoadLivingWorld(Reader);
    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*Player));
    if (!Test.TestTrue(TEXT("the stall opens in the loaded world"), !Reader.IsError() && Goods)) return;
    CheckMemory(TEXT("after a load"));
    Test.TestEqual(TEXT("a load does not reset the price"), Goods->QuoteSale(*Sample, 1, Goods->FindPatron(Player), MAX_int32).TotalPrice, Lowered);
    Clock.Restore(Clock.GetWorldTime() + HalfLifeSeconds * 10.);
    Test.TestNearlyEqual(TEXT("the price recovers with time"), float(Goods->QuoteSale(*Sample, 1, Goods->FindPatron(Player), MAX_int32).TotalPrice), float(Usual), 1.f);

    const auto &Last = Sales.Last();
    const int32 Purse = Player->GetCarriedCurrency();
    const auto Plan = Goods->Server_ExecuteBuyback(Player, FindGoods(Last.Item));
    const bool bReturned = Bag->GetAllSlots().ContainsByPredicate([&Last](const auto &Row) {
        return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemInstanceGuid() == Last.Item;
    });
    Test.TestTrue(TEXT("the very same blade comes back for what it was sold for"), Plan.Result == EMythicTradeResult::Success
        && bReturned && !FindGoods(Last.Item) && Player->GetCarriedCurrency() == Purse - Last.Price);
}

void CheckStoneRecovery(FStorageStudy &Study) {
    auto &Test = Study.Test;
    constexpr int32 Fee = 25;
    if (!PlaceStall(Study, Fee)) return;
    auto *Player = Study.Join(6);
    Player->SetAsLocalPlayerController();
    auto *Bag = Player->GetInventoryView()[0];
    auto *Sword = Study.Give(*Player, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Weapons/Sword_AshenLongsword.Sword_AshenLongsword"));
    auto *Stone = Study.Give(*Player, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Misc/Gem_Dragonfire.Gem_Dragonfire"));
    auto *Sockets = Sword ? const_cast<USocketsFragment *>(Sword->GetFragment<USocketsFragment>()) : nullptr;
    if (!Test.TestTrue(TEXT("a loose stone and a place for it"), Stone && Sockets &&
            (Sockets->GetSocketCount() || Sockets->ServerAddSocket()))) return;
    const auto Host = Bag->LocateItem(Sword->GetSlot());
    const auto Identity = Stone->GetItemInstanceGuid();
    const auto *Gem = Stone->GetFragment<UMythicGemFragment>();
    if (!Test.TestNotNull(TEXT("Dragonfire carries both rolls"), Gem)) return;
    TArray<FRolledAffix> Original;
    Gem->GetGrantedAffixSnapshots(Original);
    if (!Test.TestEqual(TEXT("two possible outcomes"), Original.Num(), 2)) return;
    const auto GrantsOnly = [&](const USocketsFragment &Source, FGameplayTag Expected) {
        const auto *Well = Source.GetSocketState(0);
        if (!Well || Well->SourceGemItemGuid != Identity || Well->SocketedAffixSnapshots.Num() != 1) return false;
        const auto &Roll = Well->SocketedAffixSnapshots[0];
        const auto *Definition = Roll.AffixDefinition.GetAsset();
        const auto *Stat = Definition ? Definition->TargetStat.GetAsset() : nullptr;
        return Stat && Stat->StatTag == Expected && Original.ContainsByPredicate([&](const FRolledAffix &Was) {
            return Was.AffixDefinition.GetAsset() == Definition && Was.Magnitude == Roll.Magnitude;
        });
    };
    auto *Service = NewObject<UMythicSocketComponent>(Player->GetPawn());
    Service->RegisterComponent();
    Service->ServerSocketGem(FGuid::NewGuid(), Host, 0, Bag->LocateItem(Stone->GetSlot()));
    if (!Test.TestTrue(TEXT("the sword holds that exact stone"),
            Sockets->GetStone(0) && Sockets->GetStone(0)->Identity == Identity)) return;
    Test.TestTrue(TEXT("the weapon gets only the original burn chance"),
        GrantsOnly(*Sockets, STAT_APPLY_BURN_ON_HIT_CHANCE));

    auto *Stall = Cast<UMythicVendorInventory>(Study.Open(*Player));
    if (!Test.TestTrue(TEXT("the jeweller offers recovery"), Stall && UMythicSocketComponent::RecoveryFee(*Player) == Fee)) return;
    auto *Presentation = UVendorMenuVM::CreateVendorMenuVM(Player);
    Presentation->RefreshFromVendor(Stall, Player);
    Test.TestTrue(TEXT("a visitor can identify the jeweller before choosing an item"),
        Presentation->GetStandingText().ToString().Contains(NSLOCTEXT("Vendor", "Jeweller", "Jeweller").ToString()));
    const auto Side = Study.Living->GetVendors()->FindDuty(Study.Id)->Faction;
    const float Before = Study.Living->GetStores(Side).Wealth;
    const auto Earned = [&] {
        const float Change = Study.Living->GetStores(Side).Wealth - Before;
        return FMath::RoundToInt(Change * UMythicWorldSimulationSettings::Get().Trading.CoinsPerUnit);
    };
    const uint8 Visit = Player->GetContainerVisit().Number;
    Service->ServerRecoverGem(FGuid::NewGuid(), Visit, Host, 0, Identity, Fee);
    Test.TestTrue(TEXT("insufficient funds leave the stone and both purses alone"),
        Sockets->GetStone(0) && !Player->GetCarriedCurrency() && !Earned());

    Player->GrantCurrencyOfDefinition(Stall->GetTerms().CurrencyItemDefinition, Fee * 3);
    Service->ServerRecoverGem(FGuid::NewGuid(), Visit, Host, 0, Identity, Fee - 1);
    Service->ServerRecoverGem(FGuid::NewGuid(), Visit, Host, 0, FGuid::NewGuid(), Fee);
    Service->ServerRecoverGem(FGuid::NewGuid(), Visit - 1, Host, 0, Identity, Fee);
    Test.TestTrue(TEXT("wrong fee, wrong stone and previous visit cannot charge either side"),
        Sockets->GetStone(0) && Player->GetCarriedCurrency() == Fee * 3 && !Earned());

    Service->ServerRecoverGem(FGuid::NewGuid(), Visit, Host, 0, Identity, Fee);
    Service->ServerRecoverGem(FGuid::NewGuid(), Visit, Host, 0, Identity, Fee);
    const auto Returned = Bag->GetAllSlots().FilterByPredicate([&](const auto &Entry) {
        return Entry.SlottedItemInstance && Entry.SlottedItemInstance->GetItemInstanceGuid() == Identity;
    });
    Test.TestTrue(TEXT("a repeated confirm returns one stone and leaves the sword"),
        !Sockets->GetStone(0) && Returned.Num() == 1 && Bag->GetItem(Host.SlotIndex) == Sword);
    Test.TestEqual(TEXT("the owner pays once"), Player->GetCarriedCurrency(), Fee * 2);
    Test.TestEqual(TEXT("the jeweller's faction earns one fee"), Earned(), Fee);

    if (Returned.Num() != 1) return;
    auto *Bracers = Study.Give(*Player, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Accessories/Acc_BracersOfTheHunt.Acc_BracersOfTheHunt"));
    auto *Accessory = Bracers ? const_cast<USocketsFragment *>(Bracers->GetFragment<USocketsFragment>()) : nullptr;
    if (!Test.TestTrue(TEXT("a second host"), Accessory && (Accessory->GetSocketCount() || Accessory->ServerAddSocket()))) return;
    Service->ServerSocketGem(FGuid::NewGuid(), Bag->LocateItem(Bracers->GetSlot()), 0,
        Bag->LocateItem(Returned[0].SlottedItemInstance->GetSlot()));
    Test.TestTrue(TEXT("the same recovered stone grants only its original elemental protection on bracers"),
        GrantsOnly(*Accessory, STAT_ELEMENTAL_DAMAGE_REDUCTION) && !Sockets->IsSocketFilled(0));
}

/** What a stranger trades comes from the faction's stores and goes into them. */
void CheckStores(FStorageStudy &Study) {
    auto &Test = Study.Test;
    auto &Living = *Study.Living;
    if (!PlaceStall(Study)) return;
    const auto &Rules = UMythicWorldSimulationSettings::Get();
    const auto Side = Living.GetVendors()->FindDuty(Study.Id)->Faction;
    const auto Fill = [&](float Goods, float Wealth) {
        for (const auto Resource : MythicResources::All) {
            FMythicStoresChange Change;
            Change.Resource = Resource;
            Change.Amount = (Resource == EMythicResourceType::Wealth ? Wealth : Goods) - Living.GetStores(Side).GetResource(Resource);
            Living.Change(Change, {{}, {}, Side});
        }
    };
    const auto CountStocked = [&](const UMythicInventoryComponent &Shelf) {
        int32 Pieces = 0;
        for (const auto &Row : Shelf.GetAllSlots()) {
            if (Row.SlottedItemInstance && Rules.FindReserve(*Row.SlottedItemInstance->GetItemDefinition())) Pieces += Row.SlottedItemInstance->GetStacks();
        }
        return Pieces;
    };
    Fill(500.f, 500.f);
    auto *Player = Study.Join(8);
    auto *Goods = Cast<UMythicVendorInventory>(Study.Open(*Player));
    constexpr const TCHAR *GoodsPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");
    constexpr int32 Given = 20, Bought = 4;
    const auto *Wood = Study.Give(*Player, GoodsPath, Given);
    if (!Test.TestTrue(TEXT("an open stall with goods, and wood to sell"), Goods && CountStocked(*Goods) > 0 && Wood)) return;
    const auto Resource = *Rules.FindReserve(*Wood->GetItemDefinition());
    auto Before = Living.GetStores(Side);
    const auto Moved = [&](float Pieces, float Coins) {
        const auto Now = Living.GetStores(Side);
        return FMath::IsNearlyEqual(Now.GetResource(Resource) - Before.GetResource(Resource), Pieces / Rules.Trading.GoodsPerUnit, .01f)
            && FMath::IsNearlyEqual(Now.Wealth - Before.Wealth, Coins / Rules.Trading.CoinsPerUnit, .01f);
    };
    const auto FindWood = [&] {
        return Goods->GetAllSlots().IndexOfByPredicate([](const auto &Row) {
            return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemDefinition()->GetPathName() == GoodsPath;
        });
    };
    auto *Bag = Player->GetInventoryView()[0];
    const auto Customer = Goods->FindPatron(Player);
    const auto Full = Goods->QuoteSale(*Wood, Given, Customer, Player->GetContainerVisit().MerchantCoins);
    const int32 Limit = Full.TotalPrice / 2;
    Fill(500.f, static_cast<float>(Limit) / Rules.Trading.CoinsPerUnit);
    Before = Living.GetStores(Side);
    const auto Smaller = Goods->QuoteSale(*Wood, Given, Customer, Limit);
    const auto Expired = Goods->Server_ExecuteSell(Player, Bag, Wood->GetSlot(), Given, Full.TotalPrice);
    Test.TestTrue(TEXT("a smaller offer can be shown but an expired sale takes nothing"),
        Smaller.Quantity > 0 && Smaller.Quantity < Given && Smaller.TotalPrice <= Limit
        && Expired.Result == EMythicTradeResult::Changed && Wood->GetStacks() == Given && Moved(0.f, 0.f));
    Fill(500.f, 500.f);
    Before = Living.GetStores(Side);
    auto *Second = Study.Join(8);
    if (!Test.TestTrue(TEXT("two sellers are at the same stall"), Study.Open(*Second) == Goods)) return;
    const auto SecondVisit = Second->GetContainerVisit().Number;
    const int32 Start = Player->GetContainerVisit().MerchantCoins;
    const auto Sale = Goods->Server_ExecuteSell(Player, Bag, Wood->GetSlot(), Given, Full.TotalPrice);
    Test.TestTrue(TEXT("the second seller sees the remaining coins without a new visit"),
        Second->GetContainerVisit().Number == SecondVisit && Second->GetContainerVisit().MerchantCoins < Start
        && Second->GetContainerVisit().MerchantCoins == Player->GetContainerVisit().MerchantCoins);
    Second->CloseContainer();
    Test.TestTrue(TEXT("a closed visit retains no balance"), Second->GetContainerVisit().MerchantCoins == 0);
    Test.TestTrue(TEXT("the next quote uses the remaining merchant purse"),
        Player->GetContainerVisit().MerchantCoins < Start && Player->GetContainerVisit().MerchantCoins == Goods->PurseFor(
            Player->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId()));
    Test.TestTrue(TEXT("what a stranger sells goes into the stores, and its price out of them"),
        Sale.Result == EMythicTradeResult::Success && Sale.TotalPrice > 0 && Moved(Given, -Sale.TotalPrice));
    Player->GrantCurrencyOfDefinition(Goods->GetTerms().CurrencyItemDefinition, 5000);
    Before = Living.GetStores(Side);
    const int32 Usual = Goods->GetBuyPriceForSlot(FindWood(), Bought, {});
    const auto Purchase = Goods->Server_ExecuteBuy(Player, FindWood(), Bought);
    Test.TestTrue(TEXT("what a stranger buys leaves the stores, and its price goes in"),
        Purchase.Result == EMythicTradeResult::Success && Moved(-Bought, Purchase.TotalPrice));

    Fill(500.f, 0.f);
    Before = Living.GetStores(Side);
    const auto *Metal = Study.Give(*Player, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Metal.Metal"), Given);
    Test.TestTrue(TEXT("a faction without coins buys nothing"), Metal
        && Goods->Server_ExecuteSell(Player, Bag, Metal->GetSlot(), Given).Result == EMythicTradeResult::VendorCannotPay && Moved(0.f, 0.f));

    Fill(0.f, 0.f);
    Player->CloseContainer();
    Test.TestFalse(TEXT("voluntary departure stays quiet"), Player->GetContainerVisit().bSiteClosed);
    auto &Clock = *Study.World->GetSubsystem<UMythicClockSubsystem>();
    Clock.Restore(Clock.GetWorldTime() + 2. * Goods->GetTerms().SellPressureHalfLifeSeconds + 1200.);
    SetWorking(Study, true);
    Goods = Cast<UMythicVendorInventory>(Study.Open(*Player));
    if (Test.TestNotNull(TEXT("the stall opens again"), Goods)) Test.TestEqual(TEXT("an empty town has empty shelves"), CountStocked(*Goods), 0);
    const auto *Scarce = Goods ? Study.Give(*Player, GoodsPath, Bought) : nullptr;
    const int32 Dear = Scarce ? Goods->GetBuyPriceForItem(Scarce, Bought, {}) : 0;
    Test.TestTrue(FString::Printf(TEXT("goods cost more where the stores are empty (%d, then %d)"), Usual, Dear), Usual > 0 && Dear > Usual);
}

/** Goods change hands between people who already have some of the same. */
void CheckStacks(FStorageStudy &Study) {
    auto &Test = Study.Test;
    if (!PlaceStall(Study)) return;
    auto *Player = Study.Join(8);
    auto *Bag = Player->GetInventoryView()[0];
    auto *Goods = Cast<UMythicVendorInventory>(Study.Open(*Player));
    constexpr const TCHAR *GoodsPath = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Metal.Metal");
    constexpr int32 Given = 6, Sold = 2;
    auto *Metal = FStorageStudy::LoadItem(GoodsPath);
    const auto *Carried = Study.Give(*Player, GoodsPath, Given);
    if (!Test.TestTrue(TEXT("an open stall and metal to trade"), Goods && Carried)) return;
    constexpr int32 Purse = 5000;
    Player->GrantCurrencyOfDefinition(Goods->GetTerms().CurrencyItemDefinition, Purse);
    const int32 Offered = Goods->GetItemCount(Metal);
    const auto FindShelf = [&] {
        return Goods->GetAllSlots().IndexOfByPredicate([Metal](const auto &Row) {
            return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemDefinition() == Metal;
        });
    };
    const auto CheckCounts = [&](const TCHAR *What, int32 Bagged) {
        Test.TestTrue(What, Bag->GetItemCount(Metal) == Bagged && Goods->GetItemCount(Metal) == Offered + Given - Bagged);
    };

    for (int32 Sale = 1; Sale <= 2; ++Sale) {
        Goods->Server_ExecuteSell(Player, Bag, Carried->GetSlot(), Sold);
        CheckCounts(TEXT("metal sold joins the metal on the shelf"), Given - Sale * Sold);
    }
    const int32 Kept = Given - 2 * Sold;
    Goods->Server_ExecuteBuy(Player, FindShelf(), 1);
    CheckCounts(TEXT("part of a stack joins the metal in the bag"), Kept + 1);
    for (int32 Shelf = FindShelf(); Shelf != INDEX_NONE; Shelf = FindShelf()) {
        const int32 Before = Bag->GetItemCount(Metal);
        Goods->Server_ExecuteBuy(Player, Shelf, Goods->GetItem(Shelf)->GetStacks());
        if (!Test.TestTrue(TEXT("so does the last of it"), Bag->GetItemCount(Metal) > Before)) return;
    }
    CheckCounts(TEXT("nothing is lost or doubled"), Offered + Given);

    Goods->Server_ExecuteSell(Player, Bag, Carried->GetSlot(), Sold);
    const int32 Shelf = FindShelf();
    if (!Test.TestTrue(TEXT("metal to buy back"), Shelf != INDEX_NONE)) return;
    Goods->Server_ExecuteBuyback(Player, Goods->GetItem(Shelf));
    CheckCounts(TEXT("metal bought back joins the rest"), Offered + Given);

    auto *Friend = Study.Join(8);
    auto *Pocket = Friend->GetInventoryView()[0];
    if (!Test.TestNotNull(TEXT("a friend with metal"), Study.Give(*Friend, GoodsPath, 1))) return;
    Bag->TransferAllTakeableItemsToInventory(Pocket, Metal->ItemType);
    Test.TestTrue(TEXT("handing over everything keeps every piece"),
        !Bag->GetItemCount(Metal) && Pocket->GetItemCount(Metal) == Offered + Given + 1);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStoneRecoveryTest, "Mythic.Itemization.Vendor.StoneRecovery",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStoneRecoveryTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckStoneRecovery));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorStoresTest, "Mythic.Itemization.Vendor.Stores",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorStoresTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckStores));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorStallTest, "Mythic.Itemization.Vendor.Stall",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorStallTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckStall));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorNpcCustomerTest, "Mythic.Itemization.Vendor.NpcCustomer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorNpcCustomerTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckNpcCustomer));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorSalesTest, "Mythic.Itemization.Vendor.Sales",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorSalesTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckSales));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicVendorStackTest, "Mythic.Itemization.Vendor.JoinsStacks",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicVendorStackTest::RunTest(const FString &) {
    auto Study = MakeShared<FStorageStudy>(*this);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, &CheckStacks));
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
