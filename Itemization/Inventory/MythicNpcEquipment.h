#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"

class UMythicItemFactorySubsystem;
struct FMythicInventorySlotEntry;
struct FMythicInventoryRestoreSlot;
struct FMythicResidentPossession;
struct FMythicIdentityFragment;
struct FMythicAppearancePublicState;
struct FMythicItemRoll;

struct FMythicNpcEquipment {
    static bool Issue(UMythicItemFactorySubsystem &Factory, const FMythicEntityId &Id,
        TArrayView<FMythicResidentPossession> Possessions, TConstArrayView<FMythicInventorySlotEntry> Slots,
        TArray<const FMythicItemRoll *> &Equipped);
    static bool Stage(UMythicItemFactorySubsystem &Factory, UObject &ItemOuter, const FMythicEntityId &Id,
        TConstArrayView<FMythicResidentPossession> Possessions, TArrayView<FMythicInventorySlotEntry> Slots,
        TArray<FMythicInventoryRestoreSlot> &Staged);
    static bool BuildOutfit(const FMythicIdentityFragment &Identity, bool bUniformed,
        TConstArrayView<FMythicInventorySlotEntry> Slots, FMythicAppearancePublicState &State,
        TConstArrayView<const FMythicItemRoll *> Issued = {});
};
