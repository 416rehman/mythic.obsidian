#include "MythicQuickUseComponent.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Player/MythicPlayerController.h"
#include "Net/UnrealNetwork.h"

UMythicQuickUseComponent::UMythicQuickUseComponent() { PrimaryComponentTick.bCanEverTick=false; SetIsReplicatedByDefault(true); }
void UMythicQuickUseComponent::BeginPlay() {
    Super::BeginPlay();
    if (auto* PC=Cast<APlayerController>(GetOwner())) PC->OnPossessedPawnChanged.AddDynamic(this,&ThisClass::HandlePawn);
    RefreshInventories();
}
void UMythicQuickUseComponent::EndPlay(const EEndPlayReason::Type Reason) {
    if (auto* PC=Cast<APlayerController>(GetOwner())) PC->OnPossessedPawnChanged.RemoveDynamic(this,&ThisClass::HandlePawn);
    UnbindInventories();
    Super::EndPlay(Reason);
}
void UMythicQuickUseComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(ThisClass,SelectedHealing,COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ThisClass,SelectedUtility,COND_OwnerOnly);
}
void UMythicQuickUseComponent::HandlePawn(APawn*,APawn*) { RefreshInventories(); }
void UMythicQuickUseComponent::UnbindInventories() {
    for (auto &Weak : BoundInventories) {
        if (auto *Inventory = Weak.Get()) Inventory->OnInventoryContentsChanged.RemoveAll(this);
    }
    BoundInventories.Reset();
}
void UMythicQuickUseComponent::RefreshInventories() {
    UnbindInventories();
    if (auto* PC=Cast<AMythicPlayerController>(GetOwner())) for (auto* Inventory:PC->GetInventoryView()) if (Inventory) {
        BoundInventories.Add(Inventory);
        Inventory->OnInventoryContentsChanged.AddUObject(this, &ThisClass::RebuildEntries);
    }
    RebuildEntries();
}
namespace {
void AddQuickUseEntry(TArray<FMythicQuickUseEntry> &Entries, TMap<FMythicQuickUseKey, int32> &Indices,
                      const FMythicQuickUseKey &Key, const UItemDefinition &Definition, int32 Quantity, int32 Priority) {
    if (const auto *Index = Indices.Find(Key)) {
        Entries[*Index].Quantity += Quantity;
        return;
    }
    Indices.Add(Key, Entries.Num());
    auto &Entry = Entries.AddDefaulted_GetRef();
    Entry.Key = Key;
    Entry.Name = Definition.Name;
    Entry.Icon = Definition.Icon2d;
    Entry.Description = Definition.Description;
    Entry.Quantity = Quantity;
    Entry.SortPriority = Priority;
}
}

void UMythicQuickUseComponent::RebuildEntries() {
    HealingEntries.Reset();
    UtilityEntries.Reset();
    TMap<FMythicQuickUseKey, int32> HealingIndices, UtilityIndices;
    for (auto &Weak : BoundInventories) {
        auto *Inventory = Weak.Get();
        if (!Inventory) continue;
        for (int32 Index = 0; Index < Inventory->GetNumSlots(); ++Index) {
            const auto Use = Inventory->ResolveItemUse(Index);
            if (!Use.Effect || (!Use.Config->bHealing && !Use.Config->bUtility)) continue;
            const auto *Item = Use.Effect->GetOwningItemInstance();
            auto *Definition = Item->GetItemDefinition();
            FMythicQuickUseKey Key;
            Key.Definition = FSoftObjectPath(Definition);
            Key.Variant = Use.Config->QuickUseVariant;
            Key.Rolls = Use.Effect->GetRolls();
            const auto Add = [&](auto &Entries, auto &Indices) {
                AddQuickUseEntry(Entries, Indices, Key, *Definition, Item->GetStacks(), Use.Config->QuickUsePriority);
            };
            if (Use.Config->bHealing) Add(HealingEntries, HealingIndices);
            if (Use.Config->bUtility) Add(UtilityEntries, UtilityIndices);
        }
    }
    const auto Sort = [](const FMythicQuickUseEntry &A, const FMythicQuickUseEntry &B) {
        if (A.SortPriority!=B.SortPriority) return A.SortPriority<B.SortPriority;
        const int32 NameOrder=A.Name.CompareTo(B.Name);
        if (NameOrder!=0) return NameOrder<0;
        if (A.Key.Definition != B.Key.Definition) return A.Key.Definition.LexicalLess(B.Key.Definition);
        if (A.Key.Variant != B.Key.Variant) return A.Key.Variant.LexicalLess(B.Key.Variant);
        const auto &Left = A.Key.Rolls;
        const auto &Right = B.Key.Rolls;
        for (int32 Index = 0; Index < FMath::Min(Left.Num(), Right.Num()); ++Index) {
            if (Left[Index].Tag != Right[Index].Tag) return Left[Index].Tag.GetTagName().LexicalLess(Right[Index].Tag.GetTagName());
            if (Left[Index].Magnitude != Right[Index].Magnitude) return Left[Index].Magnitude > Right[Index].Magnitude;
        }
        return Left.Num() < Right.Num();
    };
    HealingEntries.Sort(Sort); UtilityEntries.Sort(Sort);
    if (GetOwner()->HasAuthority()) {
        if (!SelectedHealing.IsValid() && !HealingEntries.IsEmpty()) SelectedHealing=HealingEntries[0].Key;
        if (!SelectedUtility.IsValid() && !UtilityEntries.IsEmpty()) SelectedUtility=UtilityEntries[0].Key;
    }
    OnEntriesChanged.Broadcast();
}
bool UMythicQuickUseComponent::Select(bool bHealing,const FMythicQuickUseKey& Key) {
    if (!GetEntries(bHealing).ContainsByPredicate([&](const auto& Entry){return Entry.Key==Key && Entry.Quantity>0;})) return false;
    ServerSelect(bHealing,Key); return true;
}
void UMythicQuickUseComponent::ServerSelect_Implementation(bool bHealing,FMythicQuickUseKey Key) {
    RefreshInventories();
    if (!GetEntries(bHealing).ContainsByPredicate([&](const auto& Entry){return Entry.Key==Key && Entry.Quantity>0;})) return;
    (bHealing ? SelectedHealing:SelectedUtility)=Key; OnEntriesChanged.Broadcast();
}
void UMythicQuickUseComponent::RestoreSelections(const FMythicQuickUseKey& Healing,const FMythicQuickUseKey& Utility) {
    if (!GetOwner()->HasAuthority()) return;
    SelectedHealing=Healing; SelectedUtility=Utility; RefreshInventories();
}
void UMythicQuickUseComponent::UseSelected(bool bHealing) {
    auto* PC=Cast<AMythicPlayerController>(GetOwner()); if (!PC || !PC->IsLocalController()) return;
    const auto Key=GetSelected(bHealing); if (!Key.IsValid()) return;
    // Scan only on use, select one exact physical stack; no fallback to a different variant.
    for (auto* Inventory:PC->GetInventoryView()) if (Inventory) {
        const auto& Slots=Inventory->GetAllSlots();
        for (int32 Index=0;Index<Slots.Num();++Index) {
            const auto Use = Inventory->ResolveItemUse(Index);
            if (!Use.Effect || !(bHealing ? Use.Config->bHealing : Use.Config->bUtility)) continue;
            auto *Item = Use.Effect->GetOwningItemInstance();
            if (Key.Definition != FSoftObjectPath(Item->GetItemDefinition()) || Key.Variant != Use.Config->QuickUseVariant
                || Key.Rolls != Use.Effect->GetRolls()) continue;
            FMythicInventorySourceLocator Source;
            Source.Inventory=Inventory; Source.SlotIndex=Index; Source.ExpectedItemGuid=Item->GetItemInstanceGuid(); Source.ExpectedQuantity=Item->GetStacks();
            Source.UsePurpose=bHealing ? EMythicItemUsePurpose::Healing:EMythicItemUsePurpose::Utility;
            PC->SubmitInventoryUse(Source); return;
        }
    }
}
