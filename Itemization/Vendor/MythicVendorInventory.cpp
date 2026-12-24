#include "Itemization/Vendor/MythicVendorInventory.h"

#include "Engine/World.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicCurrency.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "GAS/MythicCombatComponent.h"
#include "Net/UnrealNetwork.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "World/Trading/MythicTags_Trading.h"
#include "World/Trading/MythicTradeContractTypes.h"
#include "Itemization/MythicLootSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Utility/MythicArchive.h"
#include "GAS/MythicEventComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicVendorInventory)

namespace {
    int32 SumPlayerCurrency(AMythicPlayerController *Player) {
        return Player ? Player->GetCarriedCurrency() : 0;
    }
}

UItemDefinition *UMythicVendorInventory::ResolveCurrencyItemDefinition() const {
    if (Terms.CurrencyItemDefinition) {
        return Terms.CurrencyItemDefinition;
    }
    const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>();
    return Settings ? Settings->GetCurrencyItemDefinition() : nullptr;
}

void UMythicVendorInventory::Staff(const FMythicVendorTerms &InTerms, const FMythicEntityId &InKeeper, const FMythicFactionId &InFaction) {
    Terms = InTerms;
    Keeper = InKeeper;
    Faction = InFaction;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Terms, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicVendorInventory, Faction, this);
}

void UMythicVendorInventory::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Terms, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Faction, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicVendorInventory, Sold, Params);
}

bool UMythicVendorInventory::IsTrading(const AMythicPlayerController *Player) const {
    return Player && Player->CanUseOpenContainer(this);
}

float UMythicVendorInventory::ComputeReputationAdjustedMultiplier(float BaseMultiplier, EMythicStandingTier Tier, float HostileMult, float NeutralMult, float FriendlyMult) {
    float TierMult;
    switch (Tier) {
    case EMythicStandingTier::Hostile:
        TierMult = HostileMult;
        break;
    case EMythicStandingTier::Friendly:
        TierMult = FriendlyMult;
        break;
    case EMythicStandingTier::Neutral:
    default:
        TierMult = NeutralMult;
        break;
    }
    return BaseMultiplier * FMath::Max(0.0f, TierMult);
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

int32 UMythicVendorInventory::ResolveTraderLevel(AMythicPlayerController *Trader) const {
    const auto *Proficiencies = Trader ? Trader->GetProficiencyComponent() : nullptr;
    int32 Level = 0;
    if (Proficiencies) Proficiencies->TryGetLevelForDefinition(Terms.TradingProficiency, Level);
    return Level;
}

void UMythicVendorInventory::RecordTrade(AMythicPlayerController *Trader, int32 Coins) {
    auto *State = Trader->GetPlayerState<AMythicPlayerState>();
    const auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Factions = Living ? Living->GetFactionDatabase() : nullptr;
    FMythicFactionData Allegiance;
    if (auto *Relations = State ? State->GetAcquaintanceComponent() : nullptr;
        Relations && Factions && Factions->GetFaction(Faction, Allegiance)) {
        Relations->ServerRecordInteraction(Keeper, Allegiance.FactionTag, EMythicNpcInteraction::Traded);
    }
    if (!Terms.TradingProficiency || Coins <= 0) {
        return;
    }
    UProficiencyComponent *Prof = Trader->GetProficiencyComponent();
    if (!Prof) {
        return;
    }
    const int32 TraderLevel = ResolveTraderLevel(Trader);
    const float Xp = ComputeTradingXpReward(Terms.TradingXpPerCoin, Coins, TraderLevel, Terms.TradingXpNoGainAtOrAboveLevel);
    if (Xp > 0.0f) {
        Prof->GrantProficiencyXP(Terms.TradingProficiency, Xp);
    }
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

bool UMythicVendorInventory::IsContrabandItem(const UItemDefinition *Def) const {
    if (!Def || Terms.BannedItemTags.IsEmpty()) {
        return false;
    }
    return Def->ItemType.MatchesAny(Terms.BannedItemTags);
}

int32 UMythicVendorInventory::ApplyContrabandPremium(int32 Payout, float Premium) {
    if (Payout <= 0) {
        return FMath::Max(Payout, 0);
    }
    return FMath::Max(FMath::RoundToInt(static_cast<float>(Payout) * FMath::Max(Premium, 1.0f)), 0);
}

void UMythicVendorInventory::RecordContrabandSale(AMythicPlayerController *Seller, int32 Units) {
    if (!Seller || Units <= 0) {
        return;
    }
    AMythicPlayerState *PS = Seller->GetPlayerState<AMythicPlayerState>();

    if (PS) {
        if (UMythicStatLedgerComponent *Ledger = PS->GetStatLedgerComponent()) {
            Ledger->RecordStat(STAT_TRADE_CONTRABAND_SOLD, Units);
        }
    }

    UWorld *World = GetWorld();
    UMythicActionEventSubsystem *ActionSub = World ? World->GetSubsystem<UMythicActionEventSubsystem>() : nullptr;
    if (!ActionSub) {
        return;
    }
    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    FMythicActionEvent Sale;
    Sale.Perpetrator = Seller->GetPawn();
    Sale.ActionTag = TAG_TRADING_ACTION_CONTRABAND;
    Sale.CategoryFlags = EMythicEventCategory::Crime | EMythicEventCategory::Trade;
    Sale.Significance = Sim ? Sim->Trading.ContrabandCrimeSignificance : 0.4f;
    Sale.MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Authority)] = -0.5f;
    Sale.MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Loyalty)] = -0.2f;
    if (PS) {
        Sale.PerpPlayerKey = PS->GetCanonicalPlayerKey();
    }
    ActionSub->SubmitAction(Sale);
}

bool UMythicVendorInventory::HasReputationPricing() const {
    if (!Faction.IsValid()) {
        return false;
    }
    const FVendorReputationPricing &P = Terms.ReputationPricing;
    return P.HostileBuyMultiplier != 1.0f || P.FriendlyBuyMultiplier != 1.0f
        || P.HostileSellMultiplier != 1.0f || P.FriendlySellMultiplier != 1.0f;
}

EMythicStandingTier UMythicVendorInventory::ResolvePatronTier(AMythicPlayerController *Patron) const {
    if (!Patron || !Faction.IsValid()) {
        return EMythicStandingTier::Neutral;
    }
    const AMythicPlayerState *PS = Patron->GetPlayerState<AMythicPlayerState>();
    const UMythicFactionStandingComponent *Standing = PS ? PS->GetFactionStanding() : nullptr;
    if (!Standing) {
        return EMythicStandingTier::Neutral;
    }
    return Standing->TierForStanding(Standing->GetStanding(Faction));
}

float UMythicVendorInventory::ResolveScarcityMultiplier(const UItemDefinition *Def) const {
    if (!Def || Terms.EconomyParams.Elasticity <= 0.0f || Terms.ItemAxisMap.Num() == 0 || !Faction.IsValid()) {
        return 1.0f;
    }
    FGameplayTagContainer TypeTags;
    TypeTags.AddTag(Def->ItemType);
    const TOptional<EMythicResourceType> Resource = FMythicEconomyPricing::ResourceForItem(TypeTags, Terms.ItemAxisMap);
    if (!Resource.IsSet()) {
        return 1.0f;
    }

    const UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
    const UMythicFactionDatabase *FDB = LWS ? LWS->GetFactionDatabase() : nullptr;
    if (!FDB) {
        return 1.0f;
    }
    FMythicFactionData FData;
    if (!FDB->GetFaction(Faction, FData) || !FData.bHasEconomy) {
        return 1.0f;
    }
    return FMythicEconomyPricing::ComputeScarcityMultiplier(
        FData.Reserves.GetResource(*Resource), FData.Demand.GetResource(*Resource), FData.Prices.GetResource(*Resource), *Resource, Terms.EconomyParams);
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

float UMythicVendorInventory::ResolveEffectiveBuyMultiplier(AMythicPlayerController *Buyer, const UItemDefinition *Def) const {
    const EMythicStandingTier Tier = ResolvePatronTier(Buyer);
    const float Scarcity = ResolveScarcityMultiplier(Def);
    const int32 TraderLevel = (Terms.HagglingBuyDiscountPerLevel > 0.0f || Terms.HagglingSellBonusPerLevel > 0.0f) ? ResolveTraderLevel(Buyer) : 0;
    const float HaggleBuy = ComputeHagglingBuyMultiplier(TraderLevel, Terms.HagglingBuyDiscountPerLevel);
    const float HaggleSell = ComputeHagglingSellMultiplier(TraderLevel, Terms.HagglingSellBonusPerLevel);
    const float EffBuy = ComputeReputationAdjustedMultiplier(Terms.BuyPriceMultiplier, Tier,
        Terms.ReputationPricing.HostileBuyMultiplier, Terms.ReputationPricing.NeutralBuyMultiplier, Terms.ReputationPricing.FriendlyBuyMultiplier) * Scarcity * HaggleBuy;
    const float EffSell = ComputeReputationAdjustedMultiplier(Terms.SellRate, Tier,
        Terms.ReputationPricing.HostileSellMultiplier, Terms.ReputationPricing.NeutralSellMultiplier, Terms.ReputationPricing.FriendlySellMultiplier) * Scarcity * HaggleSell;
    return EnforceBuyAboveSellRate(EffBuy, EffSell);
}

float UMythicVendorInventory::ResolveEffectiveSellRate(AMythicPlayerController *Seller, const UItemDefinition *Def) const {
    float EffSell = ComputeReputationAdjustedMultiplier(Terms.SellRate, ResolvePatronTier(Seller),
        Terms.ReputationPricing.HostileSellMultiplier, Terms.ReputationPricing.NeutralSellMultiplier, Terms.ReputationPricing.FriendlySellMultiplier);
    EffSell *= ResolveScarcityMultiplier(Def);
    if (Terms.HagglingSellBonusPerLevel > 0.0f) {
        EffSell *= ComputeHagglingSellMultiplier(ResolveTraderLevel(Seller), Terms.HagglingSellBonusPerLevel);
    }
    if (Def) {
        const float DumpedUnits = CountSold(Def->ItemType);
        EffSell = FMythicEconomyPricing::ApplyLocalSellPressure(EffSell, DumpedUnits, Terms.SellPressurePerUnit, Terms.SellPressureFloorMult);
    }
    return EffSell;
}

int32 UMythicVendorInventory::GetBuyPriceForSlot(int32 StockSlotIndex, int32 Quantity, AMythicPlayerController *Buyer) const {
    const auto &Shelf = GetAllSlots();
    return GetBuyPriceForItem(Shelf.IsValidIndex(StockSlotIndex) ? Shelf[StockSlotIndex].SlottedItemInstance.Get() : nullptr, Quantity, Buyer);
}

int32 UMythicVendorInventory::GetBuyPriceForItem(const UMythicItemInstance *Item, int32 Quantity, AMythicPlayerController *Buyer) const {
    const UItemDefinition *Def = Item ? Item->GetItemDefinition() : nullptr;
    // Nobody pays coins for coins.
    if (!Def || Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) return 0;
    return MythicCurrency::ComputeBuyPrice(Def->Value, Quantity, ResolveEffectiveBuyMultiplier(Buyer, Def));
}

int32 UMythicVendorInventory::GetSalePriceForItem(const UMythicItemInstance *Item, int32 Quantity, AMythicPlayerController *Seller) const {
    if (!ResolveCurrencyItemDefinition() || !Item) {
        return 0;
    }
    if (const UItemDefinition *Def = Item->GetItemDefinition()) {
        return MythicCurrency::ComputeSalePrice(Def->Value, Quantity, ResolveEffectiveSellRate(Seller, Def));
    }
    return 0;
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteBuy(AMythicPlayerController *Buyer, int32 StockSlotIndex, int32 Quantity) {
    FMythicTradePlan Reject;
    if (!IsTrading(Buyer) || Quantity <= 0) {
        return Reject;
    }

    UMythicItemInstance *StockItem = GetItem(StockSlotIndex);
    if (!StockItem) {
        Reject.Result = EMythicTradeResult::OutOfStock;
        return Reject;
    }
    UItemDefinition *Def = StockItem->GetItemDefinition();
    if (!Def) {
        return Reject;
    }

    UMythicLootManagerSubsystem *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
    if (!Loot) {
        return Reject;
    }

    UMythicInventoryComponent *Target = nullptr;
    for (UMythicInventoryComponent *Inv : Buyer->GetInventoryView()) {
        if (Inv && Inv->CanAcceptItemType(Def->ItemType)) {
            Target = Inv;
            break;
        }
    }

    const float EffBuyMult = ResolveEffectiveBuyMultiplier(Buyer, Def);

    const FMythicTradePlan Plan = MythicTrade::PlanBuy(Quantity, Def->Value, EffBuyMult, StockItem->GetStacks(),
                                                       SumPlayerCurrency(Buyer), Target != nullptr);
    if (Plan.Quantity <= 0) {
        return Plan;
    }

    if (TradeConsumesWholeStack(Plan.Quantity, StockItem->GetStacks())) {
        UMythicItemInstance *Carried = ReleaseFromSlot(StockSlotIndex);
        if (!Carried) {
            return Reject;
        }
        if (!Buyer->TryChargeCurrency(Plan.TotalPrice)) {
            SetItemInSlot(StockSlotIndex, Carried);
            Reject.Result = EMythicTradeResult::InsufficientFunds;
            return Reject;
        }
        Target->AddItem(Carried, Buyer);
        RecordTrade(Buyer, Plan.TotalPrice);
        return Plan;
    }

    const int32 GoodsLevel = StockItem->GetItemLevel();
    const int32 StackCap = FMath::Max(1, Def->StackSizeMax);
    TArray<UMythicItemInstance *, TInlineAllocator<8>> Goods;
    auto DestroyGoods = [&Goods]() {
        for (UMythicItemInstance *Made : Goods) {
            if (Made) {
                Made->Destroy();
            }
        }
    };
    for (int32 ToMake = Plan.Quantity; ToMake > 0;) {
        const int32 Chunk = FMath::Min(ToMake, StackCap);
        UMythicItemInstance *G = Loot->Create(Def, Chunk, Buyer, GoodsLevel);
        if (!G) {
            DestroyGoods();
            return Reject;
        }
        Goods.Add(G);
        ToMake -= Chunk;
    }

    if (!Buyer->TryChargeCurrency(Plan.TotalPrice)) {
        DestroyGoods();
        Reject.Result = EMythicTradeResult::InsufficientFunds;
        return Reject;
    }

    ServerRemoveItem(StockItem, Plan.Quantity);
    for (UMythicItemInstance *G : Goods) {
        Target->AddItem(G, Buyer);
    }
    RecordTrade(Buyer, Plan.TotalPrice);
    return Plan;
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteSell(AMythicPlayerController *Seller, UMythicInventoryComponent *PlayerInventory,
                                                   int32 PlayerSlotIndex, int32 Quantity) {
    FMythicTradePlan Reject;
    if (!IsTrading(Seller) || !PlayerInventory || Quantity <= 0) {
        return Reject;
    }

    UMythicItemInstance *Item = PlayerInventory->GetItem(PlayerSlotIndex);
    if (!Item) {
        Reject.Result = EMythicTradeResult::OutOfStock;
        return Reject;
    }
    UItemDefinition *Def = Item->GetItemDefinition();
    if (!Def) {
        return Reject;
    }

    const bool bContraband = IsContrabandItem(Def);
    if (bContraband && !Terms.bBlackMarket) {
        Reject.Result = EMythicTradeResult::NotSellable;
        return Reject;
    }

    const float EffSellRate = ResolveEffectiveSellRate(Seller, Def);

    UItemDefinition *CurrencyDef = ResolveCurrencyItemDefinition();
    const bool bIsCurrency = Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY);
    FMythicTradePlan Plan = MythicTrade::PlanSell(Quantity, Item->GetStacks(), Def->Value, EffSellRate,
                                                  CurrencyDef != nullptr,
                                                  PlayerInventory->CanPlayerTakeFromSlot(PlayerSlotIndex), bIsCurrency);
    if (Plan.Quantity <= 0) {
        return Plan;
    }

    if (bContraband) {
        Plan.TotalPrice = ApplyContrabandPremium(Plan.TotalPrice, Terms.ContrabandPremium);
    }

    UMythicLootManagerSubsystem *Loot = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
    if (!Loot) {
        return Reject;
    }

    const bool bWholeStack = TradeConsumesWholeStack(Plan.Quantity, Item->GetStacks());
    const bool bAbsorbToStock = Terms.bAbsorbSoldItems && CanAcceptItemType(Def->ItemType);

    if (bWholeStack && bAbsorbToStock) {
        if (UMythicItemInstance *Goods = PlayerInventory->ReleaseFromSlot(PlayerSlotIndex)) {
            const int32 Added = AddToAnySlot(Goods);
            if (Added > 0 && IsValid(Goods) && Goods->GetInventoryComponent() == this) {
                RecordBuyback(*Goods, Plan.TotalPrice);
            }
            else if (Added <= 0 && IsValid(Goods)) {
                Goods->Destroy();
            }
        }
    }
    else {
        PlayerInventory->ServerRemoveItem(Item, Plan.Quantity);
        if (!bWholeStack && bAbsorbToStock) {
            if (UMythicItemInstance *StockGoods = Loot->Create(Def, Plan.Quantity, nullptr, 0)) {
                AddToAnySlot(StockGoods);
            }
        }
    }

    Seller->GrantCurrencyOfDefinition(CurrencyDef, Plan.TotalPrice);
    RecordTrade(Seller, Plan.TotalPrice);
    RecordSold(Def->ItemType, Plan.Quantity);
    if (bContraband) {
        RecordContrabandSale(Seller, Plan.Quantity);
    }
    return Plan;
}

FMythicTradePlan UMythicVendorInventory::Server_ExecuteDelivery(AMythicPlayerController *Deliverer, UMythicInventoryComponent *PlayerInventory,
                                                       int32 PlayerSlotIndex, int32 Quantity, const FGameplayTag &ContractItemTag,
                                                       EMythicResourceType ReserveAxis) {
    FMythicTradePlan Reject;
    if (!Terms.bAcceptsDeliveries || !IsTrading(Deliverer) || !PlayerInventory || Quantity <= 0 || !ContractItemTag.IsValid()) {
        return Reject;
    }

    UMythicItemInstance *Item = PlayerInventory->GetItem(PlayerSlotIndex);
    if (!Item) {
        Reject.Result = EMythicTradeResult::OutOfStock;
        return Reject;
    }
    UItemDefinition *Def = Item->GetItemDefinition();
    if (!Def) {
        return Reject;
    }
    if (!Def->ItemType.MatchesTag(ContractItemTag) || Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY) ||
        !PlayerInventory->CanPlayerTakeFromSlot(PlayerSlotIndex)) {
        Reject.Result = EMythicTradeResult::NotSellable;
        return Reject;
    }
    UItemDefinition *CurrencyDef = ResolveCurrencyItemDefinition();
    if (!CurrencyDef) {
        Reject.Result = EMythicTradeResult::VendorCannotPay;
        return Reject;
    }
    const int32 Units = FMath::Min(Quantity, Item->GetStacks());
    if (Units <= 0) {
        Reject.Result = EMythicTradeResult::OutOfStock;
        return Reject;
    }

    const float Scarcity = ResolveScarcityMultiplier(Def);
    const int32 RawPayout = MythicTradeContracts::ComputeDeliveryPayout(Def->Value, Units, Scarcity);

    const int32 EffectiveBuyCost = MythicCurrency::ComputeBuyPrice(Def->Value, Units, ResolveEffectiveBuyMultiplier(Deliverer, Def));
    const int32 Payout = FMath::Min(RawPayout, EffectiveBuyCost);

    PlayerInventory->ServerRemoveItem(Item, Units);
    Deliverer->GrantCurrencyOfDefinition(CurrencyDef, Payout);
    RecordTrade(Deliverer, Payout);

    if (UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld())) {
        const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
        const float PerUnit = Sim ? Sim->Trading.DeliveryUnitsToReservePerUnit : 1.0f;
        LWS->EnqueuePlayerResourceDelta(Faction, ReserveAxis, PerUnit * static_cast<float>(Units));
    }

    if (UMythicCombatComponent *ASC = UMythicCombatComponent::Find(Deliverer)) {
        FGameplayEventData Payload;
        Payload.EventTag = GAS_EVENT_DELIVER;
        Payload.Instigator = Deliverer->GetPawn();
        Payload.Target = ASC->GetAvatarActor();
        Payload.TargetTags.AddTag(Def->ItemType);
        Payload.EventMagnitude = static_cast<float>(Units);
        UMythicEventComponent::Send(*ASC, Payload);
    }

    FMythicTradePlan Plan;
    Plan.Result = EMythicTradeResult::Success;
    Plan.Quantity = Units;
    Plan.TotalPrice = Payout;
    return Plan;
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
    if (!IsTrading(Payer) || !PlayerInventory || !Terms.bCanRepair) {
        return Reject;
    }

    UMythicItemInstance *Item = PlayerInventory->GetItem(PlayerSlotIndex);
    if (!Item) {
        Reject.Result = EMythicTradeResult::NothingToRepair;
        return Reject;
    }
    const UItemDefinition *Def = Item->GetItemDefinition();
    const UDurabilityFragment *Dura = Item->GetFragment<UDurabilityFragment>();
    if (!Def || !Dura) {
        Reject.Result = EMythicTradeResult::NothingToRepair;
        return Reject;
    }
    if (Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) {
        Reject.Result = EMythicTradeResult::NothingToRepair;
        return Reject;
    }

    const FMythicTradePlan Plan = MythicTrade::PlanRepair(Dura->GetCurrentDurability(), Dura->GetMaxDurability(),
                                                          Def->Value, Terms.RepairCostFraction, SumPlayerCurrency(Payer));
    if (Plan.Result != EMythicTradeResult::Success) {
        return Plan;
    }

    if (!Payer->TryChargeCurrency(Plan.TotalPrice)) {
        Reject.Result = EMythicTradeResult::InsufficientFunds;
        return Reject;
    }
    const_cast<UDurabilityFragment *>(Dura)->ServerRepair(Plan.Quantity);
    return Plan;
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
