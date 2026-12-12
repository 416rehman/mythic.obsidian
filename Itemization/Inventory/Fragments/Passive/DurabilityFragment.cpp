
#include "DurabilityFragment.h"
#include "TalentFragment.h"

#include "Mythic.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Player/MythicPlayerController.h"

void UDurabilityFragment::OnInstanced(UMythicItemInstance *Instance) {
    Super::OnInstanced(Instance);

    DurabilityRuntimeReplicatedData.Current = FMath::Max(0, DurabilityConfig.MaxDurability);
    DurabilityRuntimeReplicatedData.bBroken = false;
}

void UDurabilityFragment::ServerApplyWear(int32 Amount) {
    const AActor *Owner = GetOwningActor();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    if (const auto Beat = ApplyWear(Amount)) {
        PublishWear(*Beat, true);
    }
}

TOptional<EMythicItemDurabilityBeat> UDurabilityFragment::ApplyWear(int32 Amount) {
    if (Amount <= 0 || DurabilityConfig.MaxDurability <= 0 || DurabilityRuntimeReplicatedData.bBroken) {
        return {};
    }

    const int32 Before = DurabilityRuntimeReplicatedData.Current;
    DurabilityRuntimeReplicatedData.Current = FMath::Max(0, Before - Amount);
    if (DurabilityRuntimeReplicatedData.Current <= 0) {
        DurabilityRuntimeReplicatedData.bBroken = true;
        UE_LOG(Myth, Log, TEXT("UDurabilityFragment: item %s broke (durability hit 0)."), *GetNameSafe(GetOwningItemInstance()));
        return EMythicItemDurabilityBeat::Broken;
    }

    // Derive the crossing from saved durability so a reload below the threshold cannot replay the warning.
    const int32 Low = FMath::CeilToInt(DurabilityConfig.MaxDurability * DurabilityConfig.LowDurabilityWarnFraction);
    if ((Before > Low || Before == DurabilityConfig.MaxDurability) && DurabilityRuntimeReplicatedData.Current <= Low) {
        return EMythicItemDurabilityBeat::LowWarning;
    }
    return {};
}

bool UDurabilityFragment::ServerConsumeReceiptWear(const int64 Amount) {
    const AActor *Owner = GetOwningActor();
    if (!Owner || !Owner->HasAuthority() || Amount <= 0
        || DurabilityConfig.MaxDurability <= 0) {
        return false;
    }
    // A recovered cumulative receipt is a semantic cost interval, while the
    // physical durability pool is saturating. If another valid authority cost
    // already broke the item, this interval is still consumed and must never
    // reappear after repair.
    if (DurabilityRuntimeReplicatedData.bBroken
        || DurabilityRuntimeReplicatedData.Current <= 0) {
        return true;
    }
    if (const auto Beat = ApplyWear(static_cast<int32>(FMath::Min<int64>(Amount, MAX_int32)))) {
        PublishWear(*Beat, true);
    }
    return true;
}

void UDurabilityFragment::ServerRepair(int32 Amount) {
    const AActor *Owner = GetOwningActor();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    if (Amount <= 0 || DurabilityConfig.MaxDurability <= 0) {
        return;
    }

    DurabilityRuntimeReplicatedData.Current = static_cast<int32>(FMath::Min<int64>(
        DurabilityConfig.MaxDurability, int64(DurabilityRuntimeReplicatedData.Current) + Amount));
    if (DurabilityRuntimeReplicatedData.Current > 0 && DurabilityRuntimeReplicatedData.bBroken) {
        DurabilityRuntimeReplicatedData.bBroken = false;
        UE_LOG(Myth, Log, TEXT("UDurabilityFragment: item %s repaired (durability %d)."),
               *GetNameSafe(GetOwningItemInstance()), DurabilityRuntimeReplicatedData.Current);
        NotifyBrokenStateChanged();
    }
}

void UDurabilityFragment::PublishWear(EMythicItemDurabilityBeat Beat, bool bReconcileAffixes) const {
    NotifyDurabilityBeat(Beat);
    if (Beat == EMythicItemDurabilityBeat::Broken) {
        NotifyBrokenStateChanged(bReconcileAffixes);
    }
}

void UDurabilityFragment::NotifyDurabilityBeat(EMythicItemDurabilityBeat Beat) const {
    const UMythicItemInstance *Inst = GetOwningItemInstance();
    if (!Inst) {
        return;
    }
    UMythicInventoryComponent *Inv = Inst->GetInventoryComponent();
    if (!Inv) {
        return;
    }
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(Inv->GetOwner());
    if (!PC) {
        return;
    }
    FText ItemName;
    if (const UItemDefinition *Def = Inst->GetItemDefinition()) {
        ItemName = Def->Name;
    }
    PC->ClientNotifyItemDurability(ItemName, Beat);
}

void UDurabilityFragment::NotifyBrokenStateChanged(bool bReconcileAffixes) const {
    UMythicItemInstance *Inst = GetOwningItemInstance();
    if (!Inst) {
        return;
    }
    if (UMythicInventoryComponent *Inventory = Inst->GetInventoryComponent();
        Inventory && Inst->GetSlot() != INDEX_NONE) {
        for (UItemFragment *Fragment : Inst->GetFragmentsView()) {
            if (auto *Talent = Cast<UTalentFragment>(Fragment)) Talent->RefreshWornTalents();
        }
        Inventory->NotifyItemInstanceUpdated(Inst->GetSlot(), bReconcileAffixes);
    }
}

bool UDurabilityFragment::CanBeStackedWith(const UItemFragment *Other) const {
    if (!Super::CanBeStackedWith(Other)) {
        return false;
    }
    const UDurabilityFragment *OtherFragment = Cast<UDurabilityFragment>(Other);
    if (!OtherFragment) {
        return false;
    }
    return DurabilityConfig.MaxDurability == OtherFragment->DurabilityConfig.MaxDurability
        && DurabilityRuntimeReplicatedData.Current == OtherFragment->DurabilityRuntimeReplicatedData.Current
        && DurabilityRuntimeReplicatedData.bBroken == OtherFragment->DurabilityRuntimeReplicatedData.bBroken;
}
