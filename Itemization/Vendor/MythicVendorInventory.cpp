#include "Itemization/Vendor/MythicVendorInventory.h"

#include "Algo/AllOf.h"
#include "Engine/World.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicCurrency.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "GAS/MythicCombatComponent.h"
#include "Net/UnrealNetwork.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/Trading/MythicTags_Trading.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Utility/MythicArchive.h"
#include "GAS/MythicEventComponent.h"
#include "Stats/MythicTags_Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicVendorInventory)

namespace {
    int32 SumPlayerCurrency(AMythicPlayerController *Player) {
        return Player ? Player->GetCarriedCurrency() : 0;
    }

    /** What a player carries in one slot, as a trade sees it. */
    TOptional<FMythicCarriedStack> FindStack(const FMythicParticipant &User, const AMythicPlayerController &Player,
        const UMythicInventoryComponent *Pack, int32 Slot) {
        if (!Pack || Slot < 0 || Slot >= Pack->GetNumSlots()) return {};
        for (const auto *Inventory : Player.GetInventoryView()) {
            if (Inventory == Pack) return User.FindCarried([Slot](const FMythicCarriedStack &Stack) { return Stack.Index == Slot; });
            if (Inventory) Slot += Inventory->GetNumSlots();
        }
        return {};
    }
}

void UMythicVendorInventory::Staff(const FMythicVendorTerms &InTerms, const FMythicEntityId &InKeeper, const FMythicFactionId &InFaction) {
    Terms = InTerms;
    Keeper = InKeeper;
    Faction = InFaction;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Terms, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Faction, this);
    PostPrices();
}

void UMythicVendorInventory::BeginPlay() {
    Super::BeginPlay();
    auto *Living = GetOwner()->HasAuthority() ? GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (Living) Living->OnWorldSimCommitted.AddUObject(this, &ThisClass::PostPrices);
}

void UMythicVendorInventory::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) Living->OnWorldSimCommitted.RemoveAll(this);
    Super::EndPlay(EndPlayReason);
}

void UMythicVendorInventory::PostPrices() {
    const auto Now = FMythicVendorPricing::FindScarcity(*GetWorld(), FindSupplier());
    if (Algo::AllOf(MythicResources::All, [&](EMythicResourceType Resource) { return Now.GetResource(Resource) == Scarcity.GetResource(Resource); })) return;
    Scarcity = Now;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Scarcity, this);
    OnRep_Prices();
}

void UMythicVendorInventory::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Terms, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Faction, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Scarcity, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Sold, Params);
}

bool UMythicVendorInventory::IsTrading(const AMythicPlayerController *Player) const {
    return Player && Player->CanUseOpenContainer(this) && MythicCurrency::ResolveEntityId(Player) != Keeper;
}

TUniquePtr<FMythicParticipant> UMythicVendorInventory::Serve(const AMythicPlayerController *Player) const {
    return IsTrading(Player) ? FMythicParticipant::Find(*GetWorld(), MythicCurrency::ResolveEntityId(Player)) : nullptr;
}

float UMythicVendorInventory::EnforceBuyAboveSellRate(float EffBuyMultiplier, float EffSellRate) {
    return FMath::Max(EffBuyMultiplier, FMath::Clamp(EffSellRate, 0.0f, 1.0f));
}

bool UMythicVendorInventory::TradeConsumesWholeStack(int32 PlanQuantity, int32 AvailableStacks) {
    return PlanQuantity > 0 && AvailableStacks > 0 && PlanQuantity >= AvailableStacks;
}

float UMythicVendorInventory::ComputeTradingXpReward(float XpPerCoin, int32 Coins, int32 TraderLevel, int32 NoGainAtOrAboveLevel) {
    if (XpPerCoin <= 0.0f || Coins <= 0) {
        return 0.0f;
    }
    if (NoGainAtOrAboveLevel > 0 && TraderLevel >= NoGainAtOrAboveLevel) {
        return 0.0f;
    }
    return XpPerCoin * (float)Coins;
}

void UMythicVendorInventory::RecordTrade(FMythicParticipant &Trader, int32 Coins) {
    Trader.RememberTrade(Keeper, Faction);
    if (!Terms.TradingProficiency) return;
    const float Experience = ComputeTradingXpReward(Terms.TradingXpPerCoin, Coins, Trader.GetLevel(Terms.TradingProficiency),
        Terms.TradingXpNoGainAtOrAboveLevel);
    if (Experience > 0.f) Trader.Learn(Terms.TradingProficiency, Experience);
}

void UMythicVendorInventory::BookRecovery(const AMythicPlayerController &Customer, int32 Fee) {
    if (Customer.HasAuthority() && Fee > 0) {
        Book(MythicCurrency::ResolveEntityId(&Customer), TAG_TRADING_CHOICE_RECOVER, nullptr, 0, Fee);
    }
}

void UMythicVendorInventory::Book(const FMythicEntityId &Customer, const FGameplayTag &Act, const UItemDefinition *Goods, int32 Pieces, int32 Coins) {
    auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !MythicStores::IsOutsider(*Living, Faction, Customer)) return;
    const FMythicWorldCause Cause{Customer, Act, Faction, GetLocation()};
    if (Goods) MythicStores::MoveGoods(*Living, Faction, *Goods, Pieces, Cause);
    MythicStores::MoveCoins(*Living, Faction, Coins, Cause);
    PostPrices();
}

float UMythicVendorInventory::ComputeHagglingBuyMultiplier(int32 TraderLevel, float DiscountPerLevel, float MinMultiplier) {
    if (TraderLevel <= 0 || DiscountPerLevel <= 0.0f) {
        return 1.0f;
    }
    const float Floor = FMath::Clamp(MinMultiplier, 0.0f, 1.0f);
    return FMath::Clamp(1.0f - static_cast<float>(TraderLevel) * DiscountPerLevel, Floor, 1.0f);
}

float UMythicVendorInventory::ComputeHagglingSellMultiplier(int32 TraderLevel, float BonusPerLevel, float MaxMultiplier) {
    if (TraderLevel <= 0 || BonusPerLevel <= 0.0f) {
        return 1.0f;
    }
    const float Ceiling = FMath::Max(MaxMultiplier, 1.0f);
    return FMath::Clamp(1.0f + static_cast<float>(TraderLevel) * BonusPerLevel, 1.0f, Ceiling);
}

int32 UMythicVendorInventory::ApplyContrabandPremium(int32 Payout, float Premium) {
    if (Payout <= 0) {
        return FMath::Max(Payout, 0);
    }
    return FMath::Max(FMath::RoundToInt(static_cast<float>(Payout) * FMath::Max(Premium, 1.0f)), 0);
}

void UMythicVendorInventory::RecordContrabandSale(FMythicParticipant &Seller, int32 Units) {
    Seller.Record(STAT_TRADE_CONTRABAND_SOLD, Units);
    auto *Actions = GetWorld()->GetSubsystem<UMythicActionEventSubsystem>();
    if (!Actions) return;
    FMythicActionEvent Sale;
    Sale.Perpetrator = MythicCurrency::ResolveActorForEntity(GetWorld(), Seller.GetId());
    Sale.PerpetratorId = Seller.GetId();
    Sale.IncidentLocation = Seller.GetLocation();
    Sale.ActionTag = TAG_TRADING_ACTION_CONTRABAND;
    Sale.CategoryFlags = EMythicEventCategory::Crime | EMythicEventCategory::Trade;
    Sale.Significance = GetDefault<UMythicWorldSimulationSettings>()->Trading.ContrabandCrimeSignificance;
    Sale.MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Authority)] = -0.5f;
    Sale.MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Loyalty)] = -0.2f;
    Actions->SubmitAction(Sale);
}

FMythicPatron UMythicVendorInventory::FindPatron(const AMythicPlayerController *Player) const {
    const auto *State = Player ? Player->GetPlayerState<AMythicPlayerState>() : nullptr;
    int32 TradingLevel = 0;
    if (const auto *Skills = Player ? Player->GetProficiencyComponent() : nullptr) {
        Skills->TryGetLevelForDefinition(Terms.TradingProficiency, TradingLevel);
    }
    return State ? FMythicPatron::Of(State->GetReputation()->GetWord(Faction), TradingLevel) : FMythicPatron();
}

float UMythicVendorInventory::CountSold(const FGameplayTag &Type) const {
    const auto *Row = Sold.FindByPredicate([&Type](const FMythicSoldGoods &Goods) { return Goods.Type == Type; });
    if (!Row) return 0.f;
    const double Elapsed = FMath::Max(UMythicClockSubsystem::Now(*GetWorld()) - Row->Time, 0.);
    return Row->Units * FMath::Pow(0.5f, static_cast<float>(Elapsed) / FMath::Max(Terms.SellPressureHalfLifeSeconds, 1.f));
}

void UMythicVendorInventory::RecordSold(const FGameplayTag &Type, int32 Units) {
    if (Terms.SellPressurePerUnit <= 0.f || Units <= 0 || !Type.IsValid()) return;
    const float Total = CountSold(Type) + Units;
    auto *Row = Sold.FindByPredicate([&Type](const FMythicSoldGoods &Goods) { return Goods.Type == Type; });
    if (!Row) Row = &Sold.AddDefaulted_GetRef();
    *Row = {Type, Total, UMythicClockSubsystem::Now(*GetWorld())};
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Sold, this);
}

void UMythicVendorInventory::SetBuyPriceMultiplier(float Multiplier) {
    Terms.BuyPriceMultiplier = Multiplier;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Terms, this);
    OnRep_Prices();
}

void UMythicVendorInventory::OnRep_Prices() {
    // No slot changed, but the prices did.
    OnSlotUpdated.Broadcast(INDEX_NONE);
}

int32 UMythicVendorInventory::GetBuyPriceForSlot(int32 StockSlotIndex, int32 Quantity, const FMythicPatron &Patron) const {
    const auto &Shelf = GetAllSlots();
    return GetBuyPriceForItem(Shelf.IsValidIndex(StockSlotIndex) ? Shelf[StockSlotIndex].SlottedItemInstance.Get() : nullptr, Quantity, Patron);
}

int32 UMythicVendorInventory::GetBuyPriceForItem(const UMythicItemInstance *Item, int32 Quantity, const FMythicPatron &Patron) const {
    const UItemDefinition *Def = Item ? Item->GetItemDefinition() : nullptr;
    // Nobody pays coins for coins.
    if (!Def || Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) return 0;
    return MythicCurrency::ComputeBuyPrice(Def->Value, Quantity, GetPricing().FindBuyMultiplier(Patron, Def));
}

int32 UMythicVendorInventory::GetSalePriceForItem(const UMythicItemInstance *Item, int32 Quantity, const FMythicPatron &Patron) const {
    const UItemDefinition *Def = Item ? Item->GetItemDefinition() : nullptr;
    if (!Def || Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY) || !ResolveCurrencyItemDefinition()) return 0;
    const auto Pricing = GetPricing();
    const bool bContraband = Pricing.IsContraband(*Def);
    if (bContraband && !Terms.bBlackMarket) return 0;
    const int32 Payout = MythicCurrency::ComputeSalePrice(Def->Value, Quantity, Pricing.FindSellRate(Patron, Def, CountSold(Def->ItemType)));
    return bContraband ? ApplyContrabandPremium(Payout, Terms.ContrabandPremium) : Payout;
}

bool UMythicVendorInventory::Begin(FMythicParticipant &User, const FMythicActionChoice &Choice) {
    if (User.GetId() == Keeper) return false;
    if (Choice.Way == TAG_TRADING_CHOICE_BUY) {
        const int32 Slot = GetAllSlots().IndexOfByPredicate([&Choice](const FMythicInventorySlotEntry &Row) {
            return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemDefinition()->GetFName() == Choice.Goods;
        });
        const auto *Item = Slot == INDEX_NONE ? nullptr : GetItem(Slot);
        return Item && Buy(User, Slot, User.CountWanted(*Item->GetItemDefinition(), Item->GetStacks())).Quantity > 0;
    }
    const bool bSells = Choice.Way == TAG_TRADING_CHOICE_SELL;
    TArray<FMythicCarriedStack> Stacks;
    User.VisitCarried([&](const FMythicCarriedStack &Stack) {
        if (Stack.Definition->GetFName() == Choice.Goods && !(bSells && Stack.bWorn)) Stacks.Add(Stack);
        return true;
    });
    bool bTraded = false;
    for (const auto &Stack : Stacks) bTraded |= (bSells ? Sell(User, Stack, Stack.Quantity) : Repair(User, Stack)).Quantity > 0;
    return bTraded;
}

FMythicTradePlan UMythicVendorInventory::Buy(FMythicParticipant &Buyer, int32 StockSlotIndex, int32 Quantity) {
    FMythicTradePlan Reject;
    auto *StockItem = GetItem(StockSlotIndex);
    const auto Pricing = GetPricing();
    const auto *Coin = Pricing.FindCoin();
    if (!StockItem || !Coin) {
        Reject.Result = EMythicTradeResult::OutOfStock;
        return Reject;
    }
    const auto &Def = *StockItem->GetItemDefinition();
    const auto Plan = MythicTrade::PlanBuy(Quantity, Def.Value, Pricing.FindBuyMultiplier(Pricing.FindPatron(Buyer), &Def), StockItem->GetStacks(),
        FMythicVendorPricing::CountCoins(Buyer, *Coin), Buyer.HasRoom(Def));
    if (Plan.Quantity <= 0) return Plan;

    const bool bWhole = TradeConsumesWholeStack(Plan.Quantity, StockItem->GetStacks());
    auto *Goods = bWhole ? ReleaseFromSlot(StockSlotIndex) : StockItem->CloneForStackSplit(&Buyer.GetItemOwner(), Plan.Quantity);
    if (!Goods) return Reject;
    if (!Buyer.Pay(*Coin, Plan.TotalPrice)) {
        if (bWhole) SetItemInSlot(StockSlotIndex, Goods);
        else Goods->Destroy();
        Reject.Result = EMythicTradeResult::InsufficientFunds;
        return Reject;
    }
    if (!bWhole) ServerRemoveItem(StockItem, Plan.Quantity);
    Buyer.Accept(*Goods);
    RecordTrade(Buyer, Plan.TotalPrice);
    Book(Buyer.GetId(), TAG_TRADING_CHOICE_BUY, &Def, -Plan.Quantity, Plan.TotalPrice);
    return Plan;
}

FMythicTradePlan UMythicVendorInventory::Sell(FMythicParticipant &Seller, const FMythicCarriedStack &Stack, int32 Quantity) {
    FMythicTradePlan Reject;
    const auto &Def = *Stack.Definition;
    const auto Pricing = GetPricing();
    const bool bContraband = Pricing.IsContraband(Def);
    if (bContraband && !Terms.bBlackMarket) {
        Reject.Result = EMythicTradeResult::NotSellable;
        return Reject;
    }
    if (Pricing.KnowsAsStolen(Stack)) {
        Reject.Result = EMythicTradeResult::Stolen;
        return Reject;
    }
    auto *Coin = Pricing.FindCoin();
    const auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    const int32 Purse = Living ? MythicStores::FindPurse(*Living, Faction, Seller.GetId()) : MAX_int32;
    auto Plan = MythicTrade::PlanSell(Quantity, Stack.Quantity, Def.Value,
        Pricing.FindSellRate(Pricing.FindPatron(Seller), &Def, CountSold(Def.ItemType)), Coin != nullptr, true,
        Def.ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY), bContraband ? FMath::FloorToInt(Purse / FMath::Max(Terms.ContrabandPremium, 1.f)) : Purse);
    if (Plan.Quantity <= 0) return Plan;
    if (bContraband) Plan.TotalPrice = ApplyContrabandPremium(Plan.TotalPrice, Terms.ContrabandPremium);

    auto *Goods = Seller.GiveUp(Stack, Plan.Quantity);
    if (!Goods) return Reject;
    Goods->SetOwner(this);
    if (Terms.bAbsorbSoldItems && CanAcceptItemType(Def.ItemType)) AddToAnySlot(Goods);
    // Goods that joined a stack on the shelf are gone by now.
    if (IsValid(Goods)) {
        if (Goods->GetInventoryComponent() == this) RecordBuyback(*Goods, Plan.TotalPrice);
        else Goods->Destroy();
    }
    Seller.Earn(*Coin, Plan.TotalPrice);
    RecordTrade(Seller, Plan.TotalPrice);
    Book(Seller.GetId(), TAG_TRADING_CHOICE_SELL, &Def, Plan.Quantity, -Plan.TotalPrice);
    RecordSold(Def.ItemType, Plan.Quantity);
    if (bContraband) RecordContrabandSale(Seller, Plan.Quantity);
    return Plan;
}

FMythicTradePlan UMythicVendorInventory::Repair(FMythicParticipant &Payer, const FMythicCarriedStack &Gear) {
    FMythicTradePlan Reject;
    const auto *Coin = ResolveCurrencyItemDefinition();
    if (!Coin || !Terms.bCanRepair || Gear.MaxCondition <= 0) {
        Reject.Result = EMythicTradeResult::NothingToRepair;
        return Reject;
    }
    const auto Plan = MythicTrade::PlanRepair(Gear.Condition, Gear.MaxCondition, Gear.Definition->Value, Terms.RepairCostFraction,
        FMythicVendorPricing::CountCoins(Payer, *Coin));
    if (Plan.Result != EMythicTradeResult::Success) return Plan;
    if (!Payer.Pay(*Coin, Plan.TotalPrice)) {
        Reject.Result = EMythicTradeResult::InsufficientFunds;
        return Reject;
    }
    Payer.Mend(Gear, Plan.Quantity);
    Book(Payer.GetId(), TAG_TRADING_CHOICE_REPAIR, nullptr, 0, Plan.TotalPrice);
    return Plan;
}

bool UMythicVendorInventory::MatchesOffer(const AMythicPlayerController &Player, const FMythicVendorOffer &Offer,
                                         bool bPurchase) const {
    if (!Offer.IsComplete() || Player.GetOpenContainer() != this || Player.GetContainerVisit().Number != Offer.Visit) return false;
    const auto &Source = Offer.Source;
    auto *Inventory = Source.Inventory.Get();
    if (!IsValid(Inventory)) return false;
    if (bPurchase ? Inventory != this : !Player.GetInventoryView().Contains(Inventory)) return false;
    const auto *Item = Inventory->GetItem(Source.SlotIndex);
    if (!IsValid(Item) || Item != Source.ExpectedItem || Item->GetStacks() != Source.ExpectedQuantity) return false;
    const auto Patron = FindPatron(&Player);
    return Offer.Gold == (bPurchase ? GetBuyPriceForItem(Item, Offer.Quantity, Patron)
                                    : GetSalePriceForItem(Item, Offer.Quantity, Patron));
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteBuy(AMythicPlayerController *Buyer, int32 StockSlotIndex, int32 Quantity) {
    const auto User = Serve(Buyer);
    return User ? Buy(*User, StockSlotIndex, Quantity) : FMythicTradePlan();
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteSell(AMythicPlayerController *Seller, UMythicInventoryComponent *PlayerInventory,
                                                   int32 PlayerSlotIndex, int32 Quantity) {
    FMythicTradePlan Reject;
    const auto User = Serve(Seller);
    if (!User || !PlayerInventory) return Reject;
    const auto Stack = FindStack(*User, *Seller, PlayerInventory, PlayerSlotIndex);
    if (Stack && PlayerInventory->CanPlayerTakeFromSlot(PlayerSlotIndex)) return Sell(*User, *Stack, Quantity);
    Reject.Result = Stack ? EMythicTradeResult::NotSellable : EMythicTradeResult::OutOfStock;
    return Reject;
}

int32 UMythicVendorInventory::GetRepairCostForItem(UMythicItemInstance *Item) const {
    if (!Terms.bCanRepair || !Item) {
        return 0;
    }
    const UItemDefinition *Def = Item->GetItemDefinition();
    if (!Def) {
        return 0;
    }
    if (const UDurabilityFragment *Dura = Item->GetFragment<UDurabilityFragment>()) {
        return MythicCurrency::ComputeRepairCost(Dura->GetCurrentDurability(), Dura->GetMaxDurability(), Def->Value, Terms.RepairCostFraction);
    }
    return 0;
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteRepair(AMythicPlayerController *Payer, UMythicInventoryComponent *PlayerInventory, int32 PlayerSlotIndex) {
    FMythicTradePlan Reject;
    const auto User = Serve(Payer);
    if (!User) return Reject;
    const auto Gear = FindStack(*User, *Payer, PlayerInventory, PlayerSlotIndex);
    if (Gear) return Repair(*User, *Gear);
    Reject.Result = EMythicTradeResult::NothingToRepair;
    return Reject;
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteRepairAll(AMythicPlayerController *Payer, UMythicInventoryComponent *PlayerInventory) {
    FMythicTradePlan Reject;
    if (!IsTrading(Payer) || !PlayerInventory || !Terms.bCanRepair) {
        return Reject;
    }

    struct FRepairCandidate {
        const UDurabilityFragment *Dura = nullptr;
        int32 RestoreAmount = 0;
        int32 Cost = 0;
    };
    TArray<FRepairCandidate> Candidates;
    const int32 NumSlots = PlayerInventory->GetNumSlots();
    for (int32 i = 0; i < NumSlots; ++i) {
        UMythicItemInstance *Item = PlayerInventory->GetItem(i);
        if (!Item) {
            continue;
        }
        const UItemDefinition *Def = Item->GetItemDefinition();
        const UDurabilityFragment *Dura = Item->GetFragment<UDurabilityFragment>();
        if (!Def || !Dura) {
            continue;
        }
        if (Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) {
            continue;
        }
        const int32 Cur = Dura->GetCurrentDurability();
        const int32 Max = Dura->GetMaxDurability();
        if (Max <= 0 || Cur >= Max) {
            continue;
        }
        const int32 Cost = MythicCurrency::ComputeRepairCost(Cur, Max, Def->Value, Terms.RepairCostFraction);
        if (Cost <= 0) {
            continue;
        }
        Candidates.Add({Dura, Max - Cur, Cost});
    }
    if (Candidates.Num() == 0) {
        Reject.Result = EMythicTradeResult::NothingToRepair;
        return Reject;
    }

    Candidates.Sort([](const FRepairCandidate &A, const FRepairCandidate &B) { return A.Cost < B.Cost; });
    TArray<int32> CostsAscending;
    CostsAscending.Reserve(Candidates.Num());
    for (const FRepairCandidate &C : Candidates) {
        CostsAscending.Add(C.Cost);
    }
    const FMythicTradePlan Plan = MythicTrade::ComputeRepairAllPlan(CostsAscending, SumPlayerCurrency(Payer));
    if (Plan.Result != EMythicTradeResult::Success) {
        return Plan;
    }

    if (!Payer->TryChargeCurrency(Plan.TotalPrice)) {
        Reject.Result = EMythicTradeResult::InsufficientFunds;
        return Reject;
    }
    for (int32 i = 0; i < Plan.Quantity && i < Candidates.Num(); ++i) {
        const_cast<UDurabilityFragment *>(Candidates[i].Dura)->ServerRepair(Candidates[i].RestoreAmount);
    }
    Book(MythicCurrency::ResolveEntityId(Payer), TAG_TRADING_CHOICE_REPAIR, nullptr, 0, Plan.TotalPrice);
    return Plan;
}

int32 UMythicVendorInventory::GetBuybackPrice(const UMythicItemInstance *Item) const {
    if (!IsValid(Item) || Item->GetInventoryComponent() != this) return 0;
    const auto *Offer = Buybacks.FindByPredicate([Item](const FBuyback &Row) { return Row.Item == Item->GetItemInstanceGuid(); });
    return Offer ? FMath::CeilToInt(Offer->PricePaid * FMath::Max(1.f, Terms.BuybackPriceMultiplier)) : 0;
}

void UMythicVendorInventory::RecordBuyback(const UMythicItemInstance &Item, int32 PricePaid) {
    Buybacks.RemoveAll([this](const FBuyback &Row) {
        return !GetAllSlots().ContainsByPredicate([&Row](const FMythicInventorySlotEntry &Slot) {
            return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == Row.Item;
        });
    });
    Buybacks.Add({Item.GetItemInstanceGuid(), PricePaid});
    const int32 Excess = Buybacks.Num() - FMath::Max(1, Terms.BuybackCapacity);
    if (Excess > 0) Buybacks.RemoveAt(0, Excess);
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteBuyback(AMythicPlayerController *Buyer, UMythicItemInstance *Item) {
    FMythicTradePlan Reject;
    if (!IsTrading(Buyer)) {
        return Reject;
    }
    const int32 Price = GetBuybackPrice(Item);
    if (Price <= 0) {
        Reject.Result = EMythicTradeResult::OutOfStock;
        return Reject;
    }
    UMythicInventoryComponent *Target = nullptr;
    for (UMythicInventoryComponent *Inv : Buyer->GetInventoryView()) {
        if (Inv && Inv->CanAcceptItemType(Item->GetItemDefinition()->ItemType)) {
            Target = Inv;
            break;
        }
    }
    if (!Target) {
        Reject.Result = EMythicTradeResult::NoRoom;
        return Reject;
    }
    if (!Buyer->TryChargeCurrency(Price)) {
        Reject.Result = EMythicTradeResult::InsufficientFunds;
        return Reject;
    }

    FMythicTradePlan Plan;
    Plan.Result = EMythicTradeResult::Success;
    Plan.Quantity = Item->GetStacks();
    Plan.TotalPrice = Price;
    Book(MythicCurrency::ResolveEntityId(Buyer), TAG_TRADING_CHOICE_BUY, Item->GetItemDefinition(), -Plan.Quantity, Price);
    Target->AddItem(ReleaseFromSlot(Item->GetSlot()), Buyer);
    return Plan;
}

void UMythicVendorInventory::SerializeMemory(FArchive &Ar) {
    MythicArchive::VisitRows(Ar, Buybacks, sizeof(FGuid) + sizeof(int32), [&Ar](FBuyback &Row) {
        Ar << Row.Item << Row.PricePaid;
        if (Row.PricePaid < 0) Ar.SetError();
    });
    // The shortest name is its length alone.
    MythicArchive::VisitRows(Ar, Sold, sizeof(int32) + sizeof(float) + sizeof(double), [&Ar](FMythicSoldGoods &Row) {
        Ar << Row.Type << Row.Units << Row.Time;
        if (!FMath::IsFinite(Row.Units) || Row.Units < 0.f || !FMath::IsFinite(Row.Time)) Ar.SetError();
    });
}
