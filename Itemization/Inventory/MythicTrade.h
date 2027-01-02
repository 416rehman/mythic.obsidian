
#pragma once

#include "CoreMinimal.h"
#include "MythicInventoryActionTypes.h"
#include "MythicTrade.generated.h"

UENUM(BlueprintType)
enum class EMythicTradeResult : uint8 {
    Success,
    PartialStock,
    PartialFunds,
    OutOfStock,
    InsufficientFunds,
    NoRoom,
    NotForSale,
    NotSellable,
    /** The merchant's side knows the goods as its own. */
    Stolen,
    VendorCannotPay,
    NothingToRepair,
    InvalidRequest,
    Changed,
    RequiresStation
};

/** What the player actually saw. The server resolves identity, price and access again before buying or selling. */
USTRUCT()
struct MYTHIC_API FMythicVendorOffer {
    GENERATED_BODY()

    UPROPERTY() FMythicInventorySourceLocator Source;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int32 Gold = 0;
    UPROPERTY() uint8 Visit = 0;

    bool SameOffer(const FMythicVendorOffer &Other) const {
        return Source.Inventory == Other.Source.Inventory && Source.SlotIndex == Other.Source.SlotIndex
            && Source.ExpectedItem == Other.Source.ExpectedItem && Source.ExpectedQuantity == Other.Source.ExpectedQuantity
            && Visit == Other.Visit && Quantity == Other.Quantity && Gold == Other.Gold;
    }

    bool IsComplete() const {
        return Source.IsStructurallyValid() && Quantity > 0 && Quantity <= Source.ExpectedQuantity && Gold > 0;
    }
};

struct FMythicTradePlan {
    EMythicTradeResult Result = EMythicTradeResult::InvalidRequest;
    int32 Quantity = 0;
    int32 TotalPrice = 0;
};

namespace MythicTrade {
    MYTHIC_API int32 AffordableCount(int32 UnitPrice, int32 Stock, int32 Wallet);
    MYTHIC_API FMythicTradePlan PlanBuy(int32 RequestedQty, int32 UnitValue, float PriceMultiplier, int32 AvailableStock,
                                        int32 BuyerCurrency, bool bHasDeliveryTarget);

    /** Purse is what the vendor can pay in all. It buys as many as it has coins for. */
    MYTHIC_API FMythicTradePlan PlanSell(int32 RequestedQty, int32 AvailableStacks, int32 UnitValue, float SellRate,
                                         bool bHasCurrencyDef, bool bCanTake, bool bIsCurrencyItem, int32 Purse, float Premium = 1.f);

    MYTHIC_API FMythicTradePlan PlanRepair(int32 CurrentDurability, int32 MaxDurability, int32 ItemValue,
                                           float RepairCostFraction, int32 PayerCurrency);

    MYTHIC_API FMythicTradePlan ComputeRepairAllPlan(const TArray<int32> &CostsAscending, int32 PayerCurrency);

    MYTHIC_API bool IsFailureWorthShowing(EMythicTradeResult Result);

    MYTHIC_API FText DescribeReceipt(const FMythicTradePlan &Plan, const FText &Item, bool bPurchase);
    MYTHIC_API FText DescribeResult(EMythicTradeResult Result);
}
