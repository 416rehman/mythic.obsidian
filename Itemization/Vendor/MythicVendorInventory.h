#pragma once

#include "Itemization/Inventory/MythicTrade.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Vendor/MythicVendorPricing.h"
#include "Itemization/Vendor/MythicVendorTerms.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicVendorInventory.generated.h"

class AMythicPlayerController;
class UItemDefinition;
class UMythicItemInstance;
struct FMythicCarriedStack;

/** How much of one item type customers sold here. */
USTRUCT()
struct FMythicSoldGoods {
    GENERATED_BODY()

    UPROPERTY()
    FGameplayTag Type;

    UPROPERTY()
    float Units = 0.f;

    /** World time of the count. It fades from then on. */
    UPROPERTY()
    double Time = 0.;
};

/** The goods on a stall while somebody trades there, and the prices the vendor gives them. */
UCLASS()
class MYTHIC_API UMythicVendorInventory : public UMythicContainerInventory {
    GENERATED_BODY()

public:
    /** Sets who stands behind the counter and on what terms. Call before the component registers. */
    void Staff(const FMythicVendorTerms &InTerms, const FMythicEntityId &InKeeper, const FMythicFactionId &InFaction);

    const FMythicEntityId &GetKeeper() const { return Keeper; }
    const FMythicFactionId &GetFaction() const { return Faction; }
    virtual FMythicFactionId FindSupplier() const override { return Faction; }
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    const FMythicVendorTerms &GetTerms() const { return Terms; }

    /** Pass the fee to the stall after the paid fitting has returned to its owner. */
    void BookRecovery(const AMythicPlayerController &Customer, int32 Fee);

    /** How this vendor sees a player, on the server and on their own client. */
    FMythicPatron FindPatron(const AMythicPlayerController *Player) const;

    /** The price of Quantity units from a slot, or zero when it is empty. */
    int32 GetBuyPriceForSlot(int32 StockSlotIndex, int32 Quantity, const FMythicPatron &Patron) const;

    /** The price Quantity units of an item have here, or would have. Zero for a null item and for what cannot be sold. */
    int32 GetBuyPriceForItem(const UMythicItemInstance *Item, int32 Quantity, const FMythicPatron &Patron) const;

    FMythicTradePlan QuoteSale(const UMythicItemInstance &Item, int32 Quantity, const FMythicPatron &Patron, int32 Purse) const;
    int32 PurseFor(const FMythicEntityId &Customer) const;
    FSimpleMulticastDelegate OnPricesPosted;

    /** The cost of mending an item, or zero when there is nothing to mend here. */
    int32 GetRepairCostForItem(UMythicItemInstance *Item) const;

    /** What a player pays to take back an item somebody sold, or zero when the vendor no longer offers it. */
    int32 GetBuybackPrice(const UMythicItemInstance *Item) const;

    /** The coin this vendor pays with. */
    UItemDefinition *ResolveCurrencyItemDefinition() const { return GetPricing().FindCoin(); }

    /** A quoted trade must move the exact batch at the displayed price. An unquoted request can take a smaller batch. */
    FMythicTradePlan Buy(FMythicParticipant &Buyer, int32 StockSlotIndex, int32 Quantity, TOptional<int32> QuotedGold = {});
    FMythicTradePlan Sell(FMythicParticipant &Seller, const FMythicCarriedStack &Stack, int32 Quantity, TOptional<int32> QuotedGold = {});
    FMythicTradePlan Repair(FMythicParticipant &Payer, const FMythicCarriedStack &Gear);
    virtual bool Begin(FMythicParticipant &User, const FMythicActionChoice &Choice) override;

    /** SERVER: the same trades for a player who has the stall open, with the slot that they picked in its window. */
    bool MatchesSource(const AMythicPlayerController &Player, const FMythicVendorOffer &Offer, bool bPurchase) const;
    FMythicTradePlan Server_ExecuteBuy(AMythicPlayerController *Buyer, int32 StockSlotIndex, int32 Quantity, TOptional<int32> QuotedGold = {});
    FMythicTradePlan Server_ExecuteSell(AMythicPlayerController *Seller, UMythicInventoryComponent *PlayerInventory,
        int32 PlayerSlotIndex, int32 Quantity, TOptional<int32> QuotedGold = {});
    FMythicTradePlan Server_ExecuteRepair(AMythicPlayerController *Payer, UMythicInventoryComponent *PlayerInventory, int32 PlayerSlotIndex);
    FMythicTradePlan Server_ExecuteRepairAll(AMythicPlayerController *Payer, UMythicInventoryComponent *PlayerInventory);
    FMythicTradePlan Server_ExecuteBuyback(AMythicPlayerController *Buyer, UMythicItemInstance *Item);

    static float EnforceBuyAboveSellRate(float EffBuyMultiplier, float EffSellRate);
    static bool TradeConsumesWholeStack(int32 PlanQuantity, int32 AvailableStacks);
    static float ComputeTradingXpReward(float XpPerCoin, int32 Coins, int32 TraderLevel, int32 NoGainAtOrAboveLevel);
    static float ComputeHagglingBuyMultiplier(int32 TraderLevel, float DiscountPerLevel, float MinMultiplier = 0.5f);
    static float ComputeHagglingSellMultiplier(int32 TraderLevel, float BonusPerLevel, float MaxMultiplier = 1.5f);

    /** Buyers can look at the goods, but only a trade moves them. */
    virtual bool LetsMoveGoods(const FMythicEntityId &Visitor) const override { return false; }
    virtual void SerializeMemory(FArchive &Ar) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    /** Called once coins have changed hands. */
    virtual void RecordTrade(FMythicParticipant &Trader, int32 Coins);
    /** Moves what changed hands between a customer from outside and the stores of the vendor's faction. Pieces and Coins are below zero
     * for what the vendor gave. */
    virtual void Book(const FMythicEntityId &Customer, const FGameplayTag &Act, const UItemDefinition *Goods, int32 Pieces, int32 Coins);
    void SetBuyPriceMultiplier(float Multiplier);

private:
    /** An item a player sold, by its own identity, so an entry outlives the visit and ends when the item leaves. */
    struct FBuyback {
        FGuid Item;
        int32 PricePaid = 0;
    };

    FMythicVendorPricing GetPricing() const { return FMythicVendorPricing(*GetWorld(), Terms, Faction, Scarcity); }
    /** SERVER: follows what the supplier has in store. */
    void PostPrices();
    /** True for somebody other than the keeper who has the stall open. */
    bool IsTrading(const AMythicPlayerController *Player) const;
    /** The player as a customer, or null for somebody who cannot trade now. */
    TUniquePtr<FMythicParticipant> Serve(const AMythicPlayerController *Player) const;
    float CountSold(const FGameplayTag &Type) const;
    void RecordSold(const FGameplayTag &Type, int32 Units);
    void RecordBuyback(const UMythicItemInstance &Item, int32 PricePaid);
    void RecordContrabandSale(FMythicParticipant &Seller, int32 Units);

    UFUNCTION()
    void OnRep_Prices();

    UPROPERTY(ReplicatedUsing = OnRep_Prices)
    FMythicVendorTerms Terms;

    UPROPERTY(Replicated)
    FMythicFactionId Faction;

    /** What the supplier's stores do to the price of each kind of goods. Only the server knows the stores. */
    UPROPERTY(ReplicatedUsing = OnRep_Prices)
    FMythicResourceStock Scarcity{1.f, 1.f, 1.f, 1.f};

    UPROPERTY(ReplicatedUsing = OnRep_Prices)
    TArray<FMythicSoldGoods> Sold;

    FMythicEntityId Keeper;

    /** Oldest first. */
    TArray<FBuyback> Buybacks;
};
