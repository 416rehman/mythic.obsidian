#pragma once

#include "Itemization/Inventory/MythicTrade.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Vendor/MythicVendorTerms.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicVendorInventory.generated.h"

class AMythicPlayerController;
class UItemDefinition;
class UMythicItemInstance;
enum class EMythicStandingTier : uint8;

/** How much of one item type players sold here. */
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
class MYTHIC_API UMythicVendorInventory final : public UMythicContainerInventory {
    GENERATED_BODY()

public:
    /** Sets who stands behind the counter and on what terms. Call before the component registers. */
    void Staff(const FMythicVendorTerms &InTerms, const FMythicEntityId &InKeeper, const FMythicFactionId &InFaction);

    const FMythicEntityId &GetKeeper() const { return Keeper; }
    const FMythicVendorTerms &GetTerms() const { return Terms; }

    /** The price of Quantity units from a slot, or zero when it is empty. A null Buyer pays the price a stranger pays. */
    int32 GetBuyPriceForSlot(int32 StockSlotIndex, int32 Quantity, AMythicPlayerController *Buyer) const;

    /** What the vendor pays for Quantity units of an item, or zero when it does not want them. */
    int32 GetSalePriceForItem(const UMythicItemInstance *Item, int32 Quantity, AMythicPlayerController *Seller) const;

    /** The cost of mending an item, or zero when there is nothing to mend here. */
    int32 GetRepairCostForItem(UMythicItemInstance *Item) const;

    /** What a player pays to take back an item somebody sold, or zero when the vendor no longer offers it. */
    int32 GetBuybackPrice(const UMythicItemInstance *Item) const;

    /** How the keeper's faction regards this player. */
    EMythicStandingTier ResolvePatronTier(AMythicPlayerController *Patron) const;

    /** True when standing changes the prices here. */
    bool HasReputationPricing() const;

    /** The coin this vendor pays with. */
    UItemDefinition *ResolveCurrencyItemDefinition() const;

    float ResolveEffectiveBuyMultiplier(AMythicPlayerController *Buyer, const UItemDefinition *Def) const;
    float ResolveEffectiveSellRate(AMythicPlayerController *Seller, const UItemDefinition *Def) const;
    float ResolveScarcityMultiplier(const UItemDefinition *Def) const;
    bool IsContrabandItem(const UItemDefinition *Def) const;

    FMythicTradePlan Server_ExecuteBuy(AMythicPlayerController *Buyer, int32 StockSlotIndex, int32 Quantity);
    FMythicTradePlan Server_ExecuteSell(AMythicPlayerController *Seller, UMythicInventoryComponent *PlayerInventory, int32 PlayerSlotIndex, int32 Quantity);
    FMythicTradePlan Server_ExecuteDelivery(AMythicPlayerController *Deliverer, UMythicInventoryComponent *PlayerInventory,
                                            int32 PlayerSlotIndex, int32 Quantity, const FGameplayTag &ContractItemTag,
                                            EMythicResourceType ReserveAxis);
    FMythicTradePlan Server_ExecuteRepair(AMythicPlayerController *Payer, UMythicInventoryComponent *PlayerInventory, int32 PlayerSlotIndex);
    FMythicTradePlan Server_ExecuteRepairAll(AMythicPlayerController *Payer, UMythicInventoryComponent *PlayerInventory);
    FMythicTradePlan Server_ExecuteBuyback(AMythicPlayerController *Buyer, UMythicItemInstance *Item);

    static float ComputeReputationAdjustedMultiplier(float BaseMultiplier, EMythicStandingTier Tier, float HostileMult, float NeutralMult, float FriendlyMult);
    static float EnforceBuyAboveSellRate(float EffBuyMultiplier, float EffSellRate);
    static bool TradeConsumesWholeStack(int32 PlanQuantity, int32 AvailableStacks);
    static float ComputeTradingXpReward(float XpPerCoin, int32 Coins, int32 TraderLevel, int32 NoGainAtOrAboveLevel);
    static int32 ApplyContrabandPremium(int32 Payout, float Premium);
    static float ComputeHagglingBuyMultiplier(int32 TraderLevel, float DiscountPerLevel, float MinMultiplier = 0.5f);
    static float ComputeHagglingSellMultiplier(int32 TraderLevel, float BonusPerLevel, float MaxMultiplier = 1.5f);

    virtual void SerializeMemory(FArchive &Ar) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

private:
    /** An item a player sold, by its own identity, so an entry outlives the visit and ends when the item leaves. */
    struct FBuyback {
        FGuid Item;
        int32 PricePaid = 0;
    };

    bool IsTrading(const AMythicPlayerController *Player) const;
    int32 ResolveTraderLevel(AMythicPlayerController *Trader) const;
    float CountSold(const FGameplayTag &Type) const;
    void RecordSold(const FGameplayTag &Type, int32 Units);
    void RecordBuyback(const UMythicItemInstance &Item, int32 PricePaid);
    void RecordTrade(AMythicPlayerController *Trader, int32 Coins);
    void RecordContrabandSale(AMythicPlayerController *Seller, int32 Units);

    UFUNCTION()
    void OnRep_Sold();

    UPROPERTY(Replicated)
    FMythicVendorTerms Terms;

    UPROPERTY(Replicated)
    FMythicFactionId Faction;

    UPROPERTY(ReplicatedUsing = OnRep_Sold)
    TArray<FMythicSoldGoods> Sold;

    FMythicEntityId Keeper;

    /** Oldest first. */
    TArray<FBuyback> Buybacks;
};
