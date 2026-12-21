#include "MythicInventoryComponent.h"
#include "Algo/BinarySearch.h"
#include "Fragments/Actionable/AttackFragment.h"
#include "Fragments/Actionable/ConsumableEffectFragment.h"
#include "Fragments/Actionable/ConsumableActionFragment.h"
#include "Fragments/Passive/DurabilityFragment.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Settings/MythicCombatSettings.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "MythicItemInstance.h"
#include "MythicItemFactorySubsystem.h"
#include "Misc/ScopeExit.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/MythicDataAsset.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Mythic/Mythic.h"
#include "Mythic/Itemization/Loot/MythicLootManagerSubsystem.h"
#include "ViewModels/InventoryVM.h"
#include "ItemDefinition.h"
#include "Mythic/Player/MythicPlayerController.h"
#include "Mythic/Player/MythicCharacter.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Internationalization/Text.h"
#include "Fragments/ActionableItemFragment.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "UI/HUD/MythicHudNotice.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

TRACE_DECLARE_INT_COUNTER(MythicArmorWearVisited, TEXT("Mythic/Combat/ArmorWearVisited"));
TRACE_DECLARE_INT_COUNTER(MythicArmorBreakBatches, TEXT("Mythic/Combat/ArmorBreakBatches"));

namespace {

FString StableAuthoredItemName(const UItemDefinition *Definition) {
    if (!Definition) {
        return FString();
    }
    if (const FString *Source = FTextInspector::GetSourceString(Definition->Name)) {
        return *Source;
    }
    return FString();
}

int32 CompareGuidTuple(const FGuid &Left, const FGuid &Right) {
    if (Left.A != Right.A) return Left.A < Right.A ? -1 : 1;
    if (Left.B != Right.B) return Left.B < Right.B ? -1 : 1;
    if (Left.C != Right.C) return Left.C < Right.C ? -1 : 1;
    if (Left.D != Right.D) return Left.D < Right.D ? -1 : 1;
    return 0;
}

} // namespace

UMythicInventoryComponent::UMythicInventoryComponent(const FObjectInitializer &OI) :
    Super(OI) {
    SetIsReplicatedByDefault(true);
    SetIsReplicated(true);
    this->bReplicateUsingRegisteredSubObjectList = true;

    Slots.SetOwningInventory(this);
}

void FMythicInventorySlotEntry::ClientUpdateActiveState(UMythicInventoryComponent* Owner) {
    bool bChanged = ClientLastKnownItem != SlottedItemInstance || bClientLastKnownEquipmentEffects != AppliesEquipmentEffects();
    UE_LOG(Myth, VeryVerbose, TEXT("ClientUpdateActiveState: Slot Item: %s, LastKnown: %s, SlotDomain: %d, Changed: %d"),
           SlottedItemInstance ? *SlottedItemInstance->GetName() : TEXT("Null"),
           ClientLastKnownItem ? *ClientLastKnownItem->GetName() : TEXT("Null"),
           static_cast<int32>(SlotDomain),
           bChanged);

    if (bChanged) {
        if (bClientLastKnownEquipmentEffects && IsValid(ClientLastKnownItem)) {
            UE_LOG(Myth, Verbose, TEXT("ClientUpdateActiveState: Deactivating Old Item: %s"), *ClientLastKnownItem->GetName());
            ClientLastKnownItem->OnClientInactiveItem();

            if (Owner && Owner->GetOwner()) {
                if (AMythicCharacter* CharOwner = Cast<AMythicCharacter>(Owner->GetOwner())) {
                    if (SlotDefinition) {
                        CharOwner->RemoveLocalEquipmentMesh(SlotDefinition->SlotType);
                    }
                }
            }
        }

        if (AppliesEquipmentEffects() && IsValid(SlottedItemInstance)) {
            UE_LOG(Myth, Verbose, TEXT("ClientUpdateActiveState: Activating New Item: %s"), *SlottedItemInstance->GetName());
            SlottedItemInstance->OnClientActiveItem();

            if (Owner && Owner->GetOwner()) {
                if (AMythicCharacter* CharOwner = Cast<AMythicCharacter>(Owner->GetOwner())) {
                    if (SlotDefinition) {
                        if (UItemDefinition* ItemDef = SlottedItemInstance->GetItemDefinition()) {
                            if (USkeletalMesh* EquipMesh = ItemDef->EquippedMesh.LoadSynchronous()) {
                                CharOwner->ApplyLocalEquipmentMesh(EquipMesh, SlotDefinition->SlotType);
                            }
                        }
                    }
                }
            }
        }

        ClientLastKnownItem = SlottedItemInstance;
        bClientLastKnownEquipmentEffects = AppliesEquipmentEffects();
    }
}

void FMythicInventorySlotEntry::ServerUpdateActiveState() {
    if (AppliesEquipmentEffects() && IsValid(SlottedItemInstance)) {
        SlottedItemInstance->OnActiveItem();
    }
}

void FMythicInventorySlotEntry::Clear() {
    if (SlottedItemInstance) {
        this->SlottedItemInstance->SetInventory(nullptr, INDEX_NONE);
        this->SlottedItemInstance = nullptr;
    }
}

void FMythicInventoryFastArray::PostReplicatedAdd(const TArrayView<int32> &AddedIndices, int32 FinalSize) {
    if (Owner) {
        UE_LOG(Myth, Verbose, TEXT("FastArray: PostReplicatedAdd called with %d indices"), AddedIndices.Num());
        Owner->HandleSlotsAdded(AddedIndices, FinalSize);
    }
}

void FMythicInventoryFastArray::PostReplicatedChange(const TArrayView<int32> &ChangedIndices, int32 FinalSize) {
    if (Owner) {
        UE_LOG(Myth, Verbose, TEXT("FastArray: PostReplicatedChange called with %d indices"), ChangedIndices.Num());
        Owner->HandleSlotsChanged(ChangedIndices, FinalSize);
    }
}

void FMythicInventoryFastArray::PreReplicatedRemove(const TArrayView<int32> &RemovedIndices, int32 FinalSize) {
    if (Owner) {
        UE_LOG(Myth, Verbose, TEXT("FastArray: PreReplicatedRemove called with %d indices"), RemovedIndices.Num());
        Owner->HandleSlotsRemoved(RemovedIndices, FinalSize);
    }
}

void FMythicInventoryFastArray::AddSlot(const FMythicInventorySlotEntry &NewSlot) {
    FMythicInventorySlotEntry &AddedItem = Items.Add_GetRef(NewSlot);
    MarkItemDirty(AddedItem);

    if (Owner && Owner->GetNetMode() != NM_Client) {
        int32 AddedIndex = Items.Num() - 1;
        PostReplicatedAdd(TArrayView<int32>(&AddedIndex, 1), Items.Num());
    }
}

void FMythicInventoryFastArray::AddSlotSilent(const FMythicInventorySlotEntry &NewSlot) {
    FMythicInventorySlotEntry &AddedItem = Items.Add_GetRef(NewSlot);
    MarkItemDirty(AddedItem);
}

void FMythicInventoryFastArray::NotifyServerBatchAdded(int32 StartIndex) {
    if (!Owner || Owner->GetNetMode() == NM_Client || Items.Num() <= StartIndex) {
        return;
    }
    TArray<int32> AddedIndices;
    AddedIndices.Reserve(Items.Num() - StartIndex);
    for (int32 i = StartIndex; i < Items.Num(); ++i) {
        AddedIndices.Add(i);
    }
    PostReplicatedAdd(AddedIndices, Items.Num());
}

void FMythicInventoryFastArray::RemoveSlotAt(int32 Index) {
    if (Items.IsValidIndex(Index)) {
        if (Owner && Owner->GetNetMode() != NM_Client) {
            int32 RemovedIndex = Index;
            PreReplicatedRemove(TArrayView<int32>(&RemovedIndex, 1), Items.Num() - 1);
        }

        Items.RemoveAt(Index);

        for (int32 i = Index; i < Items.Num(); ++i) {
            if (IsValid(Items[i].SlottedItemInstance)) {
                Items[i].SlottedItemInstance->SetInventory(Owner, i);
            }
            MarkItemDirty(Items[i]);
        }
        MarkArrayDirty();
    }
}

void FMythicInventoryFastArray::ModifySlotAtIndex(int32 Index, const TFunction<void(FMythicInventorySlotEntry &SlotData)> &Modifier) {
    if (Items.IsValidIndex(Index)) {
        Modifier(Items[Index]);
        MarkItemDirty(Items[Index]);

        if (Owner && Owner->GetNetMode() != NM_Client) {
            int32 ChangedIndex = Index;
            PostReplicatedChange(TArrayView<int32>(&ChangedIndex, 1), Items.Num());
        }
    }
}

void UMythicInventoryComponent::SetupLocalViewModel() {
    if (GetWorld() && GetWorld()->GetNetMode() == NM_DedicatedServer) {
        return;
    }

    const bool bWasNull = (ViewModel == nullptr);
    if (!IsValid(ViewModel)) {
        ViewModel = NewObject<UInventoryVM>(this);
    }
    if (IsValid(ViewModel)) {
        ViewModel->InitializeFromInventoryComponent(this);
        if (bWasNull) {
            OnViewModelCreated.Broadcast();
        }
    }
}

void UMythicInventoryComponent::BeginPlay() {
    Super::BeginPlay();

    Slots.Owner = this;

    if (GetOwner()->HasAuthority() && Slots.Num() == 0) {
        InitializeSlots();
    }

    SetupLocalViewModel();
}

void UMythicInventoryComponent::OnRep_Slots() {
    Slots.Owner = this;
}

void FMythicInventorySlotEntry::VisitProfile(const UInventoryProfile &Profile, TFunctionRef<void(const FMythicInventorySlotEntry &)> Add) {
    for (const auto &GroupPair : Profile.SlotGroups) {
        const FGameplayTag &GroupTag = GroupPair.Key;
        const FInventorySlotGroup &Group = GroupPair.Value;

        int32 EntryIndex = 0;
        for (const FInventoryProfileEntry &Entry : Group.Slots) {
            if (!Entry.SlotDefinition) {
                UE_LOG(Myth, Error, TEXT("SlotDefinition is null in group %s on %s"),
                       *GroupTag.ToString(), *Profile.GetName());
                ++EntryIndex;
                continue;
            }

            for (int32 i = 0; i < Entry.Count; ++i) {
                FMythicInventorySlotEntry SlotEntry;
                SlotEntry.SlotDefinition = Entry.SlotDefinition;
                SlotEntry.SlotDomain = Group.SlotDomain;
                SlotEntry.bAppliesEquipmentEffects = Group.bAppliesEquipmentEffects;
                SlotEntry.GroupTag = GroupTag;
                SlotEntry.EntryIndex = EntryIndex;
                SlotEntry.bRequireUniqueInEntry = Entry.bRequireUniqueItems;
                SlotEntry.bCanPlayerTake = Group.bCanPlayerTake;
                SlotEntry.bCanPlayerPut = Group.bCanPlayerPut;

                Add(SlotEntry);
            }
            ++EntryIndex;
        }
    }
}

void UMythicInventoryComponent::InitializeSlots() {
    if (IsOwnerMutationFrozen(GetOwner())) return;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("InitializeSlots:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("InitializeSlots:: Called without Authority!"));

    const int32 OldSlotsSize = Slots.Num();

    if (!InventoryProfile) {
        UE_LOG(Myth, Warning, TEXT("[InitializeSlots] No profile assigned to inventory component on %s"), *lOwner->GetName());
        return;
    }

    if (!TryResetSlots()) {
        UE_LOG(Myth, Error, TEXT("Cannot replace the inventory on %s while equipment is still active."), *lOwner->GetName());
        return;
    }
    FMythicInventorySlotEntry::VisitProfile(*InventoryProfile, [&](const auto &Slot) { Slots.AddSlotSilent(Slot); });
    Slots.NotifyServerBatchAdded(0);

    const int32 NewSlotsSize = Slots.Num();
    UE_LOG(Myth, Verbose, TEXT("Initialized Inventory from %d to %d slots"), OldSlotsSize, NewSlotsSize);

    if (OldSlotsSize != NewSlotsSize) {
        OnInventorySizeChanged.Broadcast(NewSlotsSize, OldSlotsSize);
    }
    else {
        if (IsValid(ViewModel)) {
            ViewModel->RefreshAllItemsFromInventory(this);
        }
    }
}

bool UMythicInventoryComponent::CanAcceptItemType(const FGameplayTag &ItemType) const {
    for (const auto &Slot : Slots.Items) {
        if (Slot.SlotDefinition) {
            if (Slot.SlotDefinition->WhitelistedItemTypes.Num() == 0 || ItemType.MatchesAny(Slot.SlotDefinition->WhitelistedItemTypes)) {
                return true;
            }
        }
    }
    return false;
}

bool UMythicInventoryComponent::CanSlotAcceptItem(
    const int32 SlotIndex,
    UMythicItemInstance *ItemInstance,
    const bool bFromPlayer,
    const UMythicItemInstance *IgnoredUniqueItem) const {
    if (!Slots.IsValidIndex(SlotIndex) || !ItemInstance) {
        return false;
    }
    const FMythicInventorySlotEntry &Slot = Slots.Items[SlotIndex];

    if (bFromPlayer && !Slot.bCanPlayerPut) {
        return false;
    }

    if (!SlotWhitelistAccepts(SlotIndex, ItemInstance)) {
        return false;
    }

    if (bFromPlayer && Slot.AppliesEquipmentEffects()) {
        if (const UItemDefinition *Def = ItemInstance->GetItemDefinition()) {
            if (Def->RequiredEquipTag.IsValid()) {
                FGameplayTagContainer OwnerTags;
                if (UAbilitySystemComponent *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner())) {
                    ASC->GetOwnedGameplayTags(OwnerTags);
                }
                if (!MeetsEquipRequirement(Def->RequiredEquipTag, OwnerTags)) {
                    return false;
                }
            }
        }
    }

    return Slot.AllowsCopy(Slots.Items, *ItemInstance, IgnoredUniqueItem);
}

bool FMythicInventorySlotEntry::AllowsCopy(TConstArrayView<FMythicInventorySlotEntry> Layout,
        const UMythicItemInstance &Item, const UMythicItemInstance *Ignored) const {
    if (!bRequireUniqueInEntry || !Item.GetItemDefinition()) return true;
    for (const auto &Other : Layout) {
        if (&Other != this && Other.GroupTag == GroupTag && Other.EntryIndex == EntryIndex
            && Other.SlottedItemInstance && Other.SlottedItemInstance != Ignored
            && Other.SlottedItemInstance->GetItemDefinition() == Item.GetItemDefinition()) return false;
    }
    return true;
}

bool UMythicInventoryComponent::MeetsEquipRequirement(const FGameplayTag &RequiredTag, const FGameplayTagContainer &OwnerTags) {
    return !RequiredTag.IsValid() || OwnerTags.HasTag(RequiredTag);
}

bool UMythicInventoryComponent::SlotWhitelistAccepts(int32 SlotIndex, const UMythicItemInstance *Inst) const {
    return Slots.IsValidIndex(SlotIndex) && Inst && Slots.Items[SlotIndex].AcceptsType(*Inst);
}

bool FMythicInventorySlotEntry::AcceptsType(const UMythicItemInstance &Item) const {
    if (!SlotDefinition || SlotDefinition->WhitelistedItemTypes.IsEmpty()) return true;
    FGameplayTagContainer Probe;
    Item.GetTypeProbe(Probe);
    return Probe.HasAny(SlotDefinition->WhitelistedItemTypes);
}

UMythicItemInstance *UMythicInventoryComponent::ReleaseFromSlot(int32 SlotIndex) {
    checkf(GetOwner() && GetOwner()->HasAuthority(), TEXT("ReleaseFromSlot is server-only."));

    if (!Slots.IsValidIndex(SlotIndex)) {
        return nullptr;
    }

    UMythicItemInstance *Inst = Slots.Items[SlotIndex].SlottedItemInstance;
    if (!Inst) {
        return nullptr;
    }

    if (!SetItemInSlot(SlotIndex, nullptr)) {
        return nullptr;
    }
    return Inst;
}

UMythicItemInstance *UMythicInventoryComponent::GetItem(int32 SlotIndex) {
    return Slots.GetItemInSlot(SlotIndex);
}

bool UMythicInventoryComponent::TryTransferToSlot(UMythicItemInstance *ItemInstance, int32 TargetSlotIndex) {
    if (!ItemInstance || !Slots.IsValidIndex(TargetSlotIndex)) {
        return false;
    }
    UMythicInventoryComponent *OldInventory = ItemInstance->GetInventoryComponent();
    const int32 OldItemSlot = ItemInstance->GetSlot();
    if (OldInventory == this && OldItemSlot == TargetSlotIndex
        && Slots.Items[TargetSlotIndex].SlottedItemInstance == ItemInstance) {
        return true;
    }
    if (Slots.Items[TargetSlotIndex].SlottedItemInstance) {
        return false;
    }

    TArray<FStagedSlotMutation> Mutations;
    if (OldInventory) {
        if (!OldInventory->Slots.IsValidIndex(OldItemSlot)
            || OldInventory->Slots.Items[OldItemSlot].SlottedItemInstance != ItemInstance) {
            return false;
        }
        Mutations.Add({OldInventory, OldItemSlot, ItemInstance, nullptr});
    }
    Mutations.Add({this, TargetSlotIndex, nullptr, ItemInstance});
    return CommitSlotMutationsTransactional(Mutations);
}

bool UMythicInventoryComponent::SetItemInSlot(int32 SlotIndex, UMythicItemInstance *NewItemInstance) {
    checkf(GetOwner()->HasAuthority(), TEXT("This function is server-only."));

    return SetItemInSlotInternal(SlotIndex, NewItemInstance);
}

bool UMythicInventoryComponent::TryRestoreSlots(TConstArrayView<FMythicInventoryRestoreSlot> Restored) {
    if (!IsInGameThread() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority()
        || Restored.Num() > Slots.Num()) {
        return false;
    }

    TArray<FStagedSlotMutation> Plan;
    Plan.Reserve(Restored.Num());
    TBitArray<> Mapped(false, Slots.Num());
    TSet<FGuid> Identities;
    Identities.Reserve(Restored.Num());
    for (const auto &Row : Restored) {
        if (!Slots.IsValidIndex(Row.TargetIndex) || Mapped[Row.TargetIndex]) {
            return false;
        }
        Mapped[Row.TargetIndex] = true;
        auto *Item = Row.Item.Get();
        if (Item) {
            if (!IsValid(Item) || Item->GetInventoryComponent() || Item->GetOwningActor() || !Item->GetItemDefinition()
                || !Item->GetItemInstanceGuid().IsValid()
                || Item->GetStacks() != UMythicItemInstance::ClampInitialStackQuantity(Item->GetStacks(), Item->GetItemDefinition()->StackSizeMax)) {
                return false;
            }
            bool bDuplicate = false;
            Identities.Add(Item->GetItemInstanceGuid(), &bDuplicate);
            if (bDuplicate) {
                return false;
            }
        }
        auto *Previous = Slots.Items[Row.TargetIndex].SlottedItemInstance.Get();
        if (Previous || Item) {
            Plan.Add({this, Row.TargetIndex, Previous, Item});
        }
    }
    // A profile can gain slots after saving. Retained items cannot share a GUID with a restored copy.
    if (Restored.Num() != Slots.Num()) {
        for (int32 Index = 0; Index < Slots.Num(); ++Index) {
            const auto *Retained = Slots.Items[Index].SlottedItemInstance.Get();
            if (!Mapped[Index] && Retained && Identities.Contains(Retained->GetItemInstanceGuid())) {
                return false;
            }
        }
    }
    return CommitRetiringItems(Plan);
}

int32 UMythicInventoryComponent::CountEmptyPickupSlots(int32 Needed) const {
    int32 Free = 0;
    for (const auto &Slot : Slots.Items) {
        if (Free >= Needed) break;
        if (Slot.IsEmptyPickupSlot()) ++Free;
    }
    return Free;
}

bool UMythicInventoryComponent::TryGrantStartingLoadout(uint32 CharacterSeed) {
    const auto &Loadout = UMythicLootSettings::Get().StartingLoadout;
    if (!GetOwner() || !GetOwner()->HasAuthority() || Loadout.IsEmpty() ||
        Slots.Items.ContainsByPredicate([](const auto &Slot) { return Slot.SlottedItemInstance != nullptr; })) {
        return false;
    }
    // Login can finish before the controller receives BeginPlay.
    if (Slots.Num() == 0) InitializeSlots();
    if (Slots.Num() < Loadout.Num()) return false;
    auto *Game = GetOwner()->GetGameInstance();
    auto *Factory = Game ? Game->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
    if (!Factory) return false;

    TArray<UMythicItemInstance *> Items;
    TArray<FGameplayTag> Equipment;
    Items.Reserve(Loadout.Num());
    Equipment.Reserve(Loadout.Num());
    for (const auto &Stack : Loadout) {
        FMythicCreateItemRequest Request;
        Request.OwningActor = GetOwner();
        Request.ItemDefinition = Stack.Definition.Get();
        Request.Quantity = Stack.Quantity;
        Request.ServerSeed = HashCombine(CharacterSeed, Items.Num());
        const auto Result = Factory->CreateItemReady(Request);
        if (!Result.IsSuccess() || Result.Item->GetStacks() != Request.Quantity) {
            UE_LOG(Myth, Error, TEXT("Starting loadout could not create %s (%s)"),
                   *Stack.Definition.ToString(), *Result.DiagnosticCode.ToString());
            return false;
        }
        Items.Add(Result.Item.Get());
        Equipment.Add(Stack.Equipment);
    }
    return TryFillEmptySlots(Items, Equipment, false);
}

bool UMythicInventoryComponent::TryInsertItemsIntoEmptyCarriedSlots(TConstArrayView<UMythicItemInstance *> Items, bool bMoveFromSourceSlots) {
    return TryFillEmptySlots(Items, {}, bMoveFromSourceSlots);
}

bool UMythicInventoryComponent::TryFillEmptySlots(TConstArrayView<UMythicItemInstance *> Items,
                                                 TConstArrayView<FGameplayTag> Equipment, bool bMoveFromSourceSlots) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || Items.IsEmpty() || Items.Num() > Slots.Num()) {
        return false;
    }
    TArray<FStagedSlotMutation, TInlineAllocator<2>> Plan;
    Plan.Reserve(bMoveFromSourceSlots ? Items.Num() * 2 : Items.Num());
    TBitArray<> Reserved(false, Slots.Num());
    for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex) {
        UMythicItemInstance *Item = Items[ItemIndex];
        const FGameplayTag Group = Equipment.IsValidIndex(ItemIndex) ? Equipment[ItemIndex] : FGameplayTag();
        if (!IsValid(Item)) {
            return false;
        }
        if (UMythicInventoryComponent *Source = Item->GetInventoryComponent()) {
            if (!bMoveFromSourceSlots || Source == this || !Source->CanPlayerTakeFromSlot(Item->GetSlot())) {
                return false;
            }
            Plan.Add({Source, Item->GetSlot(), Item, nullptr});
        }
        int32 TargetSlot = INDEX_NONE;
        for (int32 Index = 0; Index < Slots.Num(); ++Index) {
            const FMythicInventorySlotEntry &Slot = Slots.Items[Index];
            const bool bFits = Group.IsValid()
                ? Slot.GroupTag == Group && Slot.IsGearSlot() && !Slot.SlottedItemInstance
                : Slot.IsEmptyPickupSlot();
            if (!Reserved[Index] && bFits && CanSlotAcceptItem(Index, Item)) {
                TargetSlot = Index;
                break;
            }
        }
        if (TargetSlot == INDEX_NONE) {
            return false;
        }
        Reserved[TargetSlot] = true;
        Plan.Add({this, TargetSlot, nullptr, Item});
    }
    return CommitSlotMutationsTransactional(Plan);
}

bool UMythicInventoryComponent::SetItemInSlotInternal(int32 SlotIndex, UMythicItemInstance *NewItemInstance) {
    if (!Slots.IsValidIndex(SlotIndex)) {
        return false;
    }

    UMythicItemInstance *CurrentItem = Slots.Items[SlotIndex].SlottedItemInstance;
    if (CurrentItem == NewItemInstance) {
        return true;
    }
    if (CurrentItem && NewItemInstance) {
        UE_LOG(Myth, Warning, TEXT("There is already an item in this slot"));
        return false;
    }
    const FStagedSlotMutation Mutation{this, SlotIndex, CurrentItem, NewItemInstance};
    return CommitSlotMutationsTransactional(MakeArrayView(&Mutation, 1));
}

bool UMythicInventoryComponent::ValidateFinalSlotLayout(
    const TConstArrayView<FStagedSlotMutation> Mutations) {
    if (Mutations.IsEmpty()) {
        return true;
    }

    TSet<UMythicInventoryComponent *> AffectedInventories;
    for (int32 Index = 0; Index < Mutations.Num(); ++Index) {
        const FStagedSlotMutation &Mutation = Mutations[Index];
        if (!Mutation.Inventory || !Mutation.Inventory->GetOwner()
            || !Mutation.Inventory->GetOwner()->HasAuthority()
            || !Mutation.Inventory->Slots.IsValidIndex(Mutation.SlotIndex)
            || Mutation.Inventory->Slots.Items[Mutation.SlotIndex].SlottedItemInstance != Mutation.ExpectedItem) {
            return false;
        }
        for (int32 OtherIndex = Index + 1; OtherIndex < Mutations.Num(); ++OtherIndex) {
            if (Mutations[OtherIndex].Inventory == Mutation.Inventory
                && Mutations[OtherIndex].SlotIndex == Mutation.SlotIndex) {
                return false;
            }
        }
        if (Mutation.ProposedItem && (IsItemMutationFrozen(Mutation.ProposedItem)
            || !Mutation.Inventory->SlotWhitelistAccepts(Mutation.SlotIndex, Mutation.ProposedItem))) {
            return false;
        }
        AffectedInventories.Add(Mutation.Inventory);
    }

    auto FindProposedItem = [&Mutations](UMythicInventoryComponent *Inventory, const int32 SlotIndex,
                                         UMythicItemInstance *Current) {
        for (const FStagedSlotMutation &Mutation : Mutations) {
            if (Mutation.Inventory == Inventory && Mutation.SlotIndex == SlotIndex) {
                return Mutation.ProposedItem;
            }
        }
        return Current;
    };

    // A currently owned item may only enter a new destination if its source slot is part of this same transaction.
    for (const FStagedSlotMutation &Mutation : Mutations) {
        UMythicItemInstance *Proposed = Mutation.ProposedItem;
        UMythicInventoryComponent *CurrentInventory = Proposed ? Proposed->GetInventoryComponent() : nullptr;
        if (!CurrentInventory) {
            continue;
        }
        const int32 CurrentSlot = Proposed->GetSlot();
        bool bCurrentSlotParticipates = false;
        for (const FStagedSlotMutation &SourceMutation : Mutations) {
            bCurrentSlotParticipates |= SourceMutation.Inventory == CurrentInventory
                && SourceMutation.SlotIndex == CurrentSlot && SourceMutation.ExpectedItem == Proposed;
        }
        if (!bCurrentSlotParticipates) {
            return false;
        }
    }

    TSet<UMythicItemInstance *> FinalItems;
    for (UMythicInventoryComponent *Inventory : AffectedInventories) {
        for (int32 SlotIndex = 0; SlotIndex < Inventory->Slots.Num(); ++SlotIndex) {
            const FMythicInventorySlotEntry &Slot = Inventory->Slots.Items[SlotIndex];
            UMythicItemInstance *FinalItem = FindProposedItem(Inventory, SlotIndex, Slot.SlottedItemInstance);
            if (!FinalItem) {
                continue;
            }
            if (FinalItems.Contains(FinalItem)) {
                return false;
            }
            FinalItems.Add(FinalItem);

            if (!Slot.bRequireUniqueInEntry || !FinalItem->GetItemDefinition()) {
                continue;
            }
            for (int32 OtherSlotIndex = SlotIndex + 1; OtherSlotIndex < Inventory->Slots.Num(); ++OtherSlotIndex) {
                const FMythicInventorySlotEntry &OtherSlot = Inventory->Slots.Items[OtherSlotIndex];
                UMythicItemInstance *OtherFinal = FindProposedItem(
                    Inventory, OtherSlotIndex, OtherSlot.SlottedItemInstance);
                if (OtherSlot.GroupTag == Slot.GroupTag && OtherSlot.EntryIndex == Slot.EntryIndex
                    && OtherFinal && OtherFinal->GetItemDefinition() == FinalItem->GetItemDefinition()) {
                    return false;
                }
            }
        }
    }
    return true;
}

UMythicAffixApplicationComponent *UMythicInventoryComponent::ResolveAffixApplicationComponent() const {
    auto FindApplication = [](AActor *Actor) -> UMythicAffixApplicationComponent * {
        return Actor ? Actor->FindComponentByClass<UMythicAffixApplicationComponent>() : nullptr;
    };
    AActor *OwnerActor = GetOwner();
    UMythicAffixApplicationComponent *Application = FindApplication(OwnerActor);
    if (!Application) {
        if (APawn *Pawn = Cast<APawn>(OwnerActor)) {
            Application = FindApplication(Pawn->GetPlayerState());
            if (AController *Controller = Pawn->GetController(); !Application && Controller) {
                Application = FindApplication(Controller);
                if (!Application) Application = FindApplication(Controller->GetPlayerState<APlayerState>());
            }
        }
        else if (AController *Controller = Cast<AController>(OwnerActor)) {
            Application = FindApplication(Controller->GetPlayerState<APlayerState>());
            if (!Application && Controller->GetPawn()) {
                Application = FindApplication(Controller->GetPawn()->GetPlayerState());
            }
        }
    }
    return Application ? Application : FindApplication(OwnerActor ? OwnerActor->GetOwner() : nullptr);
}

bool UMythicInventoryComponent::CommitSlotMutationsTransactional(
    const TConstArrayView<FStagedSlotMutation> Mutations) {
    for (const auto& Mutation : Mutations) if (!Mutation.Inventory || IsOwnerMutationFrozen(Mutation.Inventory->GetOwner())) return false;
    if (!ValidateFinalSlotLayout(Mutations)) {
        return false;
    }

    return CommitValidatedSlots(Mutations);
}

bool UMythicInventoryComponent::CommitValidatedSlots(TConstArrayView<FStagedSlotMutation> Mutations) {
    TArray<FMythicAffixEquipmentSlotOverride> EquipmentOverrides;
    UMythicAffixApplicationComponent *Application = nullptr;
    for (const FStagedSlotMutation &Mutation : Mutations) {
        const FMythicInventorySlotEntry &Slot = Mutation.Inventory->Slots.Items[Mutation.SlotIndex];
        if (Mutation.ExpectedItem == Mutation.ProposedItem
            || !Slot.AppliesEquipmentEffects()) {
            continue;
        }
        UMythicAffixApplicationComponent *CandidateApplication =
            Mutation.Inventory->ResolveAffixApplicationComponent();
        if (!CandidateApplication || (Application && CandidateApplication != Application)) {
            return false;
        }
        Application = CandidateApplication;
        EquipmentOverrides.Add({Mutation.Inventory, Mutation.SlotIndex, Mutation.ProposedItem});
    }

    // This is the only fallible mutation. Until it succeeds, slot pointers, item back-pointers, lifecycle state and
    // Fast Array dirtiness are all exactly the old transaction state.
    if (Application
        && !Application->ReconcileEquipmentMutationTransactional(EquipmentOverrides)) {
        return false;
    }

    TSet<UMythicItemInstance *> PreviouslyActiveItems;
    TSet<UMythicItemInstance *> ProposedActiveItems;
    for (const FStagedSlotMutation &Mutation : Mutations) {
        const FMythicInventorySlotEntry &Slot = Mutation.Inventory->Slots.Items[Mutation.SlotIndex];
        if (Mutation.ExpectedItem && Slot.AppliesEquipmentEffects()) {
            PreviouslyActiveItems.Add(Mutation.ExpectedItem);
        }
        if (Mutation.ProposedItem && Slot.AppliesEquipmentEffects()) {
            ProposedActiveItems.Add(Mutation.ProposedItem);
        }
    }
    for (UMythicItemInstance *PreviouslyActive : PreviouslyActiveItems) {
        if (PreviouslyActive && !ProposedActiveItems.Contains(PreviouslyActive)) {
            PreviouslyActive->OnInactiveItem();
        }
    }

    TSet<UMythicItemInstance *> DetachedItems;
    for (const FStagedSlotMutation &Mutation : Mutations) {
        if (Mutation.ExpectedItem && Mutation.ExpectedItem != Mutation.ProposedItem
            && !DetachedItems.Contains(Mutation.ExpectedItem)) {
            if (Mutation.Inventory->Slots.Items[Mutation.SlotIndex].AppliesEquipmentEffects()) {
                Mutation.Inventory->EquippedArmor.RemoveAll(
                    [&Mutation](const UDurabilityFragment *Fragment) {
                        return Fragment->GetOwningItemInstance() == Mutation.ExpectedItem;
                    });
            }
            Mutation.ExpectedItem->CommitInventoryBinding(nullptr, INDEX_NONE);
            DetachedItems.Add(Mutation.ExpectedItem);
        }
    }

    // Install every pointer before invoking inventory-change callbacks, so swaps/transfers never expose a partial
    // final layout to fragments. Replication is marked dirty only after all lifecycle callbacks complete.
    for (const FStagedSlotMutation &Mutation : Mutations) {
        if (Mutation.ProposedQuantity > 0) {
            Mutation.ProposedItem->Quantity = Mutation.ProposedQuantity;
        }
        Mutation.Inventory->Slots.Items[Mutation.SlotIndex].SlottedItemInstance = Mutation.ProposedItem;
    }
    for (const FStagedSlotMutation &Mutation : Mutations) {
        if (Mutation.ProposedItem && Mutation.ExpectedItem != Mutation.ProposedItem) {
            Mutation.ProposedItem->SetOwner(Mutation.Inventory);
            Mutation.ProposedItem->CommitInventoryBinding(Mutation.Inventory, Mutation.SlotIndex);
        }
    }

    for (const auto &Equipment : EquipmentOverrides) {
        if (Equipment.ProposedItem) {
            Equipment.Inventory->IndexEquippedArmor(*Equipment.ProposedItem);
        }
    }

    TArray<TPair<UMythicInventoryComponent *, UMythicItemInstance *>> NewlyEquippedItems;
    for (const FStagedSlotMutation &Mutation : Mutations) {
        const FMythicInventorySlotEntry &Slot = Mutation.Inventory->Slots.Items[Mutation.SlotIndex];
        if (Mutation.ProposedItem
            && ProposedActiveItems.Contains(Mutation.ProposedItem)
            && !PreviouslyActiveItems.Contains(Mutation.ProposedItem)
            && !NewlyEquippedItems.ContainsByPredicate(
                [&Mutation](const TPair<UMythicInventoryComponent *, UMythicItemInstance *> &Pair) {
                    return Pair.Value == Mutation.ProposedItem;
                })) {
            Mutation.ProposedItem->OnActiveItem();
            NewlyEquippedItems.Emplace(Mutation.Inventory, Mutation.ProposedItem);
        }
    }

    // Equipment telemetry is a slot-transaction concern, not an affix/attack-fragment concern. Emit once only
    // after every lifecycle callback observes the complete committed layout.
    for (const TPair<UMythicInventoryComponent *, UMythicItemInstance *> &Equipped : NewlyEquippedItems) {
        AActor *InventoryOwner = Equipped.Key ? Equipped.Key->GetOwner() : nullptr;
        AMythicPlayerController *PlayerController = Cast<AMythicPlayerController>(InventoryOwner);
        if (!PlayerController) {
            if (const APawn *Pawn = Cast<APawn>(InventoryOwner)) {
                PlayerController = Cast<AMythicPlayerController>(Pawn->GetController());
            }
        }
        if (PlayerController && Equipped.Value && Equipped.Value->GetItemDefinition()) {
            PlayerController->NotifyItemEquipped(Equipped.Value->GetItemDefinition());
        }
    }

    TMap<UMythicInventoryComponent *, TArray<int32>> ChangedSlotsByInventory;
    for (const FStagedSlotMutation &Mutation : Mutations) {
        if (Mutation.ExpectedItem == Mutation.ProposedItem) {
            if (Mutation.ProposedQuantity > 0) {
                Mutation.Inventory->NotifyItemInstanceUpdated(Mutation.SlotIndex, false);
            }
            continue;
        }
        Mutation.Inventory->Slots.MarkItemDirty(Mutation.Inventory->Slots.Items[Mutation.SlotIndex]);
        ChangedSlotsByInventory.FindOrAdd(Mutation.Inventory).Add(Mutation.SlotIndex);
    }
    for (TPair<UMythicInventoryComponent *, TArray<int32>> &Pair : ChangedSlotsByInventory) {
        Pair.Key->HandleSlotsChanged(Pair.Value, Pair.Key->Slots.Num());
    }
    return true;
}

void UMythicInventoryComponent::IndexEquippedArmor(UMythicItemInstance &Item) {
    UDurabilityFragment *Durability = nullptr;
    for (UItemFragment *Fragment : Item.GetFragmentsView()) {
        if (Cast<UAttackFragment>(Fragment)) {
            return;
        }
        if (!Durability) {
            Durability = Cast<UDurabilityFragment>(Fragment);
        }
    }
    if (Durability && Durability->GetMaxDurability() > 0) {
        const int32 Index = Algo::LowerBoundBy(EquippedArmor, Item.GetSlot(),
            [](const UDurabilityFragment *Fragment) { return Fragment->GetOwningItemInstance()->GetSlot(); });
        EquippedArmor.Insert(Durability, Index);
    }
}

void UMythicInventoryComponent::ServerApplyArmorWear() {
    if (EquippedArmor.IsEmpty() || !GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    const int32 Amount = GetDefault<UMythicCombatSettings>()->ArmorWearPerHit;
    if (Amount <= 0) {
        return;
    }

    // Callbacks can move gear. Settle the complete hit before publishing any threshold or recomputing GAS winners.
    TRACE_COUNTER_ADD(MythicArmorWearVisited, EquippedArmor.Num());
    TArray<TPair<UDurabilityFragment *, EMythicItemDurabilityBeat>, TInlineAllocator<4>> Beats;
    bool bAnyBroken = false;
    for (UDurabilityFragment *Fragment : EquippedArmor) {
        if (const auto Beat = Fragment->ApplyWear(Amount)) {
            Beats.Emplace(Fragment, *Beat);
            bAnyBroken |= *Beat == EMythicItemDurabilityBeat::Broken;
        }
    }
    for (const auto &Beat : Beats) {
        if (IsValid(Beat.Key) && Beat.Key->GetOwningInventoryComponent() == this) {
            Beat.Key->PublishWear(Beat.Value, false);
        }
    }
    if (bAnyBroken) {
        TRACE_COUNTER_INCREMENT(MythicArmorBreakBatches);
        ReconcileEquippedAffixes();
    }
}

bool UMythicInventoryComponent::ReconcileEquippedAffixSnapshotMutationTransactional(
    UMythicItemInstance *ItemInstance,
    const TConstArrayView<FRolledAffix> ProposedSnapshots) const {
    if (!ItemInstance || !GetOwner() || !GetOwner()->HasAuthority()
        || ItemInstance->GetInventoryComponent() != this || !Slots.IsValidIndex(ItemInstance->GetSlot())) {
        return false;
    }
    const FMythicInventorySlotEntry &Slot = Slots.Items[ItemInstance->GetSlot()];
    if (!Slot.AppliesEquipmentEffects() || Slot.SlottedItemInstance != ItemInstance) {
        return false;
    }
    UMythicAffixApplicationComponent *Application = ResolveAffixApplicationComponent();
    return Application
        && Application->ReconcileItemSnapshotMutationTransactional(ItemInstance, ProposedSnapshots);
}

void UMythicInventoryComponent::NotifyOwnerItemAcquired(const UItemDefinition *ItemDef, int32 Quantity) {
    if (!ItemDef || Quantity <= 0) {
        return;
    }
    if (AMythicPlayerController *OwningPC = Cast<AMythicPlayerController>(GetOwner())) {
        OwningPC->ClientNotifyLootPickup(ItemDef->Name, Quantity, UItemDefinition::GetRarityColor(ItemDef->Rarity));
        OwningPC->NotifyItemAcquired(ItemDef, Quantity);
    }
}

AMythicWorldItem *UMythicInventoryComponent::AddItem(UMythicItemInstance *ItemInstance, AController *TargetRecipient) {
    if (!IsValid(ItemInstance) || IsOwnerMutationFrozen(GetOwner())
        || IsItemMutationFrozen(ItemInstance)) return nullptr;
    auto OriginalQty = ItemInstance->GetStacks();
    auto PickupDef = ItemInstance->GetItemDefinition();
    auto AmountAdded = AddToAnySlot(ItemInstance);

    NotifyOwnerItemAcquired(PickupDef, AmountAdded);

    if (AmountAdded != OriginalQty) {
        UMythicLootManagerSubsystem *LootManager = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
        AMythicWorldItem *WorldItem = LootManager->Spawn(ItemInstance, GetOwner()->GetActorLocation(), 100, TargetRecipient);
        if (WorldItem) {
            return WorldItem;
        }
    }

    return nullptr;
}

namespace {
int32 GetStackMergeCapacity(const UMythicItemInstance &Incoming, const UMythicItemInstance *Existing) {
    const UItemDefinition *Definition = Incoming.GetItemDefinition();
    if (!Existing || !Definition || Existing->GetItemDefinition() != Definition
        || !Incoming.isStackableWith(Existing)) {
        return 0;
    }
    return FMath::Max(0, Definition->StackSizeMax - Existing->GetStacks());
}
}

int32 UMythicInventoryComponent::CountCarriedCurrency(const AMythicPlayerController &Player, const UItemDefinition &Definition) {
    int64 Total = 0;
    for (const UMythicInventoryComponent *Inventory : Player.GetInventoryView()) {
        if (!IsValid(Inventory) || Inventory->GetOwner() != &Player) continue;
        for (const auto &Slot : Inventory->GetAllSlots()) {
            const auto *Item = Slot.SlottedItemInstance.Get();
            if (Slot.SlotDomain == EMythicInventorySlotDomain::Carried && Slot.bCanPlayerTake
                && Item && Item->GetItemDefinition() == &Definition) {
                Total += FMath::Max(0, Item->GetStacks());
            }
        }
    }
    return static_cast<int32>(FMath::Min<int64>(Total, MAX_int32));
}

bool UMythicInventoryComponent::TrySpendItems(AActor &Owner, TConstArrayView<FMythicItemCharge> Costs, bool bCommit, int32 *Failed) {
    if (Costs.IsEmpty()) return true;
    const auto *Provider = Cast<IInventoryProviderInterface>(&Owner);
    if (!Provider || IsOwnerMutationFrozen(&Owner) || (bCommit && !Owner.HasAuthority())) return false;
    const auto Inventories = Provider->GetInventoryView();
    TArray<FStagedSlotMutation, TInlineAllocator<2>> Plan;

    // Reserve the granting stack first. A general ingredient may use only what remains.
    for (bool bExact : {true, false}) {
        for (int32 I = 0; I < Costs.Num(); ++I) {
            const auto &Cost = Costs[I];
            if (bExact != (Cost.Source != nullptr)) continue;
            int32 Remaining = Cost.Quantity;
            for (auto *Inventory : Inventories) {
                if (Remaining <= 0) break;
                if (!IsValid(Inventory) || Inventory->GetOwner() != &Owner) continue;
                for (int32 SlotIndex = 0; SlotIndex < Inventory->Slots.Num() && Remaining > 0; ++SlotIndex) {
                    const auto &Slot = Inventory->Slots.Items[SlotIndex];
                    auto *Item = Slot.SlottedItemInstance.Get();
                    if (!IsValid(Item) || Item->GetItemDefinition() != Cost.Definition || IsItemMutationFrozen(Item)) continue;
                    if (bExact ? Item != Cost.Source : Slot.SlotDomain != EMythicInventorySlotDomain::Carried || !Slot.bCanPlayerTake) continue;
                    auto *Change = Plan.FindByPredicate([Item](const auto &Entry) { return Entry.ExpectedItem == Item; });
                    const int32 Available = Change ? Change->ProposedQuantity : Item->GetStacks();
                    if (Available <= 0) continue;
                    const int32 Used = FMath::Min(Available, Remaining);
                    if (!Change) Change = &Plan.Add_GetRef(FStagedSlotMutation{Inventory, SlotIndex, Item});
                    Change->ProposedQuantity = Available - Used;
                    Change->ProposedItem = Change->ProposedQuantity ? Item : nullptr;
                    Remaining -= Used;
                }
            }
            if (!IsValid(Cost.Definition) || Remaining != 0) {
                if (Failed) *Failed = I;
                return false;
            }
        }
    }
    return !bCommit || Plan.IsEmpty() || Plan[0].Inventory->CommitRetiringItems(Plan);
}

bool UMythicInventoryComponent::TryChangeCarriedCurrency(AMythicPlayerController &Player, UItemDefinition &Definition, int32 Delta) {
    if (!Player.HasAuthority() || !Delta || Delta == MIN_int32 || !Definition.ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)
        || Definition.StackSizeMax <= 0 || IsOwnerMutationFrozen(&Player) || IsOwnerUseInProgress(&Player)) return false;
    if (Delta < 0) {
        const FMythicItemCharge Debit{&Definition, -Delta};
        return TrySpendItems(Player, MakeArrayView(&Debit, 1), true);
    }
    int32 Remaining = Delta;
    TArray<FStagedSlotMutation, TInlineAllocator<2>> Plan;
    TArray<UMythicItemInstance *, TInlineAllocator<1>> Coins;
    ON_SCOPE_EXIT {
        for (UMythicItemInstance *Coin : Coins) {
            if (IsValid(Coin) && !Coin->GetInventoryComponent()) Coin->Destroy();
        }
    };
    const auto CreateStack = [&]() -> UMythicItemInstance * {
        auto *Game = Player.GetGameInstance();
        auto *Factory = Game ? Game->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
        if (!Factory) return nullptr;
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = &Definition;
        Request.OwningActor = &Player;
        Request.Quantity = FMath::Min(Remaining, Definition.StackSizeMax);
        auto Result = Factory->CreateItemReady(Request);
        if (!Result.IsSuccess()) return nullptr;
        Coins.Add(Result.Item.Get());
        return Result.Item.Get();
    };

    // Use the same stack compatibility check as pickup. Nothing enters the world on a full purse.
    UMythicItemInstance *Incoming = CreateStack();
    if (!Incoming) return false;
    const auto Inventories = Player.GetInventorySnapshot();
    for (UMythicInventoryComponent *Inventory : Inventories) {
        if (!IsValid(Inventory) || Inventory->GetOwner() != &Player) continue;
        for (int32 Index = 0; Index < Inventory->Slots.Num() && Remaining; ++Index) {
            const auto &Slot = Inventory->Slots.Items[Index];
            auto *Item = Slot.SlottedItemInstance.Get();
            if (Slot.SlotDomain != EMythicInventorySlotDomain::Carried || !Slot.bCanPlayerTake
                || !Item || Item->GetItemDefinition() != &Definition || Item->GetStacks() <= 0) continue;
            const int32 Available = GetStackMergeCapacity(*Incoming, Item);
            if (Available <= 0) continue;
            const int32 Amount = FMath::Min(Remaining, Available);
            Plan.Add({Inventory, Index, Item, Item, Item->GetStacks() + Amount});
            Remaining -= Amount;
        }
    }

    if (Remaining) {
        for (UMythicInventoryComponent *Inventory : Inventories) {
            if (!IsValid(Inventory) || Inventory->GetOwner() != &Player) continue;
            for (int32 Index = 0; Index < Inventory->Slots.Num() && Remaining; ++Index) {
                const auto &Slot = Inventory->Slots.Items[Index];
                if (Slot.SlotDomain != EMythicInventorySlotDomain::Carried || !Slot.IsEmptyPickupSlot()) continue;
                if (!Incoming) Incoming = CreateStack();
                if (!Incoming) return false;
                if (!Inventory->CanSlotAcceptItem(Index, Incoming)) continue;
                const int32 Amount = FMath::Min(Remaining, Definition.StackSizeMax);
                Incoming->SetStackSize(Amount);
                if (Incoming->GetStacks() != Amount) return false;
                Plan.Add({Inventory, Index, nullptr, Incoming});
                Remaining -= Amount;
                Incoming = nullptr;
            }
        }
    }
    return !Remaining && !Plan.IsEmpty() && Plan[0].Inventory->CommitRetiringItems(Plan, false);
}

bool UMythicInventoryComponent::HasRoomForPickup(UMythicItemInstance *Item) const {
    const UItemDefinition *Definition = Item->GetItemDefinition();
    const bool bStackable = Definition && ShouldAttemptStackMerge(Definition->StackSizeMax);
    for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex) {
        const UMythicItemInstance *Existing = Slots.Items[SlotIndex].SlottedItemInstance;
        if (Existing ? bStackable && GetStackMergeCapacity(*Item, Existing) > 0
                     : CanSlotAcceptItem(SlotIndex, Item)) {
            return true;
        }
    }
    return false;
}

int32 UMythicInventoryComponent::AddToAnySlot(UMythicItemInstance *ItemInstance, bool bFromPlayer) {
    if (!IsValid(ItemInstance) || IsOwnerMutationFrozen(GetOwner())
        || IsItemMutationFrozen(ItemInstance)) return 0;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("GetItem:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("AddToAnySlot:: Called without Authority!"));
    checkf(ItemInstance != nullptr, TEXT("AddToAnySlot:: Invalid ItemInstance!"));

    const int32 original_qty = ItemInstance->GetStacks();

    const UItemDefinition *StackDef = ItemInstance->GetItemDefinition();
    if (StackDef && ShouldAttemptStackMerge(StackDef->StackSizeMax)) {
        for (int32 i = 0; i < Slots.Num(); ++i) {
            auto ItemInSlot = Slots.Items[i].SlottedItemInstance;
            if (bFromPlayer && !Slots.Items[i].bCanPlayerPut) {
                continue;
            }

            const int32 AvailableSpace = GetStackMergeCapacity(*ItemInstance, ItemInSlot);
            if (AvailableSpace > 0) {
                const int32 QuantityToAdd = FMath::Min(ItemInstance->GetStacks(), AvailableSpace);

                ItemInSlot->SetStackSize(ItemInSlot->GetStacks() + QuantityToAdd);
                ItemInstance->SetStackSize(ItemInstance->GetStacks() - QuantityToAdd);

                if (ItemInstance->GetStacks() == 0) {
                    ItemInstance->Destroy();
                    return original_qty;
                }
            }
        }
    }

    const int32 MaxStack = (StackDef && StackDef->StackSizeMax > 0) ? StackDef->StackSizeMax : 1;
    for (int32 i = 0; i < Slots.Num(); ++i) {
        const int32 remaining = ItemInstance->GetStacks();
        if (remaining <= 0) {
            break;
        }
        if (Slots.Items[i].SlottedItemInstance != nullptr) {
            continue;
        }
        if (!CanSlotAcceptItem(i, ItemInstance, bFromPlayer)) {
            continue;
        }

        if (remaining <= MaxStack) {
            if (TryTransferToSlot(ItemInstance, i)) {
                return original_qty;
            }
            continue;
        }

        UMythicItemInstance *Split = ItemInstance->CloneForStackSplit(this, MaxStack);
        if (!Split) {
            UE_LOG(Myth, Error,
                   TEXT("AddToAnySlot: current semantic stack clone failed for %s"),
                   *GetNameSafe(ItemInstance));
            break;
        }
        if (TryTransferToSlot(Split, i)) {
            ItemInstance->SetStackSize(remaining - MaxStack);
        }
        else if (IsValid(Split)) {
            Split->MarkAsGarbage();
        }
    }

    return original_qty - ItemInstance->GetStacks();
}

int32 UMythicInventoryComponent::AddToSlot(UMythicItemInstance *ItemInstance, int32 SlotIndex, bool bFromPlayer) {
    if (!IsValid(ItemInstance) || IsOwnerMutationFrozen(GetOwner())
        || IsItemMutationFrozen(ItemInstance)) return 0;
    if (!ItemInstance) {
        UE_LOG(Myth, Verbose, TEXT("AddToSlot: ItemInstance is null"));
        return 0;
    }
    const int32 OriginalQty = ItemInstance->GetStacks();
    if (Slots.IsValidIndex(SlotIndex)) {
        if (bFromPlayer && !Slots.Items[SlotIndex].bCanPlayerPut) {
            return 0;
        }

        auto SlottedItem = Slots.Items[SlotIndex].SlottedItemInstance;
        if (SlottedItem == nullptr) {
            if (!CanSlotAcceptItem(SlotIndex, ItemInstance, bFromPlayer)) {
                return 0;
            }
            if (TryTransferToSlot(ItemInstance, SlotIndex)) {
                return OriginalQty;
            }
        }
        else if (SlottedItem->GetItemDefinition() == ItemInstance->GetItemDefinition() && SlottedItem->isStackableWith(ItemInstance)) {
            const int32 availableSpace = SlottedItem->GetItemDefinition()->StackSizeMax - SlottedItem->GetStacks();
            const int32 QuantityToAdd = FMath::Min(ItemInstance->GetStacks(), availableSpace);

            SlottedItem->SetStackSize(SlottedItem->GetStacks() + QuantityToAdd);
            ItemInstance->SetStackSize(ItemInstance->GetStacks() - QuantityToAdd);

            if (ItemInstance->GetStacks() == 0) {
                ItemInstance->Destroy();
                return OriginalQty;
            }
        }
    }

    return OriginalQty - ItemInstance->GetStacks();
}

int32 UMythicInventoryComponent::ReceiveItem(TObjectPtr<UMythicItemInstance> ItemInstance, int32 TargetSlotIndex, bool bFromPlayer) {
    if (!IsValid(ItemInstance) || IsOwnerMutationFrozen(GetOwner())
        || IsItemMutationFrozen(ItemInstance)) return 0;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("GetItem:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("AddToAnySlot:: Called without Authority!"));
    checkf(ItemInstance != nullptr, TEXT("AddToAnySlot:: Invalid ItemInstance!"));

    if (TargetSlotIndex == INDEX_NONE) {
        return AddToAnySlot(ItemInstance, bFromPlayer);
    }

    return AddToSlot(ItemInstance, TargetSlotIndex, bFromPlayer);
}

int32 UMythicInventoryComponent::SendItem(int32 SlotIndex, UMythicInventoryComponent *TargetInventory, int32 TargetSlotIndex) {
    if (IsOwnerMutationFrozen(GetOwner()) || !TargetInventory || IsOwnerMutationFrozen(TargetInventory->GetOwner())) return 0;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("GetItem:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("AddToAnySlot:: Called without Authority!"));
    checkf(TargetInventory != nullptr, TEXT("SendItem:: Invalid TargetInventory!"));

    if (this == TargetInventory && SlotIndex == TargetSlotIndex) {
        return 0;
    }

    auto itemInstance = Slots.GetItemInSlot(SlotIndex);
    if (!itemInstance) {
        return 0;
    }

    int32 amountSent = TargetInventory->ReceiveItem(itemInstance, TargetSlotIndex, true);

    if (!IsValid(itemInstance) || itemInstance->GetStacks() == 0) {
        SetItemInSlot(SlotIndex, nullptr);
    }

    return amountSent;
}

bool UMythicInventoryComponent::CanPlayerTakeFromSlot(int32 SlotIndex) const {
    return Slots.IsValidIndex(SlotIndex) && Slots.Items[SlotIndex].bCanPlayerTake;
}

EMythicInventoryActionResult UMythicInventoryComponent::ResolveSourceLocator(
    const FMythicInventorySourceLocator &Source,
    UMythicItemInstance *&OutItem,
    const ELocatorResolveMode Mode) const {
    OutItem = nullptr;
    if (!Source.IsStructurallyValid() || Source.Inventory != this
        || !GetOwner() || (Mode == ELocatorResolveMode::Authority && !GetOwner()->HasAuthority())) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    if (!Slots.IsValidIndex(Source.SlotIndex)) {
        return EMythicInventoryActionResult::InvalidSlot;
    }
    OutItem = Slots.Items[Source.SlotIndex].SlottedItemInstance;
    if (!OutItem || OutItem->GetItemInstanceGuid() != Source.ExpectedItemGuid
        || OutItem->GetStacks() != Source.ExpectedQuantity
        || OutItem->GetInventoryComponent() != this
        || OutItem->GetSlot() != Source.SlotIndex) {
        OutItem = nullptr;
        return EMythicInventoryActionResult::StaleSource;
    }
    return EMythicInventoryActionResult::Succeeded;
}

EMythicInventoryActionResult UMythicInventoryComponent::ResolveTargetLocator(
    const FMythicInventoryTargetLocator &Target,
    UMythicItemInstance *&OutOccupant,
    const ELocatorResolveMode Mode) const {
    OutOccupant = nullptr;
    if (!Target.IsStructurallyValid() || Target.Inventory != this
        || !GetOwner() || (Mode == ELocatorResolveMode::Authority && !GetOwner()->HasAuthority())) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    if (!Slots.IsValidIndex(Target.SlotIndex)) {
        return EMythicInventoryActionResult::InvalidSlot;
    }
    OutOccupant = Slots.Items[Target.SlotIndex].SlottedItemInstance;
    if (Target.bExpectEmpty) {
        if (OutOccupant) {
            OutOccupant = nullptr;
            return EMythicInventoryActionResult::StaleTarget;
        }
        return EMythicInventoryActionResult::Succeeded;
    }
    if (!OutOccupant
        || OutOccupant->GetItemInstanceGuid() != Target.ExpectedOccupantGuid
        || OutOccupant->GetStacks() != Target.ExpectedOccupantQuantity
        || OutOccupant->GetInventoryComponent() != this
        || OutOccupant->GetSlot() != Target.SlotIndex) {
        OutOccupant = nullptr;
        return EMythicInventoryActionResult::StaleTarget;
    }
    return EMythicInventoryActionResult::Succeeded;
}

EMythicInventoryActionResult UMythicInventoryComponent::ValidatePlayerMoveItem(
    const FMythicInventorySourceLocator &Source,
    const FMythicInventoryTargetLocator &Target) const {
    UMythicItemInstance *SourceItem = nullptr;
    EMythicInventoryActionResult Result = ResolveSourceLocator(
        Source, SourceItem, ELocatorResolveMode::ReplicatedPresentation);
    if (Result != EMythicInventoryActionResult::Succeeded) {
        return Result;
    }
    if (!Target.Inventory || (Target.Inventory == this && Target.SlotIndex == Source.SlotIndex)) {
        return EMythicInventoryActionResult::InvalidRequest;
    }

    UMythicItemInstance *TargetItem = nullptr;
    Result = Target.Inventory->ResolveTargetLocator(
        Target, TargetItem, ELocatorResolveMode::ReplicatedPresentation);
    if (Result != EMythicInventoryActionResult::Succeeded) {
        return Result;
    }

    const FMythicInventorySlotEntry &SourceSlot = Slots.Items[Source.SlotIndex];
    const FMythicInventorySlotEntry &TargetSlot = Target.Inventory->Slots.Items[Target.SlotIndex];
    if (!SourceSlot.bCanPlayerTake) {
        return EMythicInventoryActionResult::SourceProtected;
    }
    if (!TargetSlot.bCanPlayerPut) {
        return EMythicInventoryActionResult::TargetProtected;
    }
    if (!TargetItem) {
        if (!Target.Inventory->CanSlotAcceptItem(
                Target.SlotIndex, SourceItem, true, SourceItem)) {
            return EMythicInventoryActionResult::IncompatibleTarget;
        }
        return EMythicInventoryActionResult::Succeeded;
    }

    const UItemDefinition *SourceDefinition = SourceItem->GetItemDefinition();
    const bool bSameStackKind = SourceDefinition
        && SourceDefinition == TargetItem->GetItemDefinition()
        && SourceItem->isStackableWith(TargetItem)
        && ShouldAttemptStackMerge(SourceDefinition->StackSizeMax);
    if (bSameStackKind) {
        if (SourceSlot.IsGearSlot() || TargetSlot.IsGearSlot()) {
            return EMythicInventoryActionResult::IncompatibleTarget;
        }
        const int32 AvailableSpace = SourceDefinition->StackSizeMax
            - TargetItem->GetStacks();
        if (AvailableSpace <= 0) {
            return EMythicInventoryActionResult::InventoryFull;
        }
        const bool bSourceFullyLeaves = AvailableSpace >= Source.ExpectedQuantity;
        if (!Target.Inventory->CanSlotAcceptItem(
                Target.SlotIndex, SourceItem, true,
                bSourceFullyLeaves ? SourceItem : nullptr)) {
            return EMythicInventoryActionResult::IncompatibleTarget;
        }
        return EMythicInventoryActionResult::Succeeded;
    }

    if (!TargetSlot.bCanPlayerTake) {
        return EMythicInventoryActionResult::TargetProtected;
    }
    if (!SourceSlot.bCanPlayerPut) {
        return EMythicInventoryActionResult::SourceProtected;
    }
    if (!Target.Inventory->CanSlotAcceptItem(
            Target.SlotIndex, SourceItem, true, SourceItem)
        || !CanSlotAcceptItem(
            Source.SlotIndex, TargetItem, true, TargetItem)) {
        return EMythicInventoryActionResult::IncompatibleTarget;
    }

    return EMythicInventoryActionResult::Succeeded;
}

EMythicInventoryActionResult UMythicInventoryComponent::TryPlayerMoveItem(
    const FMythicInventorySourceLocator &Source,
    const FMythicInventoryTargetLocator &Target,
    int32 &OutQuantityProcessed) {
    if (IsOwnerMutationFrozen(GetOwner())) return EMythicInventoryActionResult::CommitFailed;
    OutQuantityProcessed = 0;

    EMythicInventoryActionResult Result = ValidatePlayerMoveItem(Source, Target);
    if (Result != EMythicInventoryActionResult::Succeeded) {
        return Result;
    }

    UMythicItemInstance *SourceItem = nullptr;
    UMythicItemInstance *TargetItem = nullptr;
    Result = ResolveSourceLocator(Source, SourceItem);
    if (Result != EMythicInventoryActionResult::Succeeded) {
        return Result;
    }
    Result = Target.Inventory->ResolveTargetLocator(Target, TargetItem);
    if (Result != EMythicInventoryActionResult::Succeeded) {
        return Result;
    }

    if (!TargetItem) {
        const FStagedSlotMutation Mutations[] = {
            {this, Source.SlotIndex, SourceItem, nullptr},
            {Target.Inventory, Target.SlotIndex, nullptr, SourceItem},
        };
        if (!CommitSlotMutationsTransactional(MakeArrayView(Mutations))) {
            return EMythicInventoryActionResult::CommitFailed;
        }
        OutQuantityProcessed = Source.ExpectedQuantity;
        return EMythicInventoryActionResult::Succeeded;
    }

    const UItemDefinition *SourceDefinition = SourceItem->GetItemDefinition();
    const bool bSameStackKind = SourceDefinition
        && SourceDefinition == TargetItem->GetItemDefinition()
        && SourceItem->isStackableWith(TargetItem)
        && ShouldAttemptStackMerge(SourceDefinition->StackSizeMax);
    if (bSameStackKind) {
        const int32 Moved = SendItem(Source.SlotIndex, Target.Inventory, Target.SlotIndex);
        if (Moved <= 0) {
            return EMythicInventoryActionResult::CommitFailed;
        }
        OutQuantityProcessed = Moved;
        return EMythicInventoryActionResult::Succeeded;
    }

    const FStagedSlotMutation Mutations[] = {
        {this, Source.SlotIndex, SourceItem, TargetItem},
        {Target.Inventory, Target.SlotIndex, TargetItem, SourceItem},
    };
    if (!CommitSlotMutationsTransactional(MakeArrayView(Mutations))) {
        return EMythicInventoryActionResult::CommitFailed;
    }
    OutQuantityProcessed = Source.ExpectedQuantity;
    return EMythicInventoryActionResult::Succeeded;
}

EMythicInventoryActionResult UMythicInventoryComponent::TryTransferPlayerItemToAnySlot(
    const FMythicInventorySourceLocator &Source,
    UMythicInventoryComponent *TargetInventory,
    int32 &OutQuantityProcessed) {
    if (IsOwnerMutationFrozen(GetOwner())) return EMythicInventoryActionResult::CommitFailed;
    OutQuantityProcessed = 0;
    if (!TargetInventory || TargetInventory == this) {
        return EMythicInventoryActionResult::InvalidRequest;
    }

    UMythicItemInstance *SourceItem = nullptr;
    EMythicInventoryActionResult Result = ResolveSourceLocator(Source, SourceItem);
    if (Result != EMythicInventoryActionResult::Succeeded) {
        return Result;
    }
    const FGuid SourceGuid = Source.ExpectedItemGuid;

    while (SourceItem && SourceItem->GetInventoryComponent() == this
           && SourceItem->GetSlot() == Source.SlotIndex) {
        const int32 QuantityBeforeStep = SourceItem->GetStacks();
        const UItemDefinition *SourceDefinition = SourceItem->GetItemDefinition();
        bool bMadeProgress = false;
        EMythicInventoryActionResult LastRejection = EMythicInventoryActionResult::InventoryFull;

        for (int32 TargetSlotIndex = 0;
             TargetSlotIndex < TargetInventory->Slots.Num();
             ++TargetSlotIndex) {
            UMythicItemInstance *TargetItem =
                TargetInventory->Slots.Items[TargetSlotIndex].SlottedItemInstance;
            if (TargetItem) {
                const bool bStackDestination = SourceDefinition
                    && TargetItem->GetItemDefinition() == SourceDefinition
                    && SourceItem->isStackableWith(TargetItem)
                    && ShouldAttemptStackMerge(SourceDefinition->StackSizeMax)
                    && TargetItem->GetStacks() < SourceDefinition->StackSizeMax;
                if (!bStackDestination) {
                    continue;
                }
            }

            FMythicInventorySourceLocator CurrentSource;
            CurrentSource.Inventory = this;
            CurrentSource.SlotIndex = Source.SlotIndex;
            CurrentSource.ExpectedItemGuid = SourceGuid;
            CurrentSource.ExpectedQuantity = SourceItem->GetStacks();

            FMythicInventoryTargetLocator Target;
            Target.Inventory = TargetInventory;
            Target.SlotIndex = TargetSlotIndex;
            Target.bExpectEmpty = TargetItem == nullptr;
            if (TargetItem) {
                Target.ExpectedOccupantGuid = TargetItem->GetItemInstanceGuid();
                Target.ExpectedOccupantQuantity = TargetItem->GetStacks();
            }

            int32 MovedThisStep = 0;
            Result = TryPlayerMoveItem(CurrentSource, Target, MovedThisStep);
            if (Result == EMythicInventoryActionResult::Succeeded && MovedThisStep > 0) {
                OutQuantityProcessed += MovedThisStep;
                bMadeProgress = true;
                break;
            }
            LastRejection = Result;
        }

        UMythicItemInstance *CurrentItem = Slots.IsValidIndex(Source.SlotIndex)
            ? Slots.Items[Source.SlotIndex].SlottedItemInstance
            : nullptr;
        if (!CurrentItem || CurrentItem->GetItemInstanceGuid() != SourceGuid) {
            return EMythicInventoryActionResult::Succeeded;
        }
        SourceItem = CurrentItem;
        if (bMadeProgress && SourceItem->GetStacks() >= QuantityBeforeStep) {
            return EMythicInventoryActionResult::CommitFailed;
        }
        if (!bMadeProgress) {
            return OutQuantityProcessed > 0
                ? EMythicInventoryActionResult::InventoryFull
                : LastRejection;
        }
    }

    return OutQuantityProcessed > 0
        ? EMythicInventoryActionResult::Succeeded
        : EMythicInventoryActionResult::StaleSource;
}

bool UMythicInventoryComponent::DropItem(int32 SlotIndex, const FVector &location, const float radius, AController *TargetRecipient) {
    if (IsOwnerMutationFrozen(GetOwner())) return false;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("DropItem:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("DropItem:: Called without Authority!"));

    if (!Slots.IsValidIndex(SlotIndex)) {
        return false;
    }

    const FMythicInventorySlotEntry &Slot = Slots.Items[SlotIndex];

    if (!Slot.bCanPlayerTake) {
        UE_LOG(Myth, Warning, TEXT("DropItem: Cannot drop item from protected group"));
        return false;
    }

    auto item_instance = Slot.SlottedItemInstance;
    if (item_instance == nullptr) {
        UE_LOG(Myth, Verbose, TEXT("DropItem:: No item in slot %d"), SlotIndex);
        return false;
    }

    UMythicLootManagerSubsystem *loot_manager = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(lOwner->GetWorld());

    AMythicWorldItem *world_item = loot_manager->Spawn(item_instance, location, radius, TargetRecipient, false);
    if (world_item == nullptr) {
        return false;
    }

    if (world_item->ItemInstance != item_instance) {
        UE_LOG(Myth, Error, TEXT("DropItem:: World item failed to take ownership of item instance"));
        world_item->Destroy();
        return false;
    }

    if (!SetItemInSlot(SlotIndex, nullptr)) {
        // Spawn may have temporarily adopted the instance. The staged unequip failed before changing the slot, so
        // detach the world representation and restore the item's old inventory ownership as the rollback state.
        world_item->ItemInstance = nullptr;
        item_instance->SetOwner(this);
        item_instance->SetInventory(this, SlotIndex);
        world_item->Destroy();
        return false;
    }

    this->OnItemDropped.Broadcast(SlotIndex, world_item);

    return true;
}

EMythicInventoryActionResult UMythicInventoryComponent::DropItemQuantity(
    const FMythicInventorySourceLocator &Source,
    const int32 Quantity,
    const FVector &Location,
    const float Radius,
    AController *TargetRecipient,
    int32 &OutQuantityDropped,
    AMythicWorldItem *&OutWorldItem) {
    if (IsOwnerMutationFrozen(GetOwner())) return EMythicInventoryActionResult::CommitFailed;
    OutQuantityDropped = 0;
    OutWorldItem = nullptr;

    UMythicItemInstance *SourceItem = nullptr;
    const EMythicInventoryActionResult SourceResult = ResolveSourceLocator(Source, SourceItem);
    if (SourceResult != EMythicInventoryActionResult::Succeeded) {
        return SourceResult;
    }
    const FMythicInventorySlotEntry &SourceEntry = Slots.Items[Source.SlotIndex];
    if (!SourceEntry.bCanPlayerTake) {
        return EMythicInventoryActionResult::SourceProtected;
    }
    if (SourceEntry.IsGearSlot()) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    const UItemDefinition *Definition = SourceItem->GetItemDefinition();
    if (!Definition
        || Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    if (Quantity <= 0 || Quantity > Source.ExpectedQuantity) {
        return EMythicInventoryActionResult::InvalidQuantity;
    }

    if (Quantity == Source.ExpectedQuantity) {
        if (!DropItem(Source.SlotIndex, Location, Radius, TargetRecipient)) {
            return EMythicInventoryActionResult::CommitFailed;
        }
        OutQuantityDropped = Quantity;
        return EMythicInventoryActionResult::Succeeded;
    }

    UMythicItemInstance *DroppedClone = SourceItem->CloneForStackSplit(this, Quantity);
    if (!DroppedClone) {
        return EMythicInventoryActionResult::CommitFailed;
    }

    UMythicLootManagerSubsystem *LootManager = UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld());
    if (!LootManager) {
        DroppedClone->MarkAsGarbage();
        return EMythicInventoryActionResult::SpawnFailed;
    }

    AMythicWorldItem *WorldItem = LootManager->Spawn(
        DroppedClone, Location, Radius, TargetRecipient, false);
    if (!WorldItem || WorldItem->ItemInstance != DroppedClone
        || DroppedClone->GetOwningActor() != WorldItem) {
        if (WorldItem) {
            WorldItem->ItemInstance = nullptr;
            WorldItem->Destroy();
        }
        DroppedClone->MarkAsGarbage();
        return EMythicInventoryActionResult::SpawnFailed;
    }

    // SetStackSize cannot fail after the exact identity/quantity validation above. Publishing the world clone first
    // means every earlier failure leaves the source byte-for-byte unchanged; both mutations still complete in one
    // authority call before replication can expose an intermediate state.
    SourceItem->SetStackSize(Source.ExpectedQuantity - Quantity);
    OnItemDropped.Broadcast(Source.SlotIndex, WorldItem);

    OutQuantityDropped = Quantity;
    OutWorldItem = WorldItem;
    return EMythicInventoryActionResult::Succeeded;
}

void UMythicInventoryComponent::PickupItem_Implementation(AMythicWorldItem *WorldItem) {
    TryPickupWorldItem(WorldItem, true);
}

EMythicInventoryActionResult UMythicInventoryComponent::TryPickupWorldItem(
    AMythicWorldItem *WorldItem, bool bNotifyOnFullRejection) {
    AActor *InventoryOwner = GetOwner();
    if (!InventoryOwner || !InventoryOwner->HasAuthority() || !IsValid(WorldItem)
        || WorldItem->GetWorld() != GetWorld()) {
        return EMythicInventoryActionResult::InvalidRequest;
    }

    AController *Controller = Cast<AController>(InventoryOwner);
    const APawn *Pawn = Controller ? Controller->GetPawn().Get() : Cast<APawn>(InventoryOwner);
    if (!IsValid(Pawn)) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    if (!Controller) {
        Controller = Pawn->GetController();
    }

    if (!WorldItem->AllowsRecipient(Controller)
        || !UMythicInteractionComponent::IsWithinInteractionRange(*Pawn, *WorldItem)) {
        return EMythicInventoryActionResult::InvalidRequest;
    }

    UMythicItemInstance *Item = WorldItem->ItemInstance;
    UItemDefinition *Definition = IsValid(Item) ? Item->GetItemDefinition() : nullptr;
    if (!Definition || Item->GetStacks() <= 0 || IsOwnerMutationFrozen(InventoryOwner) || IsItemMutationFrozen(Item)) {
        return EMythicInventoryActionResult::InvalidRequest;
    }

    const int32 OriginalQuantity = Item->GetStacks();
    int32 AmountAdded = 0;
    if (WorldItem->IsPossessionProjection()) {
        auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(InventoryOwner->GetWorld());
        if (Living && Living->CollectNpcPossession(*WorldItem, *this)) AmountAdded = OriginalQuantity;
    } else {
        AmountAdded = AddToAnySlot(Item);
    }

    if (AmountAdded < OriginalQuantity && (bNotifyOnFullRejection || AmountAdded > 0)) {
        if (AMythicPlayerController *PlayerController = Cast<AMythicPlayerController>(Controller)) {
            FMythicHudNotice Notice;
            Notice.Kind = EMythicNoticeKind::Warning;
            Notice.Text = NSLOCTEXT("MythicInventory", "PickupInventoryFull", "Inventory is full");
            Notice.StackKey = TEXT("Inventory.Full");
            PlayerController->ClientRaiseHudNotice(Notice);
        }
    }
    if (AmountAdded <= 0) {
        return EMythicInventoryActionResult::InventoryFull;
    }

    USoundBase *PickupSound = WorldItem->GetPickupSound();
    if (AmountAdded >= OriginalQuantity) {
        WorldItem->ItemInstance = nullptr;
        WorldItem->Destroy();
    }
    else {
        // Partial merge/split already reduced the original world-owned stack in place.
        WorldItem->FlushNetDormancy();
    }

    NotifyOwnerItemAcquired(Definition, AmountAdded);
    if (APlayerController *PlayerController = Cast<APlayerController>(Controller); IsValid(PlayerController) && PickupSound) {
        PlayerController->ClientPlaySound(PickupSound);
    }
    return EMythicInventoryActionResult::Succeeded;
}

void UMythicInventoryComponent::HandleSlotsAdded(const TArrayView<int32> &AddedIndices, int32 FinalSize) {
    const int32 NumAdded = AddedIndices.Num();
    const int32 OldSize = FinalSize - NumAdded;

    SetupLocalViewModel();

    if (NumAdded > 0) {
        OnInventorySizeChanged.Broadcast(FinalSize, OldSize);
    }

    for (int32 idx : AddedIndices) {
        if (Slots.IsValidIndex(idx)) {
            Slots.Items[idx].ClientUpdateActiveState(this);
        }

        if (IsValid(ViewModel)) {
            ViewModel->RefreshSlotFromInventory(this, idx);
        }
        OnSlotUpdated.Broadcast(idx);
    }
}

void UMythicInventoryComponent::HandleSlotsChanged(const TArrayView<int32> &ChangedIndices, int32) {
    for (int32 idx : ChangedIndices) {
        if (Slots.IsValidIndex(idx)) {
            Slots.Items[idx].ClientUpdateActiveState(this);
        }

        if (IsValid(ViewModel)) {
            ViewModel->RefreshSlotFromInventory(this, idx);
        }
        OnSlotUpdated.Broadcast(idx);
    }
}

void UMythicInventoryComponent::HandleSlotsRemoved(const TArrayView<int32> &RemovedIndices, int32 FinalSize) {
    for (int32 idx : RemovedIndices) {
        if (Slots.IsValidIndex(idx)) {
            FMythicInventorySlotEntry &Slot = Slots.Items[idx];
            if (Slot.AppliesEquipmentEffects() && IsValid(Slot.ClientLastKnownItem)) {
                Slot.ClientLastKnownItem->OnClientInactiveItem();

                if (Slot.AppliesEquipmentEffects() && GetOwner()) {
                    if (AMythicCharacter* CharOwner = Cast<AMythicCharacter>(GetOwner())) {
                        if (Slot.SlotDefinition) {
                            CharOwner->RemoveLocalEquipmentMesh(Slot.SlotDefinition->SlotType);
                        }
                    }
                }

                Slot.ClientLastKnownItem = nullptr;
            }
        }
    }

    const int32 NumRemoved = RemovedIndices.Num();
    const int32 OldSize = FinalSize + NumRemoved;

    SetupLocalViewModel();

    if (NumRemoved > 0) {
        OnInventorySizeChanged.Broadcast(FinalSize, OldSize);
    }
}

UInventoryVM *UMythicInventoryComponent::GetViewModel() const {
    return ViewModel;
}

int32 UMythicInventoryComponent::GetItemCount(UItemDefinition *RequiredItem) const {
    if (!RequiredItem) {
        return 0;
    }

    int32 count = 0;
    for (const FMythicInventorySlotEntry &Slot : Slots.Items) {
        if (Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemDefinition() == RequiredItem) {
            count += Slot.SlottedItemInstance->GetStacks();
        }
    }

    return count;
}

void UMythicInventoryComponent::ServerRemoveItem_Implementation(UMythicItemInstance *ItemInstance, int32 Amount) {
    if (IsOwnerMutationFrozen(GetOwner())) return;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("RemoveItem:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("RemoveItem:: Called without Authority!"));
    checkf(Amount > 0, TEXT("RemoveItem:: Invalid Amount!"));
    checkf(ItemInstance != nullptr, TEXT("RemoveItem:: Invalid ItemInstance!"));

    if (ItemInstance->GetInventoryComponent() != this) {
        UE_LOG(Myth, Error, TEXT("RemoveItem:: ItemInstance is not from this inventory!"));
        return;
    }

    int32 count = 0;

    if (ItemInstance->GetStacks() <= Amount) {
        count += ItemInstance->GetStacks();
        ItemInstance->Destroy();
    }
    else {
        ItemInstance->SetStackSize(ItemInstance->GetStacks() - Amount);
        count += Amount;
    }

    UE_LOG(Myth, Verbose, TEXT("Removed %d items from inventory"), count);
}

void UMythicInventoryComponent::ServerRemoveItemByDefinition_Implementation(UItemDefinition *ItemDef, int32 Amount) {
    if (IsOwnerMutationFrozen(GetOwner())) return;
    AActor *lOwner = GetOwner();
    checkf(lOwner != nullptr, TEXT("RemoveItem:: Invalid Inventory Owner"));
    checkf(lOwner->HasAuthority(), TEXT("RemoveItem:: Called without Authority!"));
    checkf(ItemDef != nullptr, TEXT("RemoveItem:: Invalid ItemDef!"));
    checkf(Amount > 0, TEXT("RemoveItem:: Invalid Amount!"));

    int32 RemovedSoFar = 0;
    for (int32 i = 0; i < Slots.Items.Num(); ++i) {
        FMythicInventorySlotEntry &Slot = Slots.Items[i];
        UMythicItemInstance *item = Slot.SlottedItemInstance;
        if (!item) {
            continue;
        }

        if (item->GetItemDefinition() == ItemDef) {
            const int32 ItemStacks = item->GetStacks();
            const int32 RemainingToRemove = Amount - RemovedSoFar;

            if (ItemStacks <= RemainingToRemove) {
                RemovedSoFar += ItemStacks;
                item->Destroy();
            }
            else {
                Slot.SlottedItemInstance->SetStackSize(ItemStacks - RemainingToRemove);
                RemovedSoFar += RemainingToRemove;
            }

            if (RemovedSoFar >= Amount) {
                break;
            }
        }
    }

    UE_LOG(Myth, Verbose, TEXT("Removed %d items from inventory"), RemovedSoFar);
}

bool UMythicInventoryComponent::TryResetSlots() {
    const int32 Count = Slots.Num();
    TArray<FStagedSlotMutation> Plan;
    for (int32 Index = 0; Index < Count; ++Index) {
        if (auto *Item = Slots.Items[Index].SlottedItemInstance.Get()) {
            Plan.Add({this, Index, Item, nullptr});
        }
    }
    return CommitRetiringItems(Plan, true);
}

bool UMythicInventoryComponent::GetSlotEntry(int32 Index, FMythicInventorySlotEntry &OutEntry) const {
    if (Slots.IsValidIndex(Index)) {
        OutEntry = Slots.Items[Index];
        return true;
    }
    return false;
}

float UMythicInventoryComponent::ComputeSlotWeight(float UnitWeight, int32 StackCount) {
    return FMath::Max(0.0f, UnitWeight) * static_cast<float>(FMath::Max(0, StackCount));
}

float UMythicInventoryComponent::GetTotalCarriedWeight() const {
    float Total = 0.0f;
    for (const FMythicInventorySlotEntry &Entry : Slots.GetItems()) {
        const UMythicItemInstance *Inst = Entry.SlottedItemInstance;
        if (Inst && Inst->GetItemDefinition()) {
            Total += ComputeSlotWeight(Inst->GetItemDefinition()->Weight, Inst->GetStacks());
        }
    }
    return Total;
}

int32 UMythicInventoryComponent::GetTotalCurrency() const {
    int32 Total = 0;
    for (const FMythicInventorySlotEntry &Entry : Slots.GetItems()) {
        const UMythicItemInstance *Inst = Entry.SlottedItemInstance;
        if (Inst && Inst->GetItemDefinition() && Inst->GetItemDefinition()->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) {
            Total += FMath::Max(0, Inst->GetStacks());
        }
    }
    return Total;
}

int32 UMythicInventoryComponent::SpendCurrency(int32 Amount) {
    if (IsOwnerMutationFrozen(GetOwner())) return 0;
    const AActor *lOwner = GetOwner();
    if (!lOwner || !lOwner->HasAuthority() || Amount <= 0) {
        return 0;
    }

    int32 SpentSoFar = 0;
    for (int32 i = 0; i < Slots.Items.Num() && SpentSoFar < Amount; ++i) {
        UMythicItemInstance *Item = Slots.Items[i].SlottedItemInstance;
        if (!Item) {
            continue;
        }
        const UItemDefinition *Def = Item->GetItemDefinition();
        if (!Def || !Def->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) {
            continue;
        }
        const int32 Stacks = Item->GetStacks();
        if (Stacks <= 0) {
            continue;
        }
        const int32 Take = FMath::Min(Stacks, Amount - SpentSoFar);
        ServerRemoveItem(Item, Take);
        SpentSoFar += Take;
    }
    return SpentSoFar;
}

void UMythicInventoryComponent::NotifyItemInstanceUpdated(const int32 SlotIndex,
                                                           const bool bReconcileAffixes) {
    if (IsValid(ViewModel)) {
        ViewModel->RefreshSlotFromInventory(this, SlotIndex);
    }
    OnSlotUpdated.Broadcast(SlotIndex);

    // Equipment, restore, socket, crafting and durability mutations all converge here after their authoritative
    // item state is committed. Reconcile the complete equipped snapshot set so cross-item stacking/conflicts cannot
    // depend on fragment callback order and reconnect/load never relies on a stale incremental ledger.
    if (bReconcileAffixes && GetOwner() && GetOwner()->HasAuthority()
        && Slots.Items.IsValidIndex(SlotIndex)
        && Slots.Items[SlotIndex].AppliesEquipmentEffects()) {
        ReconcileEquippedAffixes();
    }
}

void UMythicInventoryComponent::ReconcileEquippedAffixes() {
    if (UMythicAffixApplicationComponent *Application = ResolveAffixApplicationComponent()) {
        Application->RequestAuthoritativeReconciliation();
    }
}

void UMythicInventoryComponent::AddSlot(UInventorySlotDefinition *SlotDefinition, int32 Count) {
    if (IsOwnerMutationFrozen(GetOwner())) return;
    if (!SlotDefinition || Count <= 0) {
        return;
    }

    if (!GetOwner()->HasAuthority()) {
        UE_LOG(Myth, Warning, TEXT("AddSlot called without authority!"));
        return;
    }

    for (int32 i = 0; i < Count; ++i) {
        FMythicInventorySlotEntry NewSlot;
        NewSlot.SlotDefinition = SlotDefinition;
        NewSlot.SlotDomain = EMythicInventorySlotDomain::Carried;

        Slots.AddSlot(NewSlot);
    }

    UE_LOG(Myth, Verbose, TEXT("Added %d slots of type %s"), Count, *SlotDefinition->GetName());
}

bool UMythicInventoryComponent::RemoveSlot(UInventorySlotDefinition *SlotDefinition, int32 Count, bool bDropItems) {
    if (IsOwnerMutationFrozen(GetOwner())) return false;
    if (!SlotDefinition || Count <= 0) {
        return false;
    }

    if (!GetOwner()->HasAuthority()) {
        UE_LOG(Myth, Warning, TEXT("RemoveSlot called without authority!"));
        return false;
    }

    int32 RemovedCount = 0;

    for (int32 i = Slots.Items.Num() - 1; i >= 0; --i) {
        if (RemovedCount >= Count) {
            break;
        }

        if (Slots.Items[i].SlotDefinition == SlotDefinition && Slots.Items[i].SlottedItemInstance == nullptr) {
            Slots.RemoveSlotAt(i);
            RemovedCount++;
        }
    }

    for (int32 i = Slots.Items.Num() - 1; i >= 0; --i) {
        if (RemovedCount >= Count) {
            break;
        }

        if (Slots.Items[i].SlotDefinition == SlotDefinition) {
            UMythicItemInstance *Item = Slots.Items[i].SlottedItemInstance;
            if (Item) {
                if (bDropItems) {
                    if (!DropItem(i, GetOwner()->GetActorLocation())) {
                        continue;
                    }
                }
                else {
                    if (!SetItemInSlotInternal(i, nullptr)) {
                        continue;
                    }
                    Item->Destroy();
                }
            }

            Slots.RemoveSlotAt(i);
            RemovedCount++;
        }
    }

    return RemovedCount > 0;
}

EMythicInventoryActionResult UMythicInventoryComponent::TrySplitStackToFreeSlot(
    const FMythicInventorySourceLocator &Source,
    const int32 SplitAmount,
    int32 &OutTargetSlotIndex) {
    if (IsOwnerMutationFrozen(GetOwner())) return EMythicInventoryActionResult::CommitFailed;
    OutTargetSlotIndex = INDEX_NONE;

    UMythicItemInstance *SourceItem = nullptr;
    const EMythicInventoryActionResult SourceResult = ResolveSourceLocator(Source, SourceItem);
    if (SourceResult != EMythicInventoryActionResult::Succeeded) {
        return SourceResult;
    }
    const FMythicInventorySlotEntry &SourceSlot = Slots.Items[Source.SlotIndex];
    if (!SourceSlot.bCanPlayerTake || SourceSlot.IsGearSlot()) {
        return EMythicInventoryActionResult::SourceProtected;
    }
    if (SplitAmount <= 0 || SplitAmount >= Source.ExpectedQuantity) {
        return EMythicInventoryActionResult::InvalidQuantity;
    }

    for (int32 CandidateIndex = 0; CandidateIndex < Slots.Num(); ++CandidateIndex) {
        if (CandidateIndex == Source.SlotIndex) {
            continue;
        }
        const FMythicInventorySlotEntry &Candidate = Slots.Items[CandidateIndex];
        if (Candidate.GroupTag == SourceSlot.GroupTag
            && !Candidate.IsGearSlot()
            && Candidate.bCanPlayerPut
            && !Candidate.SlottedItemInstance
            && CanSlotAcceptItem(CandidateIndex, SourceItem, true)) {
            OutTargetSlotIndex = CandidateIndex;
            break;
        }
    }
    if (OutTargetSlotIndex == INDEX_NONE) {
        return EMythicInventoryActionResult::InventoryFull;
    }

    UMythicItemInstance *NewItem = SourceItem->CloneForStackSplit(this, SplitAmount);
    if (!NewItem) {
        OutTargetSlotIndex = INDEX_NONE;
        return EMythicInventoryActionResult::CommitFailed;
    }
    if (!SetItemInSlot(OutTargetSlotIndex, NewItem)) {
        NewItem->MarkAsGarbage();
        OutTargetSlotIndex = INDEX_NONE;
        return EMythicInventoryActionResult::CommitFailed;
    }

    SourceItem->SetStackSize(Source.ExpectedQuantity - SplitAmount);
    return EMythicInventoryActionResult::Succeeded;
}

bool UMythicInventoryComponent::SortsBefore(
    const UMythicItemInstance &A,
    const UMythicItemInstance &B,
    const ESortMode Mode) {
    const UItemDefinition *DefA = A.GetItemDefinition();
    const UItemDefinition *DefB = B.GetItemDefinition();
    if (DefA != DefB && (!DefA || !DefB)) {
        return DefA != nullptr;
    }

    if (DefA && DefB) {
        switch (Mode) {
        case ESortMode::ByRarity: {
            const int32 RarityA = static_cast<int32>(DefA->Rarity.GetValue());
            const int32 RarityB = static_cast<int32>(DefB->Rarity.GetValue());
            if (RarityA != RarityB) return RarityA > RarityB;
            break;
        }
        case ESortMode::ByType: {
            const int32 TypeOrder = DefA->ItemType.ToString().Compare(
                DefB->ItemType.ToString(), ESearchCase::CaseSensitive);
            if (TypeOrder != 0) return TypeOrder < 0;
            break;
        }
        case ESortMode::ByName:
            // The stable authored source-name tie below is also this mode's
            // primary key; never sort physical slots by localized display text.
            break;
        case ESortMode::ByValue:
            if (DefA->Value != DefB->Value) return DefA->Value > DefB->Value;
            break;
        case ESortMode::ByWeight: {
            const bool bFiniteA = FMath::IsFinite(DefA->Weight);
            const bool bFiniteB = FMath::IsFinite(DefB->Weight);
            if (bFiniteA != bFiniteB) return bFiniteA;
            // Exact finite ordering is deliberate: approximate equality is not transitive and therefore
            // cannot participate in the strict-weak comparator required by TArray::Sort.
            if (bFiniteA && DefA->Weight != DefB->Weight) {
                return DefA->Weight > DefB->Weight;
            }
            break;
        }
        }

        const int32 NameOrder = StableAuthoredItemName(DefA).Compare(
            StableAuthoredItemName(DefB), ESearchCase::CaseSensitive);
        if (NameOrder != 0) return NameOrder < 0;

        const FPrimaryAssetId AssetIdA = DefA->GetPrimaryAssetId();
        const FPrimaryAssetId AssetIdB = DefB->GetPrimaryAssetId();
        const FString StableDefinitionA = AssetIdA.IsValid()
            ? AssetIdA.ToString() : DefA->GetPathName();
        const FString StableDefinitionB = AssetIdB.IsValid()
            ? AssetIdB.ToString() : DefB->GetPathName();
        const int32 DefinitionOrder = StableDefinitionA.Compare(
            StableDefinitionB, ESearchCase::CaseSensitive);
        if (DefinitionOrder != 0) return DefinitionOrder < 0;
    }

    const int32 GuidOrder = CompareGuidTuple(
        A.GetItemInstanceGuid(), B.GetItemInstanceGuid());
    if (GuidOrder != 0) return GuidOrder < 0;

    // Invalid fixture identities still need strict weak ordering in automation;
    // production physical items are required to have distinct valid GUIDs.
    return A.GetPathName().Compare(B.GetPathName(), ESearchCase::CaseSensitive) < 0;
}

EMythicInventoryActionResult UMythicInventoryComponent::TrySortGroup(
    const FGameplayTag GroupTag,
    const ESortMode Mode) {
    AActor *lOwner = GetOwner();
    if (!lOwner || !lOwner->HasAuthority()) {
        return EMythicInventoryActionResult::InvalidRequest;
    }

    if (!GroupTag.IsValid()
        || static_cast<uint8>(Mode) > static_cast<uint8>(ESortMode::ByWeight)) {
        return EMythicInventoryActionResult::InvalidGroup;
    }

    TArray<int32> GroupSlotIndices;
    TArray<UMythicItemInstance *> GroupItems;

    for (int32 i = 0; i < Slots.Num(); ++i) {
        const FMythicInventorySlotEntry &Slot = Slots.Items[i];
        if (Slot.GroupTag != GroupTag) {
            continue;
        }
        if (Slot.IsGearSlot()) {
            return EMythicInventoryActionResult::InvalidGroup;
        }
        if (!Slot.bCanPlayerTake) {
            return EMythicInventoryActionResult::SourceProtected;
        }
        if (!Slot.bCanPlayerPut) {
            return EMythicInventoryActionResult::TargetProtected;
        }
        GroupSlotIndices.Add(i);
        if (Slot.SlottedItemInstance) {
            GroupItems.Add(Slot.SlottedItemInstance);
        }
    }

    if (GroupSlotIndices.IsEmpty()) {
        return EMythicInventoryActionResult::InvalidGroup;
    }
    if (GroupItems.Num() <= 1) {
        return EMythicInventoryActionResult::Succeeded;
    }

    GroupItems.Sort([Mode](const UMythicItemInstance &A, const UMythicItemInstance &B) {
        return UMythicInventoryComponent::SortsBefore(A, B, Mode);
    });

    TArray<FStagedSlotMutation> Mutations;
    Mutations.Reserve(GroupSlotIndices.Num());
    for (int32 GroupIndex = 0; GroupIndex < GroupSlotIndices.Num(); ++GroupIndex) {
        const int32 SlotIndex = GroupSlotIndices[GroupIndex];
        UMythicItemInstance *ProposedItem = GroupItems.IsValidIndex(GroupIndex)
            ? GroupItems[GroupIndex] : nullptr;
        Mutations.Add({
            this,
            SlotIndex,
            Slots.Items[SlotIndex].SlottedItemInstance,
            ProposedItem,
        });
    }
    return CommitSlotMutationsTransactional(Mutations)
        ? EMythicInventoryActionResult::Succeeded
        : EMythicInventoryActionResult::CommitFailed;
}

int32 UMythicInventoryComponent::TransferAllTakeableItemsToInventory(
    UMythicInventoryComponent *Target,
    const FGameplayTag OptionalTypeFilter) {
    if (IsOwnerMutationFrozen(GetOwner())) return 0;
    AActor *SourceOwner = GetOwner();
    AActor *TargetOwner = Target ? Target->GetOwner() : nullptr;
    if (!SourceOwner || !SourceOwner->HasAuthority()
        || !TargetOwner || !TargetOwner->HasAuthority()
        || Target == this) {
        return 0;
    }

    int32 TotalTransferred = 0;
    for (int32 SlotIndex = Slots.Num() - 1; SlotIndex >= 0; --SlotIndex) {
        const FMythicInventorySlotEntry &Slot = Slots.Items[SlotIndex];
        UMythicItemInstance *Item = Slot.SlottedItemInstance;
        if (!Item || Slot.IsGearSlot() || !Slot.bCanPlayerTake) {
            continue;
        }
        if (OptionalTypeFilter.IsValid()) {
            const UItemDefinition *Definition = Item->GetItemDefinition();
            if (!Definition || !Definition->ItemType.MatchesTag(OptionalTypeFilter)) {
                continue;
            }
        }

        UMythicItemInstance *Released = ReleaseFromSlot(SlotIndex);
        if (!Released) {
            continue;
        }
        const int32 OriginalQuantity = Released->GetStacks();
        const int32 Added = Target->AddToAnySlot(Released, true);
        TotalTransferred += FMath::Clamp(Added, 0, OriginalQuantity);
        if (Added <= 0 || (Added < OriginalQuantity && IsValid(Released))) {
            SetItemInSlot(SlotIndex, Released);
        }
    }
    return TotalTransferred;
}

EMythicInventoryActionResult UMythicInventoryComponent::TryUseItemInSlot(
    const FMythicInventorySourceLocator &Source,
    int32 &OutQuantityConsumed) {
    OutQuantityConsumed = 0;
    if (!GetOwner() || !GetOwner()->HasAuthority() || IsOwnerUseInProgress(GetOwner())) return EMythicInventoryActionResult::CommitFailed;
    UMythicItemInstance *Item = nullptr;
    const EMythicInventoryActionResult SourceResult = ResolveSourceLocator(Source, Item);
    if (SourceResult != EMythicInventoryActionResult::Succeeded) {
        return SourceResult;
    }
    const FMythicInventorySlotEntry &SourceEntry = Slots.Items[Source.SlotIndex];
    if (!SourceEntry.bCanPlayerTake) {
        return EMythicInventoryActionResult::SourceProtected;
    }
    if (!CanUseItemInSlot(Source.SlotIndex)) return EMythicInventoryActionResult::NotUsable;

    return ExecuteConsumableUse(Source, OutQuantityConsumed);
}

EMythicInventoryActionResult UMythicInventoryComponent::TrySetItemJunk(
    const FMythicInventorySourceLocator &Source,
    const bool bJunk) {
    UMythicItemInstance *Item = nullptr;
    const EMythicInventoryActionResult SourceResult = ResolveSourceLocator(Source, Item);
    if (SourceResult != EMythicInventoryActionResult::Succeeded) {
        return SourceResult;
    }
    const FMythicInventorySlotEntry &SourceEntry = Slots.Items[Source.SlotIndex];
    if (!SourceEntry.bCanPlayerTake) {
        return EMythicInventoryActionResult::SourceProtected;
    }
    if (SourceEntry.IsGearSlot()) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    const UItemDefinition *Definition = Item->GetItemDefinition();
    if (!Definition) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    if (Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_CURRENCY)) {
        return EMythicInventoryActionResult::InvalidRequest;
    }
    Item->ServerSetMarkedJunk(bJunk);
    return EMythicInventoryActionResult::Succeeded;
}

bool UMythicInventoryComponent::CanUseItemInSlot(int32 SlotIndex) const {
    if (!Slots.IsValidIndex(SlotIndex)) {
        return false;
    }

    const FMythicInventorySlotEntry &Entry = Slots.Items[SlotIndex];
    if (!Entry.bCanPlayerTake) {
        return false;
    }
    if (Entry.AppliesEquipmentEffects()) return false;

    UMythicItemInstance *Item = Entry.SlottedItemInstance;
    if (!IsValid(Item) || Item->GetStacks()<=0) {
        return false;
    }

    const auto* Effect=Item->GetFragment<UConsumableEffectFragment>();
    const auto* Action=Item->GetFragment<UConsumableActionFragment>();
    if ((!Effect && !Action) || (Effect && Action)) return false;
    if (Item->CountFragmentsOfClass(UConsumableEffectFragment::StaticClass())
        +Item->CountFragmentsOfClass(UConsumableActionFragment::StaticClass())!=1) return false;
    auto* Definition=Item->GetItemDefinition();
    const auto* Authored=Definition ? UItemDefinition::GetFragment<UConsumableEffectFragment>(Definition):nullptr;
    const bool bTyped=Effect && (Effect->ConsumableEffectConfig.bHealing || Effect->ConsumableEffectConfig.bUtility
        || (Authored && (Authored->ConsumableEffectConfig.bHealing || Authored->ConsumableEffectConfig.bUtility)));
    if (bTyped) {
        // Quick use is an authored consumable capability. Fresh factory items do not need a
        // legacy mutable action tag, and malformed saved variants cannot bypass this contract.
        if (!Authored || Effect->GetOwningItemInstance()!=Item || !Effect->CanBeStackedWith(Authored)) return false;
        int32 EffectCount=0;
        for (const UItemFragment* Fragment:Definition->Fragments) {
            if (Cast<UConsumableActionFragment>(Fragment)) return false;
            if (Cast<UConsumableEffectFragment>(Fragment)) ++EffectCount;
        }
        if (EffectCount!=1) return false;
        const auto& Effects=Effect->ConsumableEffectConfig.Effects;
        if (Effects.IsEmpty() || Effects.Num()>32) return false;
        for (const auto& Payload:Effects) {
            if (!Payload.GameplayEffectClass || !FMath::IsFinite(Payload.EffectLevel) || Payload.EffectLevel<=0
                || Payload.SetByCallerMagnitudes.Num()>FConsumableEffectEntry::MaxSetByCallerMagnitudes) return false;
            for (const auto& Magnitude:Payload.SetByCallerMagnitudes)
                if (!Magnitude.Key.IsValid() || !FMath::IsFinite(Magnitude.Value)) return false;
        }
        return true;
    }

    if (!Item->HasTag(ITEMIZATION_ACTIONTYPE_ININVENTORY)) {
        const UItemDefinition *Def = Item->GetItemDefinition();
        if (!Def || !Def->ItemType.MatchesTag(ITEMIZATION_ACTIONTYPE_ININVENTORY)) {
            return false;
        }
    }

    return true;
}
