#include "Itemization/Vendor/MythicPlayerStallInventory.h"

#include "Engine/World.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Trading/MythicStallSales.h"
#include "World/Trading/MythicTags_Trading.h"
#include "World/Trading/MythicTradeLedgerSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPlayerStallInventory)

#define LOCTEXT_NAMESPACE "MythicPlayerStall"

void UMythicPlayerStallInventory::SetPriceRange(const FMythicAskingPrices &InPrices) {
    Prices = InPrices;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicPlayerStallInventory, Prices, this);
    SetBuyPriceMultiplier(Prices.Clamp(GetAskingPrice()));
}

void UMythicPlayerStallInventory::StepPrice(bool bUp) {
    SetBuyPriceMultiplier(Prices.Clamp(GetAskingPrice() + (bUp ? Prices.Step : -Prices.Step)));
}

int64 UMythicPlayerStallInventory::GetShoppingRound(double WorldTime) {
    return FMath::FloorToInt64(WorldTime / GetDefault<UMythicWorldSimulationSettings>()->Trading.StallDrainIntervalSeconds);
}

bool UMythicPlayerStallInventory::LetsMoveGoods(const AMythicPlayerController &Visitor) const {
    const auto *State = Visitor.GetPlayerState<AMythicPlayerState>();
    return State && GetKeeper().IsValid() && State->GetPersistentEntityId() == GetKeeper();
}

bool UMythicPlayerStallInventory::IsTrading(const AMythicPlayerController *Player) const {
    return Super::IsTrading(Player) && !LetsMoveGoods(*Player);
}

void UMythicPlayerStallInventory::Admit(AMythicPlayerController &Visitor) {
    Super::Admit(Visitor);
    if (LetsMoveGoods(Visitor)) PayOut(Visitor);
}

void UMythicPlayerStallInventory::CatchUp() {
    const auto &Simulation = *GetDefault<UMythicWorldSimulationSettings>();
    const auto &Trading = Simulation.Trading;
    const int64 Round = GetShoppingRound(UMythicClockSubsystem::Now(*GetWorld()));
    const int64 Since = LastRound < 0 ? Round : FMath::Max(LastRound, Round - Trading.StallMaxAccruedDrains);
    LastRound = Round;
    // Nobody comes to shop on land that no faction holds.
    if (!Simulation.bEnableTrading || !GetFaction().IsValid()) return;

    const float Chance = MythicStallSales::ComputeSaleChance(GetAskingPrice(), Trading.StallBaseSaleChancePerDrain, Trading.StallPriceCeilingRatio);
    FMythicResourceStock Bought;
    int32 Coins = 0;
    for (int64 Due = Since + 1; Due <= Round; ++Due) {
        // The same goods sell whether somebody looks now or later.
        const FRandomStream Rolls(HashCombine(GetTypeHash(Subject), GetTypeHash(Due)));
        for (int32 Slot = 0; Slot < GetNumSlots(); ++Slot) {
            const float Roll = Rolls.FRand();
            auto *Item = GetItem(Slot);
            const int32 Price = GetBuyPriceForItem(Item, 1, nullptr);
            if (Price <= 0 || Roll >= Chance) continue;
            const auto Resource = FMythicEconomyPricing::ResourceForItem(
                FGameplayTagContainer(Item->GetItemDefinition()->ItemType), GetTerms().ItemAxisMap);
            if (Resource) Bought.GetResourceMutable(*Resource) += Trading.StallUnitsToReservePerUnit;
            ServerRemoveItem(Item, 1);
            Coins += Price;
        }
    }
    if (Coins <= 0) return;

    auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    for (const auto Resource : MythicResources::All) {
        if (Bought.GetResource(Resource) > 0.f) Living->EnqueuePlayerResourceDelta(GetFaction(), Resource, Bought.GetResource(Resource));
    }
    if (auto *Ledger = GetWorld()->GetSubsystem<UMythicTradeLedgerSubsystem>()) {
        Ledger->SubmitTradeBeat(TAG_TRADING_EVENT_STALL_SALE, GetFaction(), GetLocation(), GetKeeper());
    }
    Earn(Coins);
}

void UMythicPlayerStallInventory::Earn(int32 Coins) {
    Till += Coins;
    auto *Player = GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>()->GetPlayerControllerForEntity(GetKeeper());
    if (!Player) return;
    if (Player->GetOpenContainer() == this) {
        PayOut(*Player);
        return;
    }
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Status;
    Notice.Text = LOCTEXT("Sold", "Your stall made a sale");
    Notice.Detail = FText::Format(LOCTEXT("SoldDetail", "{0} gold is waiting for you there."), Till);
    Player->ClientRaiseHudNotice(Notice);
}

void UMythicPlayerStallInventory::PayOut(AMythicPlayerController &Player) {
    auto *Coin = ResolveCurrencyItemDefinition();
    if (Till <= 0 || !Coin) return;
    int32 Paid = 0;
    while (Till > 0) {
        const int32 Count = FMath::Min(Till, FMath::Max(1, Coin->StackSizeMax));
        auto *Coins = GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>()->Create(Coin, Count, &Player, 0);
        auto *Pack = Coins ? Player.GetInventoryForItemInstance(Coins) : nullptr;
        const int32 Taken = Pack ? Pack->AddToAnySlot(Coins) : 0;
        if (Taken > 0) Pack->NotifyOwnerItemAcquired(Coin, Taken);
        Paid += Taken;
        Till -= Taken;
        if (Taken < Count) {
            if (Coins) Coins->Destroy();
            FMythicHudNotice Notice;
            Notice.Kind = EMythicNoticeKind::Warning;
            Notice.Text = LOCTEXT("NoRoom", "Your pack is full");
            Notice.Detail = FText::Format(LOCTEXT("NoRoomDetail", "{0} gold stays in your stall."), Till);
            Player.ClientRaiseHudNotice(Notice);
            break;
        }
    }
    auto *Ledger = Player.GetPlayerState<AMythicPlayerState>()->GetStatLedgerComponent();
    if (Ledger && Paid > 0) Ledger->RecordStat(STAT_TRADE_PROFIT, Paid);
}

void UMythicPlayerStallInventory::SerializeMemory(FArchive &Ar) {
    float Price = GetAskingPrice();
    Ar << Till << Price << LastRound;
    if (!Ar.IsLoading()) return;
    if (Till < 0 || !FMath::IsFinite(Price)) Ar.SetError();
    if (Ar.IsError()) {
        Till = 0;
        LastRound = INDEX_NONE;
    } else {
        SetBuyPriceMultiplier(Prices.Clamp(Price));
    }
}

void UMythicPlayerStallInventory::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicPlayerStallInventory, Prices, Params);
}

#undef LOCTEXT_NAMESPACE
