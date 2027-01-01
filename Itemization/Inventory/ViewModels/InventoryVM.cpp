

#include "InventoryVM.h"

#include "Algo/StableSort.h"

#include "Mythic.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Engine/Texture2D.h"

void UInventoryTabVM::SetTabName(FText InTabName) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TabName, InTabName)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TabName);
        UE_LOG(Myth, Verbose, TEXT("Tab name set to: %s"), *InTabName.ToString());
    }
}

FText UInventoryTabVM::GetTabName() const {
    return TabName;
}

void UInventoryTabVM::SetTabIcon(UTexture2D *InTabIcon) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TabIcon, InTabIcon)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TabIcon);
        UE_LOG(Myth, Verbose, TEXT("Tab icon set: %s"), InTabIcon ? *InTabIcon->GetName() : TEXT("None"));
    }
}

UTexture2D *UInventoryTabVM::GetTabIcon() const {
    return TabIcon;
}

void UInventoryTabVM::SetGroupTag(FGameplayTag InGroupTag) {
    if (UE_MVVM_SET_PROPERTY_VALUE(GroupTag, InGroupTag)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(GroupTag);
    }
}

FGameplayTag UInventoryTabVM::GetGroupTag() const {
    return GroupTag;
}

void UInventoryTabVM::SetCanPlayerTake(bool bInCanPlayerTake) {
    if (UE_MVVM_SET_PROPERTY_VALUE(CanPlayerTake, bInCanPlayerTake)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(CanPlayerTake);
    }
}

bool UInventoryTabVM::GetCanPlayerTake() const {
    return CanPlayerTake;
}

void UInventoryTabVM::SetCanPlayerPut(bool bInCanPlayerPut) {
    if (UE_MVVM_SET_PROPERTY_VALUE(CanPlayerPut, bInCanPlayerPut)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(CanPlayerPut);
    }
}

bool UInventoryTabVM::GetCanPlayerPut() const {
    return CanPlayerPut;
}

void UInventoryTabVM::SetSlots(TArray<TObjectPtr<UItemSlotVM>> InSlots) {
    if (UE_MVVM_SET_PROPERTY_VALUE(Slots, InSlots)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Slots);
        UE_LOG(Myth, Verbose, TEXT("Tab slots updated. Slot count: %d"), InSlots.Num());
    }
}

TArray<TObjectPtr<UItemSlotVM>> UInventoryTabVM::GetSlots() const {
    return Slots;
}

void UInventoryTabVM::Initialize(FText InTabName, UTexture2D *InTabIcon, FGameplayTag InGroupTag, bool bInCanPlayerTake, bool bInCanPlayerPut,
                                 TArray<TObjectPtr<UItemSlotVM>> InSlots) {
    SetTabName(InTabName);
    SetTabIcon(InTabIcon);
    SetGroupTag(InGroupTag);
    SetCanPlayerTake(bInCanPlayerTake);
    SetCanPlayerPut(bInCanPlayerPut);
    SetSlots(InSlots);
}

void UInventoryVM::SetInventoryTabs(TArray<TObjectPtr<UInventoryTabVM>> InTabs) {
    if (UE_MVVM_SET_PROPERTY_VALUE(InventoryTabs, InTabs)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(InventoryTabs);
        UE_LOG(Myth, Verbose, TEXT("Inventory tabs updated. Tab count: %d"), InTabs.Num());
    }
}

TArray<TObjectPtr<UInventoryTabVM>> UInventoryVM::GetInventoryTabs() const {
    return InventoryTabs;
}

void UInventoryVM::SetEquipmentTabs(TArray<TObjectPtr<UInventoryTabVM>> InTabs) {
    if (UE_MVVM_SET_PROPERTY_VALUE(EquipmentTabs, InTabs)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(EquipmentTabs);
        UE_LOG(Myth, Verbose, TEXT("Equipment tabs updated. Tab count: %d"), InTabs.Num());
    }
}

TArray<TObjectPtr<UInventoryTabVM>> UInventoryVM::GetEquipmentTabs() const {
    return EquipmentTabs;
}

void UInventoryVM::SetSelectionVM(UInventorySelectionVM *InSelectionVM) {
    if (UE_MVVM_SET_PROPERTY_VALUE(SelectionVM, InSelectionVM)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SelectionVM);
        UE_LOG(Myth, Verbose, TEXT("Selection VM set: %s"), InSelectionVM ? *InSelectionVM->GetName() : TEXT("None"));
    }
}

UInventorySelectionVM *UInventoryVM::GetSelectionVM() const {
    return SelectionVM;
}

void UInventoryVM::SetOwningInventoryComponent(UMythicInventoryComponent *InOwningInventoryComponent) {
    if (UE_MVVM_SET_PROPERTY_VALUE(OwningInventoryComponent, InOwningInventoryComponent)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(OwningInventoryComponent);
        UE_LOG(Myth, Verbose, TEXT("Owning inventory component set: %s"), InOwningInventoryComponent ? *InOwningInventoryComponent->GetName() : TEXT("None"));
    }
}

UMythicInventoryComponent *UInventoryVM::GetOwningInventoryComponent() const {
    return OwningInventoryComponent;
}

void UInventoryVM::SetTotalWeight(float InTotalWeight) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TotalWeight, InTotalWeight)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TotalWeight);
    }
}

float UInventoryVM::GetTotalWeight() const { return TotalWeight; }

void UInventoryVM::SetMaxCarryWeight(float InMaxCarryWeight) {
    if (UE_MVVM_SET_PROPERTY_VALUE(MaxCarryWeight, InMaxCarryWeight)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(MaxCarryWeight);
    }
}

float UInventoryVM::GetMaxCarryWeight() const { return MaxCarryWeight; }

void UInventoryVM::SetEncumbranceTier(EMythicEncumbranceTier InEncumbranceTier) {
    if (UE_MVVM_SET_PROPERTY_VALUE(EncumbranceTier, InEncumbranceTier)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(EncumbranceTier);
    }
}

EMythicEncumbranceTier UInventoryVM::GetEncumbranceTier() const { return EncumbranceTier; }

void UInventoryVM::SetTotalCurrency(int32 InTotalCurrency) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TotalCurrency, InTotalCurrency)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TotalCurrency);
    }
}

int32 UInventoryVM::GetTotalCurrency() const { return TotalCurrency; }

void UInventoryVM::SetUsedSlots(int32 InUsedSlots) {
    if (UE_MVVM_SET_PROPERTY_VALUE(UsedSlots, InUsedSlots)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(UsedSlots);
    }
}

int32 UInventoryVM::GetUsedSlots() const { return UsedSlots; }

void UInventoryVM::SetTotalSlots(int32 InTotalSlots) {
    if (UE_MVVM_SET_PROPERTY_VALUE(TotalSlots, InTotalSlots)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(TotalSlots);
    }
}

int32 UInventoryVM::GetTotalSlots() const { return TotalSlots; }

void UInventoryVM::Clear() {
    if (SelectionVM != nullptr) {
        SelectionVM->ClearSelection();
    }

    AbsoluteIndexToSlotVM.Reset();
    EquipmentTabs.Reset();
    InventoryTabs.Reset();
    UE_LOG(Myth, Log, TEXT("InventoryVM cleared."));
}

TArray<TObjectPtr<UInventoryTabVM>> UInventoryVM::CreateTabs(
    TConstArrayView<FMythicInventorySlotEntry> Slots, TConstArrayView<int32> Indices, const FText &Fallback) {
    TArray<TObjectPtr<UInventoryTabVM>> Tabs;
    TMap<FGameplayTag, UInventoryTabVM *> Groups;
    const auto *Profile = OwningInventoryComponent->InventoryProfile.Get();
    for (int32 Index : Indices) {
        const auto &Entry = Slots[Index];
        auto *&Tab = Groups.FindOrAdd(Entry.GroupTag);
        if (!Tab) {
            const auto *Group = Profile ? Profile->SlotGroups.Find(Entry.GroupTag) : nullptr;
            Tab = NewObject<UInventoryTabVM>(this);
            Tab->Initialize(Group ? Group->GroupName : FText(), Group ? Group->Icon.Get() : nullptr,
                            Entry.GroupTag, Entry.bCanPlayerTake, Entry.bCanPlayerPut, {});
            Tabs.Add(Tab);
        }
        auto *Slot = NewObject<UItemSlotVM>(this);
        Slot->Initialize(Entry.SlottedItemInstance, this, Entry.SlotDefinition, Index);
        Tab->Slots.Add(Slot);
        AbsoluteIndexToSlotVM[Index] = Slot;
    }

    // Ties follow physical slot order, independent of the active language.
    if (Profile) {
        Algo::StableSortBy(Tabs, [Profile](const UInventoryTabVM *Tab) {
            const auto *Group = Profile->SlotGroups.Find(Tab->GroupTag);
            return Group ? Group->DisplayOrder : 0;
        });
    }
    for (int32 Index = 0; Index < Tabs.Num(); ++Index) {
        auto &Tab = *Tabs[Index];
        if (Tab.GetTabName().IsEmptyOrWhitespace()) {
            Tab.SetTabName(Tabs.Num() == 1 ? Fallback : FText::Format(
                NSLOCTEXT("MythicInventory", "UnnamedGroup", "{0} {1}"), Fallback, FText::AsNumber(Index + 1)));
        }
    }
    return Tabs;
}

UItemSlotVM *UInventoryVM::FindSlotByItemGuid(const FGuid &ItemGuid) const {
    if (!ItemGuid.IsValid()) {
        return nullptr;
    }

    for (UItemSlotVM *SlotVM : AbsoluteIndexToSlotVM) {
        const UMythicItemInstance *Item = SlotVM ? SlotVM->TryGetItemInstance() : nullptr;
        if (Item && Item->GetItemInstanceGuid() == ItemGuid) {
            return SlotVM;
        }
    }
    return nullptr;
}

void UInventoryVM::OpenBackpack() {
    // Changing groups during a trade could put the next input on a different item.
    if (!SelectionVM || bChoseCategory) return;
    // Coins occupy real pockets. They should not take focus from the goods they paid for.
    const auto Goods = [](const UItemSlotVM *Slot) {
        return Slot && Slot->GetQuantity() > 0 && !Slot->GetItemType().MatchesTag(ITEMIZATION_TYPE_CURRENCY);
    };
    auto *Current = SelectionVM->GetSelectedTabVM();
    if (Current) {
        const auto *Selected = SelectionVM->GetSelectedSlotVM();
        if (Goods(Selected) && Current->Slots.Contains(Selected)) return;
        if (const auto *First = Current->Slots.FindByPredicate(Goods)) {
            SelectionVM->SetSelectedSlotVM(First->Get());
            return;
        }
    }
    for (UInventoryTabVM *Tab : InventoryTabs) {
        if (const auto *First = Tab->Slots.FindByPredicate(Goods)) {
            SelectionVM->SetSelectedTabVM(Tab);
            SelectionVM->SetSelectedSlotVM(First->Get());
            return;
        }
    }
}

FText UInventoryVM::PocketQuantity(const UItemSlotVM &Pocket) const {
    // The purse already shows a single coin stack. Split stacks need their own amounts for transfers.
    if (Pocket.GetItemType().MatchesTag(ITEMIZATION_TYPE_CURRENCY) && Pocket.GetQuantity() == TotalCurrency) {
        return FText::GetEmpty();
    }
    return Pocket.GetQuantityText();
}

void UInventoryVM::InitializeFromInventoryComponent(UMythicInventoryComponent *InInventoryComponent) {
    const bool bSameOwner = SelectionVM && GetOwningInventoryComponent() == InInventoryComponent;
    if (!bSameOwner) bChoseCategory = false;
    const auto *Previous = bSameOwner ? SelectionVM->GetSelectedTabVM() : nullptr;
    const FGameplayTag Group = Previous ? Previous->GetGroupTag() : FGameplayTag();
    const auto *Selected = Previous ? SelectionVM->GetSelectedSlotVM() : nullptr;
    const int32 SelectedIndex = Selected ? Selected->GetAbsoluteIndex() : INDEX_NONE;
    Clear();
    SetOwningInventoryComponent(InInventoryComponent);

    if (InInventoryComponent == nullptr) {
        return;
    }

    const auto &AllSlots = InInventoryComponent->GetAllSlots();

    AbsoluteIndexToSlotVM.SetNum(AllSlots.Num());
    TArray<int32> Carried;
    TArray<int32> Worn;
    for (int32 Index = 0; Index < AllSlots.Num(); ++Index) {
        const auto &Entry = AllSlots[Index];
        if (Entry.SlotDefinition) (Entry.IsGearSlot() ? Worn : Carried).Add(Index);
    }

    SetInventoryTabs(CreateTabs(AllSlots, Carried, NSLOCTEXT("MythicInventory", "CarriedGroup", "Items")));
    SetEquipmentTabs(CreateTabs(AllSlots, Worn, NSLOCTEXT("MythicInventory", "WornGroup", "Equipment")));

    if (!SelectionVM) {
        SelectionVM = NewObject<UInventorySelectionVM>(this);
    }

    UE_LOG(Myth, Log, TEXT("InventoryVM initialized from inventory component: %s"), *InInventoryComponent->GetName());

    if (!InventoryTabs.IsEmpty()) {
        const auto *Found = InventoryTabs.FindByPredicate([Group](const auto &Tab) { return Tab->GetGroupTag() == Group; });
        if (!Found) bChoseCategory = false;
        const auto &Active = Found ? *Found : InventoryTabs[0];
        SelectionVM->SetSelectedTabVM(Active);
        if (!Active->Slots.IsEmpty()) {
            const auto *Slot = Active->Slots.FindByPredicate([SelectedIndex](const auto &VM) {
                return VM->GetAbsoluteIndex() == SelectedIndex;
            });
            SelectionVM->SetSelectedSlotVM(Slot ? Slot->Get() : Active->Slots[0].Get());
        }
    }

    RefreshAggregates(InInventoryComponent);
}

void UInventoryVM::SetTransactionLocked(bool bInLocked) {
    if (bTransactionLocked != bInLocked) {
        bTransactionLocked = bInLocked;
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(bTransactionLocked);

        if (bTransactionLocked) {
            if (UMythicInventoryComponent* Comp = GetOwningInventoryComponent()) {
                if (UWorld* World = Comp->GetWorld()) {
                    World->GetTimerManager().SetTimer(
                        TransactionLockTimerHandle,
                        this,
                        &UInventoryVM::ClearTransactionLock,
                        0.5f,
                        false
                    );
                }
            }
        } else {
            if (UMythicInventoryComponent* Comp = GetOwningInventoryComponent()) {
                if (UWorld* World = Comp->GetWorld()) {
                    World->GetTimerManager().ClearTimer(TransactionLockTimerHandle);
                }
            }
        }
    }
}

bool UInventoryVM::GetTransactionLocked() const {
    return bTransactionLocked;
}

void UInventoryVM::ClearTransactionLock() {
    SetTransactionLocked(false);
}

void UInventoryVM::RefreshSlotFromInventory(UMythicInventoryComponent *Inventory, int32 AbsoluteIndex) {
    RefreshSlotsFromInventory(Inventory, MakeArrayView(&AbsoluteIndex, 1));
}

void UInventoryVM::RefreshSlotsFromInventory(UMythicInventoryComponent *Inventory, TConstArrayView<int32> ChangedIndices) {
    if (!Inventory || ChangedIndices.IsEmpty()) return;
    for (const int32 Index : ChangedIndices) RefreshSlotView(Inventory, Index);
    RefreshAggregates(Inventory);
}

void UInventoryVM::RefreshSlotView(UMythicInventoryComponent *Inventory, int32 AbsoluteIndex) {
    if (GetTransactionLocked()) {
        SetTransactionLocked(false);
    }

    if (!AbsoluteIndexToSlotVM.IsValidIndex(AbsoluteIndex)) {
        return;
    }
    UItemSlotVM *SlotVM = AbsoluteIndexToSlotVM[AbsoluteIndex];
    if (!IsValid(SlotVM)) {
        return;
    }

    FMythicInventorySlotEntry Entry;
    if (!Inventory->GetSlotEntry(AbsoluteIndex, Entry)) {
        return;
    }

    if (Entry.SlotDefinition) {
        SlotVM->Initialize(Entry.SlottedItemInstance, this, Entry.SlotDefinition, AbsoluteIndex);
        UE_LOG(Myth, Verbose, TEXT("Slot %d refreshed from inventory."), AbsoluteIndex);
    }
    else {
        auto Owner = Inventory->GetOwner();
        auto OwnerName = Owner ? Owner->GetName() : TEXT("NoOwner");
        UE_LOG(Myth, Error, TEXT("Slot %d has no definition for %s's inventory"), AbsoluteIndex, *OwnerName);
        SlotVM->Initialize(Entry.SlottedItemInstance, this, nullptr, AbsoluteIndex);
    }

}

void UInventoryVM::RefreshAllItemsFromInventory(UMythicInventoryComponent *Inventory) {
    if (!Inventory) {
        return;
    }
    const int32 Total = Inventory->GetNumSlots();
    for (int32 AbsIdx = 0; AbsIdx < Total; ++AbsIdx) {
        if (AbsoluteIndexToSlotVM.IsValidIndex(AbsIdx) && AbsoluteIndexToSlotVM[AbsIdx] != nullptr) {
            RefreshSlotView(Inventory, AbsIdx);
        }
    }

    RefreshAggregates(Inventory);
    UE_LOG(Myth, Log, TEXT("All inventory slots refreshed from inventory."));
}

void UInventoryVM::RefreshAggregates(UMythicInventoryComponent *Inventory) {
    if (!Inventory) {
        return;
    }

    const auto &AllSlots = Inventory->GetAllSlots();

    float ComputedWeight = Inventory->GetTotalCarriedWeight();
    SetTotalWeight(ComputedWeight);

    SetTotalCurrency(Inventory->GetTotalCurrency());

    int32 NumUsed = 0;
    int32 NumTotal = 0;
    for (const FMythicInventorySlotEntry &Entry : AllSlots) {
        if (Entry.IsGearSlot()) {
            continue;
        }
        if (!Entry.SlotDefinition) {
            continue;
        }
        ++NumTotal;
        if (Entry.SlottedItemInstance != nullptr) {
            ++NumUsed;
        }
    }
    SetUsedSlots(NumUsed);
    SetTotalSlots(NumTotal);
}

void UInventorySelectionVM::SetSelectedTabVM(UInventoryTabVM *InSelectedTabVM) {
    if (UE_MVVM_SET_PROPERTY_VALUE(SelectedTabVM, InSelectedTabVM)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SelectedTabVM);
        UE_LOG(Myth, Verbose, TEXT("InventorySelectionVM: Selected tab VM set to: %s"),
               InSelectedTabVM ? *InSelectedTabVM->GetTabName().ToString() : TEXT("None"));
    }
}

UInventoryTabVM *UInventorySelectionVM::GetSelectedTabVM() const {
    return SelectedTabVM;
}

void UInventorySelectionVM::SetSelectedSlotVM(UItemSlotVM *InSelectedSlotVM) {
    if (UE_MVVM_SET_PROPERTY_VALUE(SelectedSlotVM, InSelectedSlotVM)) {
        UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SelectedSlotVM);
        UE_LOG(Myth, Verbose, TEXT("InventorySelectionVM: Selected slot VM set to index: %d"),
               InSelectedSlotVM ? InSelectedSlotVM->GetAbsoluteIndex() : -1);
    }
}

UItemSlotVM *UInventorySelectionVM::GetSelectedSlotVM() const {
    return SelectedSlotVM;
}
