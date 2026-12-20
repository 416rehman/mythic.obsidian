#pragma once

#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "World/Entity/MythicEntityId.h"

class UAttackFragment;
class UMythicPersistentNPCRegistry;
struct FMythicIdentityFragment;
struct FMythicInventorySlotEntry;
struct FMythicResidentRecord;
class FMythicCombatOutcomes;

/** The physical items stay in the saved inventory. Only rolls that can affect this resident enter combat. */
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
        TWeakObjectPtr<const UMythicGA_Triggered> Ability;
        TArray<FMythicTriggerRoll, TInlineAllocator<1>> Rolls;
        FMythicTriggerState State;
        bool bBroken = false;
    };

    TWeakObjectPtr<const UAttackFragment> Weapon;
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
    bool bSupported = true;
    bool bHasActions = false;

    ~FMythicResidentGear();
    static bool Acquire(UWorld &World, UMythicPersistentNPCRegistry &Registry, FMassEntityHandle Entity,
        const FMythicIdentityFragment &Identity, TSharedPtr<FMythicResidentGear> &Out);
    bool Flush(UObject &Outer, const FMythicEntityId &Id, TArray<uint8> &Snapshot);
    bool Wear(bool bWeapon, int32 Amount);

private:
    bool ReadItem(UMythicItemInstance &Item, const FMythicInventorySlotEntry &Slot, int32 SavedIndex,
        const UMythicItemizationDataRegistrySubsystem &Definitions);
};
