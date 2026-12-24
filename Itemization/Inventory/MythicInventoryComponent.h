#pragma once

#include "CoreMinimal.h"
#include "ItemDefinition.h"
#include "Components/ActorComponent.h"
#include "Net/UnrealNetwork.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "InventoryProfile.h"
#include "InventorySlotDefinition.h"
#include "MythicInventoryActionTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "MythicInventoryComponent.generated.h"

UENUM(BlueprintType)
enum class ESortMode : uint8 {
    ByRarity,
    ByType,
    ByName,
    ByValue,
    ByWeight
};

class UInventoryVM;
class UMythicItemInstance;
class AMythicWorldItem;
class AMythicPlayerController;
class UMythicAffixApplicationComponent;
class UDurabilityFragment;
class UConsumableActionFragment;
class UConsumableEffectFragment;
struct FConsumableEffectConfig;
struct FRolledAffix;

struct FMythicItemUse {
    UConsumableEffectFragment *Effect = nullptr;
    const FConsumableEffectConfig *Config = nullptr;
    UConsumableActionFragment *Action = nullptr;
};

/** Staged items stay alive through GAS callbacks without acquiring a replication owner before commit. */
struct FMythicInventoryRestoreSlot {
    int32 TargetIndex = INDEX_NONE;
    TStrongObjectPtr<UMythicItemInstance> Item;
    int32 SavedIndex = INDEX_NONE;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnActiveSlotChanged, int32, NewIndex, int32, OldIndex);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSlotUpdated, int32, Slot);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnInventorySizeChanged, int32, NewSize, int32, OldSize);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnItemDropped, int32, Slot, AMythicWorldItem*, WorldItem);

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnViewModelCreated);

USTRUCT(BlueprintType, Blueprintable)
struct FMythicInventorySlotEntry : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UMythicItemInstance> SlottedItemInstance = nullptr;

    /** Replicated profile-authored slot domain; current profile data initializes it and save payloads never override it. */
    UPROPERTY()
    EMythicInventorySlotDomain SlotDomain = EMythicInventorySlotDomain::Carried;

    /** Replicated current-profile policy; Equipment placement alone does not activate passive-storage contents. */
    UPROPERTY()
    bool bAppliesEquipmentEffects = true;

    UPROPERTY()
    FGameplayTag GroupTag;

    UPROPERTY()
    int32 EntryIndex = 0;

    UPROPERTY()
    bool bRequireUniqueInEntry = false;

    UPROPERTY()
    bool bCanPlayerTake = true;

    UPROPERTY()
    bool bCanPlayerPut = true;

    UPROPERTY(Transient, NotReplicated)
    TObjectPtr<UMythicItemInstance> ClientLastKnownItem = nullptr;

    UPROPERTY()
    TObjectPtr<UInventorySlotDefinition> SlotDefinition = nullptr;

    /** Placement/UI classification; use AppliesEquipmentEffects for gameplay lifecycle and contributions. */
    bool IsGearSlot() const { return SlotDomain == EMythicInventorySlotDomain::Equipment; }
    bool IsEmptyPickupSlot() const { return !IsGearSlot() && bCanPlayerTake && !SlottedItemInstance; }
    bool AppliesEquipmentEffects() const { return IsGearSlot() && bAppliesEquipmentEffects; }

    UPROPERTY(Transient, NotReplicated)
    bool bClientLastKnownEquipmentEffects = false;

    static void VisitProfile(const UInventoryProfile &Profile, TFunctionRef<void(const FMythicInventorySlotEntry &)> Add);
    bool AcceptsType(const UMythicItemInstance &Item) const;
    bool AcceptsType(const FGameplayTagContainer &Types) const;
    bool AllowsCopy(TConstArrayView<FMythicInventorySlotEntry> Layout, const UItemDefinition *Definition,
                    TFunctionRef<const UItemDefinition *(int32)> Occupant) const;
    bool AllowsCopy(TConstArrayView<FMythicInventorySlotEntry> Layout, const UMythicItemInstance &Item,
                    const UMythicItemInstance *Ignored = nullptr) const;

    void ClientUpdateActiveState(UMythicInventoryComponent* Owner);
    void ServerUpdateActiveState();
    void Clear();
};

class UMythicInventoryComponent;

USTRUCT(BlueprintType)
struct FMythicInventoryFastArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicInventorySlotEntry> Items = TArray<FMythicInventorySlotEntry>();

    // Iris only delivers slot changes when Items is the sole replicated field.
    UPROPERTY(Transient, NotReplicated)
    TObjectPtr<UMythicInventoryComponent> Owner = nullptr;

    const TArray<FMythicInventorySlotEntry> &GetItems() const { return Items; }
    int32 Num() const { return Items.Num(); }
    bool IsValidIndex(int32 Index) const { return Items.IsValidIndex(Index); }

    void AddSlotSilent(const FMythicInventorySlotEntry &NewSlot);
    void RemoveSlotAt(int32 Index);

    void ModifySlotAtIndex(int32 Index, const TFunction<void(FMythicInventorySlotEntry &SlotData)> &Modifier);

    TObjectPtr<UMythicItemInstance> GetItemInSlot(int32 Index) const {
        if (Items.IsValidIndex(Index)) { return Items[Index].SlottedItemInstance; }
        return nullptr;
    }

    void PostReplicatedAdd(const TArrayView<int32> &AddedIndices, int32 FinalSize);
    void PostReplicatedChange(const TArrayView<int32> &ChangedIndices, int32 FinalSize);
    void PreReplicatedRemove(const TArrayView<int32> &RemovedIndices, int32 FinalSize);
    void PostReplicatedReceive(const FPostReplicatedReceiveParameters &Parameters);

    // Iris delivers the indices before it compacts removed entries.
    bool bLayoutChanged = false;

    FORCEINLINE void SetOwningInventory(UMythicInventoryComponent *InOwner) {
        Owner = InOwner;
    }

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &DeltaParms) {
        return FastArrayDeltaSerialize<FMythicInventorySlotEntry, FMythicInventoryFastArray>(Items, DeltaParms, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicInventoryFastArray> : TStructOpsTypeTraitsBase2<FMythicInventoryFastArray> {
    enum { WithNetDeltaSerializer = true, };
};

UCLASS(Blueprintable, ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UMythicInventoryComponent : public UActorComponent {
protected:
    /** Local presentation model built for this inventory on clients that render it. */
    UPROPERTY(Transient, BlueprintReadOnly, Category = "ViewModel")
    UInventoryVM *ViewModel = nullptr;

    /** View-model collection key used when publishing this inventory to the UI layer. */
    UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Category = "ViewModel")
    FName ViewModelIdentifier = FName();

public:
    // Create or refresh the local ViewModel on this instance (no RPC)
    UFUNCTION(BlueprintCallable, Category="ViewModel")
    void SetupLocalViewModel();

    /** Broadcast locally after the inventory view model has been created or refreshed. */
    UPROPERTY(BlueprintAssignable, Category = "ViewModel")
    FOnViewModelCreated OnViewModelCreated;
protected:
    GENERATED_BODY()

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Slots")
    FMythicInventoryFastArray Slots;

public:
    // Inventory Profile to use for initialization
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slots")
    TObjectPtr<UInventoryProfile> InventoryProfile;

    FORCEINLINE int32 GetNumSlots() const { return Slots.Num(); }
    bool GetSlotEntry(int32 Index, FMythicInventorySlotEntry &OutEntry) const;

    const TArray<FMythicInventorySlotEntry> &GetAllSlots() const { return Slots.GetItems(); }
#if WITH_DEV_AUTOMATION_TESTS
    TArray<FMythicInventorySlotEntry> &GetAllSlotsMutable() { return Slots.Items; }
#endif

    float GetTotalCarriedWeight() const;

    static float ComputeSlotWeight(float UnitWeight, int32 StackCount);

    // The CURRENCY this inventory holds = summed stack quantity over Itemization.Type.Currency items (a player's wallet
    // balance, since currency is modelled as stackable currency-type items). 0 if it holds none. Server + owning client.
    // BlueprintPure so a trade/HUD widget can show the player's purse — without it no UI could read the wallet at all.
    UFUNCTION(BlueprintPure, Category = "Inventory")
    int32 GetTotalCurrency() const;

    int32 SpendCurrency(int32 Amount);

    static int32 CountCarriedCurrency(const AMythicPlayerController &Player, const UItemDefinition &Definition);
    static bool TryChangeCarriedCurrency(AMythicPlayerController &Player, UItemDefinition &Definition, int32 Delta);
    static bool TrySpendItems(AActor &Owner, TConstArrayView<FMythicItemCharge> Costs, bool bCommit, int32 *Failed = nullptr);

    UMythicInventoryComponent(const FObjectInitializer &OI);

    virtual void BeginPlay() override;
    void InitializeSlots();

    /** Retire a live profile before replacement or return to the pool. Registration alone never changes ownership. */
    bool TryResetSlots();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override {
        Super::GetLifetimeReplicatedProps(OutLifetimeProps);
        DOREPLIFETIME(UMythicInventoryComponent, Slots);
    }


    // Checks if any slot in this inventory can accept an item of the given type.
    UFUNCTION(BlueprintCallable, Category = "Slots")
    bool CanAcceptItemType(const FGameplayTag &ItemType) const;

    bool CanSlotAcceptItem(
        int32 SlotIndex,
        UMythicItemInstance *ItemInstance,
        bool bFromPlayer = false,
        const UMythicItemInstance *IgnoredUniqueItem = nullptr) const;

    bool HasRoomForPickup(UMythicItemInstance *Item) const;

    static bool MeetsEquipRequirement(const FGameplayTag &RequiredTag, const FGameplayTagContainer &OwnerTags);

    bool SlotWhitelistAccepts(int32 SlotIndex, const UMythicItemInstance *Inst) const;

    // SERVER-ONLY: detach an instance from its slot WITHOUT destroying it. Clears the slot and the
    // instance's OwningInventory / SlotIndex back-pointers. Returns the released (now ownerless) instance,
    // or nullptr. Distinct from ServerRemoveItem, which destroys the instance on full removal.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    UMythicItemInstance *ReleaseFromSlot(int32 SlotIndex);

    // Returns the item in the given slot
    UFUNCTION(BlueprintCallable, Category = "Slots")
    UMythicItemInstance *GetItem(int32 SlotIndex);

    bool TryTransferToSlot(UMythicItemInstance *ItemInstance, int32 TargetSlotIndex);

    /** Replaces mapped slots together, including saved empties. Failure preserves the live inventory. */
    bool TryRestoreSlots(TConstArrayView<FMythicInventoryRestoreSlot> Restored);

    int32 CountEmptyPickupSlots(int32 Needed) const;
    /** Fill a new character's inventory in one authority transaction. No world drops on failure. */
    bool TryGrantStartingLoadout(uint32 CharacterSeed);

    bool TryInsertItemsIntoEmptyCarriedSlots(TConstArrayView<UMythicItemInstance *> Items, bool bMoveFromSourceSlots = false);

    bool SetItemInSlot(int32 SlotIndex, UMythicItemInstance *ItemInstance);

    bool SetItemInSlotInternal(int32 SlotIndex, UMythicItemInstance *ItemInstance);

    /** Applies a staged base-affix snapshot set to GAS while the equipped item's replicated data is still unchanged. */
    bool ReconcileEquippedAffixSnapshotMutationTransactional(
        UMythicItemInstance *ItemInstance,
        TConstArrayView<FRolledAffix> ProposedSnapshots) const;

    // Add to inventory. Will stack if possible, otherwise will add to any available slot, and if no room is available, will drop the item to the ground. Returns pointer to the dropped item.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly)
    AMythicWorldItem *AddItem(UMythicItemInstance *ItemInstance, AController *TargetRecipient);

    // Add item to any available slot. Will stack if possible (if a full transfer occurs through stacking, the item instance will be destroyed).
    // Removes from owner's subobject list on success. Returns the amount of items that were added.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    int32 AddToAnySlot(UMythicItemInstance *ItemInstance, bool bFromPlayer = false);

    // Tell the owning player they gained an item: the loot feed line plus the Item Acquired gameplay event.
    // Any path that inserts with AddToAnySlot rather than AddItem must call this, or the gain is silent and
    // nothing keyed on Item Acquired ever fires.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    void NotifyOwnerItemAcquired(const UItemDefinition *ItemDef, int32 Quantity);

    static bool ShouldAttemptStackMerge(int32 StackSizeMax) { return StackSizeMax > 1; }

    // Add item to the given slot. If the slot is already occupied, the item will be stacked if possible. Returns the amount of items that were added.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    int32 AddToSlot(UMythicItemInstance *ItemInstance, int32 SlotIndex, bool bFromPlayer = false);

    int32 ReceiveItem(TObjectPtr<UMythicItemInstance> ItemInstance, int32 TargetSlotIndex, bool bFromPlayer = false);

    // Sends an item instance to another inventory. Returns the amount of items that were sent, must set the item instance to null if all items were sent.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    int32 SendItem(int32 SlotIndex, UMythicInventoryComponent *TargetInventory, int32 TargetSlotIndex);

    // True if a player is allowed to take the item out of SlotIndex (the slot's bCanPlayerTake flag). SendItem
    // does NOT enforce this (only the target's bCanPlayerPut), so player-initiated transfers must check it.
    UFUNCTION(BlueprintPure, Category = "Slots")
    bool CanPlayerTakeFromSlot(int32 SlotIndex) const;

    /**
     * Moves, merges, or swaps one identity-checked player item into one identity-checked destination. The caller owns
     * inventory authorization; this seam revalidates slot permissions, item identities, whitelists, equip requirements,
     * uniqueness, and the final GAS equipment transaction before publishing any pointer change.
     */
    EMythicInventoryActionResult TryPlayerMoveItem(
        const FMythicInventorySourceLocator &Source,
        const FMythicInventoryTargetLocator &Target,
        int32 &OutQuantityProcessed);

    /** Address of the item in SlotIndex as it is now. Not structurally valid when the slot is empty. */
    FMythicInventorySourceLocator LocateItem(int32 SlotIndex);

    /**
     * Transfers an identity-checked player item into compatible empty/stacking slots in deterministic order. This is
     * a native authority seam for server workflows that establish their own consent (for example accepted gifts); it
     * is deliberately not an RPC and still routes every destination through TryPlayerMoveItem policy validation.
     */
    EMythicInventoryActionResult TryTransferPlayerItemToAnySlot(
        const FMythicInventorySourceLocator &Source,
        UMythicInventoryComponent *TargetInventory,
        int32 &OutQuantityProcessed);

    /**
     * Performs the same identity, permission, compatibility, merge, and swap checks as TryPlayerMoveItem without
     * mutating either inventory. Presentation may inspect replicated state; authority revalidates before any mutation.
     */
    EMythicInventoryActionResult ValidatePlayerMoveItem(
        const FMythicInventorySourceLocator &Source,
        const FMythicInventoryTargetLocator &Target) const;

    // Drops an item instance to the ground through a WorldItem. Returns true if the item was dropped.
    // If TargetRecipient is provided, only they can interact with the item. Otherwise, all players can interact with the item.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    bool DropItem(int32 SlotIndex, const FVector &location, float radius = 100.0f, AController *TargetRecipient = nullptr);

    /**
     * Drops an identity-checked whole or partial stack. Partial drops clone the complete persistent item state, transfer
     * that clone to a verified world item, and only then decrement the source stack.
     */
    EMythicInventoryActionResult DropItemQuantity(
        const FMythicInventorySourceLocator &Source,
        int32 Quantity,
        const FVector &Location,
        float Radius,
        AController *TargetRecipient,
        int32 &OutQuantityDropped,
        AMythicWorldItem *&OutWorldItem);

    UFUNCTION(BlueprintCallable, Server, Reliable, BlueprintAuthorityOnly, Category = "Slots")
    void PickupItem(AMythicWorldItem *world_item);

    /** Transfers a reachable world item on the server. Succeeds if at least one unit is collected. */
    EMythicInventoryActionResult TryPickupWorldItem(AMythicWorldItem *WorldItem, bool bNotifyOnFullRejection);


    // Adds new slots of the given definition to the inventory.
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    void AddSlot(UInventorySlotDefinition *SlotDefinition, int32 Count = 1);

    // Removes slots of the given definition from the inventory.
    // NOTE: This will destroy items in those slots unless bDropItems is true!
    UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Slots")
    bool RemoveSlot(UInventorySlotDefinition *SlotDefinition, int32 Count = 1, bool bDropItems = false);


    /** Delegates */
    /** Broadcast when the authoritative contents or presentation state of one slot changes. */
    UPROPERTY(BlueprintAssignable, Category = "Slots")
    FOnSlotUpdated OnSlotUpdated;

    // Whole-bag consumers need the final layout, even when multiple slots change together.
    FSimpleMulticastDelegate OnInventoryContentsChanged;

    /** Worn items can change weapon type or timing without changing a stat. */
    FSimpleMulticastDelegate OnEquipmentChanged;

    /** Broadcast after the inventory gains or loses addressable slots. */
    UPROPERTY(BlueprintAssignable, Category = "Slots")
    FOnInventorySizeChanged OnInventorySizeChanged;

    /** Broadcast after an inventory item is successfully transferred into a world pickup. */
    UPROPERTY(BlueprintAssignable, Category = "Slots")
    FOnItemDropped OnItemDropped;

    /** Returns the local presentation model created for this inventory, or null before setup. */
    UFUNCTION(BlueprintPure, Category = "ViewModel")
    UInventoryVM *GetViewModel() const;

    // Count the number of items in the inventory that match the given item definition (aggregates all slots).
    // BlueprintPure so HUD/vendor widgets can read a currency balance, e.g. GetItemCount(GoldDef).
    UFUNCTION(BlueprintPure, Category = "Inventory")
    int32 GetItemCount(UItemDefinition *RequiredItem) const;

    UFUNCTION(Server, Reliable)
    void ServerRemoveItem(UMythicItemInstance *ItemInstance, int32 Amount = 1);

    UFUNCTION(Server, Reliable)
    void ServerRemoveItemByDefinition(UItemDefinition *ItemDefinition, int32 Amount = 1);

    /** Splits an identity-checked stack and reports both a semantic result and the created slot. */
    EMythicInventoryActionResult TrySplitStackToFreeSlot(
        const FMythicInventorySourceLocator &Source,
        int32 SplitAmount,
        int32 &OutTargetSlotIndex);

    /** Sorts one carried group on authority and returns a semantic completion result. */
    EMythicInventoryActionResult TrySortGroup(FGameplayTag GroupTag, ESortMode Mode);

    /**
     * Strict deterministic ordering used by authoritative carried-group sort and automation coverage.
     * Returns true only when A must appear before B for Mode; distinct valid physical items never compare equal.
     */
    static bool SortsBefore(const UMythicItemInstance &A,
                            const UMythicItemInstance &B,
                            ESortMode Mode);

    /**
     * Moves every takeable non-equipment item into another authority-owned inventory. This is a native world-system
     * seam (used when creating corpse containers), not a player RPC; it returns the exact quantity transferred.
     */
    int32 TransferAllTakeableItemsToInventory(
        UMythicInventoryComponent *Target,
        FGameplayTag OptionalTypeFilter = FGameplayTag());

    /** Synchronous consumable effects cannot reenter inventory use, mutation or save. */
    static bool IsOwnerUseInProgress(const AActor* Owner);
    static bool IsOwnerMutationFrozen(const AActor* Owner);
    /** Exact source reservation survives the private final-stack detachment. */
    static bool IsItemMutationFrozen(const UMythicItemInstance* Item);
    EMythicInventoryActionResult TryUseItemInSlot(
        const FMythicInventorySourceLocator &Source,
        int32 &OutQuantityConsumed);

    /** Applies the authority-owned junk flag to an identity-checked item. */
    EMythicInventoryActionResult TrySetItemJunk(
        const FMythicInventorySourceLocator &Source,
        bool bJunk);

    FMythicItemUse ResolveItemUse(int32 SlotIndex) const;

    UFUNCTION(BlueprintPure, Category = "Slots")
    bool CanUseItemInSlot(int32 SlotIndex) const {
        const auto Use = ResolveItemUse(SlotIndex);
        return Use.Effect || Use.Action;
    }

    void NotifyItemInstanceUpdated(int32 SlotIndex, bool bReconcileAffixes = true);

    void ServerApplyArmorWear();
    UMythicAffixApplicationComponent *ResolveAffixApplicationComponent() const;

private:
    /** In slot order so simultaneous durability warnings retain the inventory's presentation order. */
    UPROPERTY(Transient)
    TArray<TObjectPtr<UDurabilityFragment>> EquippedArmor;

    void IndexEquippedArmor(UMythicItemInstance &Item);
    void ReconcileEquippedAffixes();

    /** Only the synchronous reserved-use path may call this after an accepted action. No public mutation bypass. */
    void SettleReservedConsumableUse(UMythicItemInstance* Item, int32 SlotIndex, int32 ExpectedQuantity);

protected:
    struct FStagedSlotMutation {
        UMythicInventoryComponent *Inventory = nullptr;
        int32 SlotIndex = INDEX_NONE;
        UMythicItemInstance *ExpectedItem = nullptr;
        UMythicItemInstance *ProposedItem = nullptr;
        int32 ProposedQuantity = 0;
    };

    static bool CommitSlotMutationsTransactional(TConstArrayView<FStagedSlotMutation> Mutations);
    static bool ValidateFinalSlotLayout(TConstArrayView<FStagedSlotMutation> Mutations);

    // Only the const presentation preflight may inspect client replicas. All mutation callers keep Authority.
    enum class ELocatorResolveMode : uint8 { Authority, ReplicatedPresentation };

    EMythicInventoryActionResult ResolveSourceLocator(
        const FMythicInventorySourceLocator &Source,
        UMythicItemInstance *&OutItem,
        ELocatorResolveMode Mode = ELocatorResolveMode::Authority) const;
    EMythicInventoryActionResult ResolveTargetLocator(
        const FMythicInventoryTargetLocator &Target,
        UMythicItemInstance *&OutOccupant,
        ELocatorResolveMode Mode = ELocatorResolveMode::Authority) const;

    void HandleSlotsChanged(TConstArrayView<int32> ChangedIndices);
    void HandleSlotsRemoved(TConstArrayView<int32> RemovedIndices);

private:
    bool TryClearSlotLayout();
    void PublishSlotLayout(int32 OldSize, int32 FirstNewSlot = INDEX_NONE);
    bool TryFillEmptySlots(TConstArrayView<UMythicItemInstance *> Items, TConstArrayView<FGameplayTag> Equipment, bool bMoveFromSourceSlots);
    bool CommitRetiringItems(TConstArrayView<FStagedSlotMutation> Mutations, bool bRemoveSlots = false);
    static bool CommitValidatedSlots(TConstArrayView<FStagedSlotMutation> Mutations);

    friend struct FMythicInventoryFastArray;
};
