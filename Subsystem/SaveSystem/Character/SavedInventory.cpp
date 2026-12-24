#include "SavedInventory.h"

#include "Settings/MythicPersistenceSettings.h"
#include "Mythic/Itemization/Inventory/MythicInventoryComponent.h"
#include "Mythic/Itemization/Inventory/MythicItemInstance.h"
#include "Mythic/Mythic.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Utility/MythicArchive.h"
#include "World/Entity/MythicEntityId.h"

namespace {
constexpr int32 CurrentInventorySaveFormatVersion = 3;

bool ValidateInventoryEnvelope(const FSerializedInventoryData &Data) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    if (Data.SaveFormatVersion != CurrentInventorySaveFormatVersion
        || !Data.SaveGameGuid.IsValid() || Data.StableContainerId.IsEmpty()
        || Data.StableContainerId.Len() > Limits.MaxStableContainerIdCharacters
        || Data.Slots.Num() > Limits.MaxInventorySlots) {
        return false;
    }

    int64 TotalBytes = 0;
    for (const FSerializedSlotData &Slot : Data.Slots) {
        if (Slot.ItemData.ByteData.Num() > Limits.MaxItemBytes) return false;
        TotalBytes += Slot.ItemData.ByteData.Num();
        if (TotalBytes > Limits.MaxInventoryBytes) return false;

        const bool bHasClass = Slot.ItemData.ItemClass.IsValid();
        const bool bHasPayload = !Slot.ItemData.ByteData.IsEmpty();
        if (bHasClass != bHasPayload || Slot.bHasItem != (bHasClass && bHasPayload)) return false;
    }
    return true;
}

}

FMythicInventoryRestoreContext FMythicInventoryRestoreContext::Resident(const FMythicEntityId &Id) {
    return {Id.GetAuthorityGuid(), FString(TEXT("resident/")) + Id.ToDebugString()};
}

bool FSerializedInventoryData::ReadResident(const TArray<uint8> &Snapshot, const FMythicEntityId &Id) {
    if (Snapshot.IsEmpty() || !Id.IsValid()) return false;
    FMemoryReader Reader(Snapshot, true);
    Reader.ArMaxSerializeSize = Snapshot.Num();
    FObjectAndNameAsStringProxyArchive Ar(Reader, false);
    Ar.ArMaxSerializeSize = Reader.ArMaxSerializeSize;
    StaticStruct()->SerializeItem(Ar, this, nullptr);
    const auto Expected = FMythicInventoryRestoreContext::Resident(Id);
    return !Ar.IsError() && Reader.AtEnd() && SaveGameGuid == Expected.SaveGameGuid
        && StableContainerId == Expected.StableContainerId && ValidateInventoryEnvelope(*this);
}

bool FSerializedItemData::Capture(UMythicItemInstance &Item) {
    ItemClass = FSoftClassPath(Item.GetClass());
    ByteData.Reset();
    FMemoryWriter Writer(ByteData);
    if (WritePayload(Item, Writer)) return true;
    ByteData.Reset();
    return false;
}

bool FSerializedItemData::CapturePart(UMythicItemInstance &Item, int32 Count) {
    if (Count == Item.GetStacks()) return Capture(Item);
    auto *Part = Item.CloneForStackSplit(Item.GetOwningActor(), Count);
    const bool bSaved = Part && Capture(*Part);
    if (Part) Part->MarkAsGarbage();
    return bSaved;
}

void FSerializedItemData::Visit(FArchive &Ar) {
    FString Class = ItemClass.ToString();
    Ar << Class;
    if (Ar.IsLoading()) ItemClass = FSoftClassPath(Class);
    if (!Ar.IsError()) MythicArchive::VisitBytes(Ar, ByteData);
}

bool FSerializedItemData::WritePayload(UMythicItemInstance &Item, FArchive &Writer) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    if (!Item.GetItemInstanceGuid().IsValid() || !Item.GetItemDefinition()) return false;
    const int64 Start = Writer.Tell();
    FObjectAndNameAsStringProxyArchive Ar(Writer, false);
    Ar.ArIsSaveGame = true;
    Item.Serialize(Ar);
    const int64 Size = Writer.Tell() - Start;
    return !Ar.IsError() && Size > 0 && Size <= Limits.MaxItemBytes;
}

bool FSerializedItemData::Stage(UObject *ItemOuter, const int32 SaveIndex,
                                TStrongObjectPtr<UMythicItemInstance> &OutItem) const {
    return StagePayload(ItemOuter, SaveIndex, ItemClass, ByteData, OutItem);
}

bool FSerializedItemData::StagePayload(UObject *ItemOuter, const int32 SaveIndex, const FSoftClassPath &ClassPath,
                                       TConstArrayView<uint8> Payload, TStrongObjectPtr<UMythicItemInstance> &OutItem) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    if (!ItemOuter || Payload.IsEmpty()
        || Payload.Num() > Limits.MaxItemBytes
        || !ClassPath.IsValid()) {
        UE_LOG(MythSaveLoad, Error, TEXT("  Slot[%d]: empty or oversized item payload rejected"), SaveIndex);
        return false;
    }

    UClass *ResolvedClass = ClassPath.ResolveClass();
    if (!ResolvedClass || !ResolvedClass->IsChildOf(UMythicItemInstance::StaticClass())
        || ResolvedClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
        || FSoftClassPath(ResolvedClass) != ClassPath) {
        UE_LOG(MythSaveLoad, Error, TEXT("  Slot[%d]: item class is not preloaded or allowed: %s"),
               SaveIndex, *ClassPath.ToString());
        return false;
    }

    UMythicItemInstance *NewItem = NewObject<UMythicItemInstance>(ItemOuter, ResolvedClass);
    if (!NewItem) return false;
    TStrongObjectPtr<UMythicItemInstance> StagedItem(NewItem);

    FMemoryReaderView MemReader(MakeMemoryView(Payload.GetData(), Payload.Num()), true);
    MemReader.ArMaxSerializeSize = Limits.MaxItemBytes;
    // Match the ordinary save writer: network archives omit FText fields.
    FObjectAndNameAsStringProxyArchive Ar(MemReader, false);
    Ar.ArIsSaveGame = true;
    Ar.ArMaxSerializeSize = Limits.MaxItemBytes;
    NewItem->Serialize(Ar);
    if (Ar.IsError() || !MemReader.AtEnd() || !NewItem->GetItemDefinition()
        || !NewItem->GetItemInstanceGuid().IsValid()) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("  Slot[%d]: invalid current item payload (archive=%d, consumed=%lld/%d, definition=%s, guid=%s)"),
               SaveIndex, Ar.IsError() ? 1 : 0, MemReader.Tell(), Payload.Num(),
               NewItem->GetItemDefinition() ? TEXT("valid") : TEXT("missing"),
               NewItem->GetItemInstanceGuid().IsValid() ? TEXT("valid") : TEXT("missing"));
        return false;
    }

    OutItem = MoveTemp(StagedItem);
    return true;
}

bool FSerializedInventoryData::Serialize(
    UMythicInventoryComponent *Component,
    FSerializedInventoryData &OutData,
    const FMythicInventoryRestoreContext &Context) {
    return Component && OutData.CaptureSlots(Component->GetAllSlots(), Context);
}

bool FSerializedInventoryData::WriteResident(TConstArrayView<FMythicInventorySlotEntry> Layout,
        const FMythicEntityId &Id, TArray<uint8> &Snapshot) {
    if (!Id.IsValid() || !CaptureSlots(Layout, FMythicInventoryRestoreContext::Resident(Id))) return false;
    return WriteSnapshot(Snapshot);
}

bool FSerializedInventoryData::WriteSnapshot(TArray<uint8> &Snapshot) {
    Snapshot.Reset();
    FMemoryWriter Writer(Snapshot, true);
    FObjectAndNameAsStringProxyArchive Ar(Writer, false);
    StaticStruct()->SerializeItem(Ar, this, nullptr);
    return !Ar.IsError() && !Snapshot.IsEmpty();
}

bool FSerializedInventoryData::CaptureSlots(TConstArrayView<FMythicInventorySlotEntry> SourceSlots,
        const FMythicInventoryRestoreContext &Context) {
    const auto &Limits = UMythicPersistenceSettings::Get();
    if (SourceSlots.Num() > Limits.MaxInventorySlots) {
        UE_LOG(MythSaveLoad, Error, TEXT("Inventory Serialize: %d slots exceeds limit %d"),
               SourceSlots.Num(), Limits.MaxInventorySlots);
        return false;
    }

    FMythicInventoryRestoreContext EffectiveContext = Context;
    if (!EffectiveContext.IsValid()) {
        if (Context.SaveGameGuid.IsValid() || !Context.StableContainerId.IsEmpty()) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("Inventory Serialize: incomplete explicit save identity metadata"));
            return false;
        }
        EffectiveContext.SaveGameGuid = FGuid::NewGuid();
        EffectiveContext.StableContainerId = TEXT("inventory/root");
    }
    if (EffectiveContext.StableContainerId.Len() > Limits.MaxStableContainerIdCharacters) {
        UE_LOG(MythSaveLoad, Error, TEXT("Inventory Serialize: stable container identity exceeds limit"));
        return false;
    }

    TArray<FSerializedSlotData> StagedSlots;
    TArray<FMythicAppearanceItemStamp> StagedAppearance;
    StagedSlots.Reserve(SourceSlots.Num());
    int64 TotalSerializedBytes = 0;
    for (int32 Index = 0; Index < SourceSlots.Num(); ++Index) {
        const FMythicInventorySlotEntry &SlotEntry = SourceSlots[Index];
        FSerializedSlotData SavedSlot;
        if (SlotEntry.SlotDefinition) {
            SavedSlot.SlotDefinition = FSoftObjectPath(SlotEntry.SlotDefinition);
        }
        SavedSlot.bHasItem = SlotEntry.SlottedItemInstance != nullptr;
        SavedSlot.bCanPlayerTake = SlotEntry.bCanPlayerTake;

        if (UMythicItemInstance *Item = SlotEntry.SlottedItemInstance) {
            if (!SavedSlot.ItemData.Capture(*Item)) {
                UE_LOG(MythSaveLoad, Error, TEXT("  Slot[%d]: invalid physical item or payload"), Index);
                return false;
            }
            TotalSerializedBytes += SavedSlot.ItemData.ByteData.Num();
            StagedAppearance.Add({Item->GetItemInstanceGuid(), Item->GetAppearanceData().Revision});
            if (TotalSerializedBytes > Limits.MaxInventoryBytes) {
                UE_LOG(MythSaveLoad, Error,
                       TEXT("Inventory Serialize: aggregate item payload exceeded %lld bytes"),
                       Limits.MaxInventoryBytes);
                return false;
            }
        }
        StagedSlots.Add(MoveTemp(SavedSlot));
    }

    SaveFormatVersion = CurrentInventorySaveFormatVersion;
    SaveGameGuid = EffectiveContext.SaveGameGuid;
    StableContainerId = EffectiveContext.StableContainerId;
    Slots = MoveTemp(StagedSlots);
    AppearanceStamps = MoveTemp(StagedAppearance);
    return true;
}

TArray<int32> FSerializedInventoryData::ComputeSlotRestoreMapping(
    const TArray<FSoftObjectPath> &SavedSlotDefs,
    const TArray<FSoftObjectPath> &TargetSlotDefs) {
    TArray<int32> SaveToTarget;
    SaveToTarget.Init(INDEX_NONE, SavedSlotDefs.Num());
    int32 Matches = 0;
    for (int32 Index = 0; Index < SavedSlotDefs.Num(); ++Index) {
        if (TargetSlotDefs.IsValidIndex(Index) && TargetSlotDefs[Index] == SavedSlotDefs[Index]) {
            SaveToTarget[Index] = Index;
            ++Matches;
        }
    }
    if (Matches == SavedSlotDefs.Num() || Matches == TargetSlotDefs.Num()) {
        return SaveToTarget;
    }

    // Changed profiles keep exact matches first. Chain remaining duplicates in ascending slot order.
    TMap<FSoftObjectPath, int32> Available;
    Available.Reserve(TargetSlotDefs.Num() - Matches);
    TArray<int32> Next;
    Next.SetNumUninitialized(TargetSlotDefs.Num());
    for (int32 Index = TargetSlotDefs.Num() - 1; Index >= 0; --Index) {
        if (SaveToTarget.IsValidIndex(Index) && SaveToTarget[Index] == Index) {
            continue;
        }
        int32 &Head = Available.FindOrAdd(TargetSlotDefs[Index], INDEX_NONE);
        Next[Index] = Head;
        Head = Index;
    }
    for (int32 Index = 0; Index < SavedSlotDefs.Num(); ++Index) {
        if (SaveToTarget[Index] == INDEX_NONE) {
            if (int32 *Head = Available.Find(SavedSlotDefs[Index]); Head && *Head != INDEX_NONE) {
                SaveToTarget[Index] = *Head;
                *Head = Next[*Head];
            }
        }
    }
    return SaveToTarget;
}

bool FSerializedInventoryData::StageItems(TConstArrayView<FMythicInventorySlotEntry> TargetSlots,
        UObject &Outer, TArray<FMythicInventoryRestoreSlot> &Staged) const {
    TArray<FSoftObjectPath> SavedDefs;
    SavedDefs.Reserve(Slots.Num());
    for (const auto &Slot : Slots) {
        SavedDefs.Add(Slot.SlotDefinition);
    }
    TArray<FSoftObjectPath> TargetDefs;
    TargetDefs.Reserve(TargetSlots.Num());
    for (const auto &Slot : TargetSlots) {
        TargetDefs.Add(FSoftObjectPath(Slot.SlotDefinition));
    }
    const auto Mapping = ComputeSlotRestoreMapping(SavedDefs, TargetDefs);
    Staged.Reset(Mapping.Num());
    for (int32 Index = 0; Index < Mapping.Num(); ++Index) {
        const auto &Saved = Slots[Index];
        if (Mapping[Index] == INDEX_NONE) {
            if (Saved.bHasItem) {
                UE_LOG(MythSaveLoad, Error, TEXT("Inventory restore has no destination for occupied slot %d"), Index);
                return false;
            }
            continue;
        }

        auto &Row = Staged.AddDefaulted_GetRef();
        Row.TargetIndex = Mapping[Index];
        Row.SavedIndex = Index;
        if (Saved.bHasItem && !Saved.ItemData.Stage(&Outer, Index, Row.Item)) {
            return false;
        }
    }
    return true;
}

bool FSerializedInventoryData::Deserialize(
    UMythicInventoryComponent *Component,
    const FSerializedInventoryData &InData,
    const FMythicInventoryRestoreContext &Context,
    UObject *ItemOuter) {
    if (!IsInGameThread() || !IsValid(Component) || !IsValid(Component->GetOwner()) || !Component->GetOwner()->HasAuthority()) {
        return false;
    }
    if (!ValidateInventoryEnvelope(InData)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("Inventory Deserialize: invalid current-format envelope or excessive payload"));
        return false;
    }
    if ((Context.SaveGameGuid.IsValid() || !Context.StableContainerId.IsEmpty())
        && (!Context.IsValid() || Context.SaveGameGuid != InData.SaveGameGuid
            || Context.StableContainerId != InData.StableContainerId)) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("Inventory Deserialize: explicit save identity does not match the payload"));
        return false;
    }

    if (Component->GetAllSlots().IsEmpty() && Component->InventoryProfile) {
        Component->InitializeSlots();
    }
    TArray<FMythicInventoryRestoreSlot> Staged;
    if (!InData.StageItems(Component->GetAllSlots(), ItemOuter ? *ItemOuter : *Component, Staged)) return false;
    // Until the single commit, no staged item or fragment belongs to a replicated subobject list.
    if (!Component->TryRestoreSlots(Staged)) {
        UE_LOG(MythSaveLoad, Error, TEXT("Inventory restore rejected the staged layout on %s"), *GetNameSafe(Component));
        return false;
    }
    return true;
}
