#pragma once

#include "Itemization/Vendor/MythicVendorInventory.h"
#include "MythicPlayerStallInventory.generated.h"

/** What the owner of a stall can ask for their goods. Every price is a multiple of the item's Value. */
USTRUCT(BlueprintType)
struct FMythicAskingPrices {
    GENERATED_BODY()

    /** The least an owner can ask, as a multiple of an item's Value, above zero. Lower it to allow bigger bargains, which residents buy sooner. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.01"))
    float Lowest = 0.5f;

    /** The most an owner can ask, as a multiple of an item's Value. Residents stop buying at the Stall Price Ceiling Ratio of the world simulation settings, but players may pay more. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.01"))
    float Highest = 2.f;

    /** How far one press moves the price, as a multiple of an item's Value, above zero. Smaller steps give finer control and take more presses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Prices", meta = (ClampMin = "0.01"))
    float Step = 0.25f;

    float Clamp(float Price) const { return FMath::Clamp(Price, Lowest, Highest); }
};

/** The goods on a stall that a player keeps, the price they ask, and the coins they have not collected. */
UCLASS()
class MYTHIC_API UMythicPlayerStallInventory final : public UMythicVendorInventory {
    GENERATED_BODY()

public:
    /** The keeper brings their own goods. */
    virtual FMythicFactionId FindSupplier() const override { return {}; }

    /** Sets what the owner can ask. Call before the component registers. */
    void SetPriceRange(const FMythicAskingPrices &InPrices);

    const FMythicAskingPrices &GetPriceRange() const { return Prices; }
    /** What the owner asks now, as a multiple of an item's Value. */
    virtual float GetAskingPrice() const override { return GetTerms().BuyPriceMultiplier; }
    int32 GetTill() const { return Till; }

    /** SERVER: asks one step more or less for everything here. */
    void StepPrice(bool bUp);

    /** Counts the times residents have come to shop since the world began. */
    static int64 GetShoppingRound(double WorldTime);

    virtual bool LetsMoveGoods(const FMythicEntityId &Visitor) const override;
    virtual bool IsOccupied() const override { return Till > 0 || Super::IsOccupied(); }
    /** Hands the owner the coins that their goods brought in. */
    virtual void Admit(AMythicPlayerController &Visitor) override;
    /** Sells what residents have bought since the last time. */
    virtual void CatchUp() override;
    virtual void SerializeMemory(FArchive &Ar) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    virtual void RecordTrade(FMythicParticipant &, int32 Coins) override { Earn(Coins); }
    /** The goods and the coins are the owner's. */
    virtual void Book(const FMythicEntityId &, const FGameplayTag &, const UItemDefinition *, int32, int32) override {}

private:
    /** Puts the coins of a sale in the till and tells the owner. */
    void Earn(int32 Coins);
    void PayOut(AMythicPlayerController &Player);

    UPROPERTY(Replicated)
    FMythicAskingPrices Prices;

    int32 Till = 0;
    /** The last time residents shopped here, or negative before the first. */
    int64 LastRound = INDEX_NONE;
};
