#pragma once

#include "GameplayTagContainer.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "MythicStationInventory.generated.h"

class FMythicParticipant;
struct FMythicCraftingOrder;
struct FMythicSpentItem;

/** A stack an order took from the crafter's pack. */
struct FMythicHeldInput {
    /** Its place among the recipe's inputs, or FMythicCraftingOrder::Fuel. */
    int32 Ingredient = INDEX_NONE;
    /** Units not used up yet. */
    int32 Count = 0;
    FSerializedItemData Item;
};

/** Something that was ordered at a station. */
USTRUCT()
struct FMythicCraftingJob {
    GENERATED_BODY()

    /** Tells an order from the crafter's other ones here. */
    UPROPERTY()
    int32 Number = 0;

    UPROPERTY()
    FGameplayTag Recipe;

    UPROPERTY()
    int32 Ordered = 0;

    /** Pieces not finished yet, counting the one in hand. */
    UPROPERTY()
    int32 Left = 0;

    /** World time when work on the piece in hand began, or negative while the order waits. */
    UPROPERTY()
    double Started = -1.;

    /** World seconds one piece takes. */
    UPROPERTY()
    float Seconds = 0.f;

    // Only the server knows the rest.
    TArray<FMythicHeldInput> Held;
    float BurnSeconds = 0.f;
    FMythicConversionProductContext Inputs;
};

/** One crafter's orders at a crafting station, and the tray that holds what they have not collected. */
UCLASS()
class MYTHIC_API UMythicStationInventory final : public UMythicContainerInventory {
    GENERATED_BODY()

public:
    /** Sets what can be made here. Call before the component registers. */
    void Equip(const FGameplayTagContainer &InTags, int32 InLevel, int32 InMaxOrders);

    const FGameplayTagContainer &GetStationTags() const { return StationTags; }
    int32 GetMaxOrders() const { return MaxOrders; }
    TConstArrayView<FMythicCraftingJob> GetJobs() const { return Jobs; }
    /** True when another order for this recipe fits. It joins the last order when that is for the same one. */
    bool HasRoomFor(const FGameplayTag &RecipeId) const;
    /** True while work waits for room in the tray. */
    bool IsTrayFull() const { return bTrayFull; }

    virtual bool IsWorkplace() const override { return true; }
    virtual bool Begin(FMythicParticipant &User, const FMythicActionChoice &Choice) override;

    /** Raised when an order starts, advances or leaves. */
    FSimpleMulticastDelegate OnJobsChanged;

    /** SERVER: takes the materials from the crafter's pack and queues the work. */
    bool Start(FMythicParticipant &Crafter, const FGameplayTag &RecipeId, int32 Pieces);
    /** SERVER: gives back what the order has not used up. Burned fuel is spent. */
    void Cancel(int32 Number);

    virtual bool IsOccupied() const override { return !Jobs.IsEmpty() || !Waiting.IsEmpty() || Super::IsOccupied(); }
    virtual void CatchUp() override;
    virtual void SerializeMemory(FArchive &Ar) override;
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    virtual bool IsBusy() const override { return Alarm != 0; }

private:
    /** Null while the crafter is away or dead. The work then waits, and is made up for on the next visit. */
    TUniquePtr<FMythicParticipant> FindCrafter() const;
    /** The crafter, or null when they are too far away to be handed anything. */
    TUniquePtr<FMythicParticipant> FindReceiver() const;

    /** Copies the materials into the order and lists what to use up. False when a stack cannot be kept. */
    bool TakeInputs(const FMythicCraftingOrder &Order, FMythicCraftingJob &Job, TArray<FMythicSpentItem> &Spent) const;
    /** Adds a further order for the same recipe to one the crafter already has. */
    static void Join(FMythicCraftingJob &Job, FMythicCraftingJob &&More);
    static void SpendHeld(FMythicCraftingJob &Job, int32 Ingredient, int64 Units);
    void ReturnHeld(FMythicCraftingJob &Job, FMythicParticipant *Receiver);

    /**
     * Finishes every piece that is due and hands it to Receiver, or to the tray when that is null. Returns the last order it
     * completed, if that one's last piece went to the tray.
     */
    const UConversionRecipe *Settle(FMythicParticipant *Receiver);
    TArray<UMythicItemInstance *> FinishPiece(FMythicCraftingJob &Job, const UConversionRecipe &Recipe, double Time, FMythicParticipant &Crafter) const;
    /** Takes one piece's share of an ingredient and changes the first stack of it. */
    UMythicItemInstance *TransformHeld(FMythicCraftingJob &Job, int32 Ingredient, int32 Units, const FConversionProduct &Product, FMythicParticipant &Crafter) const;
    UMythicItemInstance *Unpack(const FSerializedItemData &Saved) const;
    /** Tries the receiver's pack, then the tray. What fits in neither waits for room. False when some of it is not in the pack. */
    bool Deliver(UMythicItemInstance &Item, FMythicParticipant *Receiver);

    void SetAlarm(double WorldTime);
    void HandleAlarm();

    UFUNCTION()
    void HandleTrayChanged(int32 Slot);

    UFUNCTION()
    void OnRep_Jobs();

    UPROPERTY(Replicated)
    FGameplayTagContainer StationTags;

    UPROPERTY(Replicated)
    int32 MaxOrders = 0;

    UPROPERTY(ReplicatedUsing = OnRep_Jobs)
    TArray<FMythicCraftingJob> Jobs;

    UPROPERTY(ReplicatedUsing = OnRep_Jobs)
    bool bTrayFull = false;

    /** Finished or returned goods that the tray had no room for. Work stops until they fit. */
    TArray<FSerializedItemData> Waiting;
    int32 StationLevel = 1;
    int32 LastNumber = 0;
    /** Set while a piece is being worked on. */
    uint64 Alarm = 0;
};
