#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicNpcEquipment.generated.h"

class UAttackFragment;
class UMythicInventoryComponent;
class UMythicItemFactorySubsystem;
struct FMythicInventorySlotEntry;
struct FMythicInventoryRestoreSlot;
struct FMythicResidentPossession;
struct FMythicResidentRecord;
struct FMythicIdentityFragment;
struct FMythicAppearancePublicState;
struct FMythicItemRoll;

USTRUCT()
struct FMythicNpcEquipment {
    GENERATED_BODY()

    static bool Issue(UMythicItemFactorySubsystem &Factory, const FMythicEntityId &Id,
        TArrayView<FMythicResidentPossession> Possessions, TConstArrayView<FMythicInventorySlotEntry> Slots,
        TArray<const FMythicItemRoll *> &Equipped);
    static bool Stage(UMythicItemFactorySubsystem &Factory, UObject &ItemOuter, const FMythicEntityId &Id,
        TConstArrayView<FMythicResidentPossession> Possessions, TArrayView<FMythicInventorySlotEntry> Slots,
        TArray<FMythicInventoryRestoreSlot> &Staged);
    bool Prepare(AActor &Owner, FMythicEntityId Id, const FMythicResidentRecord &Resident);
    const UAttackFragment *Weapon() const;
    static bool BuildOutfit(const FMythicIdentityFragment &Identity, bool bUniformed,
        TConstArrayView<FMythicInventorySlotEntry> Slots, FMythicAppearancePublicState &State,
        TConstArrayView<const FMythicItemRoll *> Issued = {});
    bool ResolveOutfit(const FMythicIdentityFragment &Identity, bool bUniformed, FMythicAppearancePublicState &State) const;
    bool Archive() const;
    bool Release(bool bArchive);
    TConstArrayView<UMythicInventoryComponent *> View() const {
        return {&ObjectPtrDecay(Component), Component ? 1 : 0};
    }

    UPROPERTY(Transient)
    TObjectPtr<UMythicInventoryComponent> Component;
    FMythicEntityId Subject;
};
