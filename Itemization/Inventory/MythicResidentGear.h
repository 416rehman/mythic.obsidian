#pragma once

#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "World/Entity/MythicEntityId.h"

class UAttackFragment;
class UWeaponBlockFragment;
class UTalentDefinition;
class UMythicPersistentNPCRegistry;
struct FMythicIdentityFragment;
struct FMythicInventorySlotEntry;
struct FMythicResidentRecord;
struct FMythicItemRoll;
class FMythicCombatOutcomes;

/** The resident keeps the physical item. Combat holds only its equipped contributions and unsaved changes. */
struct FMythicResidentGear {
    struct FDurability {
        FGuid Item;
        int32 Slot;
        int32 Saved;
        int32 Remaining;
        bool bWeapon;
    };

    struct FSeed {
        int32 Slot;
        float Value;
    };

    struct FTalent {
        FGuid Item;
        int32 Slot;
        int32 Index;
        TWeakObjectPtr<const UTalentDefinition> Definition;
        FMythicTriggerState State;
        bool bBroken = false;
    };

    TWeakObjectPtr<const UAttackFragment> Weapon;
    TWeakObjectPtr<const UWeaponBlockFragment> Defense;
    FGuid WeaponId;
    FGameplayTagContainer WeaponTags;
    FMythicActionAffixSnapshot Stats;
    TArray<FTalent> Talents;
    FGameplayTag Kind;
    FGameplayTag Job;
    TArray<FSeed> Equipped;
    TArray<FDurability> Durability;
    TMap<FGuid, FGuid> ImpactSlots;
    TWeakPtr<FMythicCombatOutcomes> Outcomes;
    FMythicWornOutcomes Binding;
    FMythicEntityId Owner;
    uint64 Revision = 0;
    bool bHasActions = false;

    ~FMythicResidentGear();
    static bool Acquire(UWorld &World, UMythicPersistentNPCRegistry &Registry, FMassEntityHandle Entity,
        const FMythicIdentityFragment &Identity, TSharedPtr<FMythicResidentGear> &Out);
    bool Commit(UObject &Outer, const FMythicEntityId &Id, FMythicResidentRecord &Record);
    bool Wear(bool bWeapon, int32 Amount);

private:
    bool ReadItem(const FMythicInventorySlotEntry &Slot, int32 SavedIndex,
        const UMythicItemizationDataRegistrySubsystem &Definitions, const FMythicItemRoll *Issued = nullptr);
    bool Flush(UObject &Outer, const FMythicEntityId &Id, TArray<uint8> &Snapshot);
};
