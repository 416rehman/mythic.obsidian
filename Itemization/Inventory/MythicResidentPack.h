#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"

class UDurabilityFragment;
class UItemDefinition;
class UMythicItemInstance;
class UMythicLivingWorldSubsystem;
struct FMythicCarriedStack;
struct FMythicInventorySlotEntry;
struct FMythicResidentRecord;
struct FMythicSpentItem;

namespace MythicNpcSpawner {
struct FRoleCatalog;
}

/** The belongings of an NPC, read and changed in its saved record. No inventory component or actor exists for them. */
struct MYTHIC_API FMythicResidentPack {
    /** Rolls what somebody with this role starts out with. False for an unknown role. */
    static bool Roll(const MythicNpcSpawner::FRoleCatalog &Roles, uint32 Seed, FMythicResidentRecord &Record);

    /** The record that holds the belongings. A passer-by gets one, with the goods of their role, the first time that anybody asks. */
    static const FMythicResidentRecord *Prepare(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id);

    /** What the NPC carries and wears. Valid until its belongings change. Empty for somebody who is not in the world. */
    static TConstArrayView<FMythicCarriedStack> Read(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id);

    /** The same, and it stays valid when the belongings change. Null for somebody who carries nothing. */
    static TSharedPtr<const TArray<FMythicCarriedStack>> Hold(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id);

    /** False when the stack no longer holds that many. */
    static bool Remove(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack, int32 Count);

    /** Shows the live items that are not worn to Choose and uses up what it lists. False when Choose or the save refuses. */
    static bool Spend(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id,
        TFunctionRef<bool(TConstArrayView<UMythicItemInstance *> Pack, TArray<FMythicSpentItem> &Spent)> Choose);

    /** Takes points off the condition of an item. It breaks at zero. */
    static bool WearOut(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack, int32 Points);
    /** Gives points of condition back. */
    static bool Mend(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack, int32 Points);

    /** Takes part of a stack out of the pack as an item. Null when the stack no longer holds that many. */
    static UMythicItemInstance *Take(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack, int32 Count);

    /** True when the NPC wears a weapon, whatever its work is. */
    static bool IsArmed(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id);
    static bool IsWearing(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id);

    /**
     * Stores a copy of up to Count units, or of exactly Count or none with bWhole, and returns how many. The item itself stays
     * as it is. Better gear is put on when what it replaces still fits in the pack.
     */
    static int32 Add(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, UMythicItemInstance &Item, int32 Count, bool bWhole);

    /** True when at least one more unit fits. */
    static bool HasRoom(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const UItemDefinition &Definition);

    /** Coins gained by wearing one of these in place of what the NPC wears now. Zero for goods that it would not wear. */
    static int32 FindWornGain(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const UItemDefinition &Definition);
    /** True for a weapon that the NPC would put on. */
    static bool CanWield(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const UItemDefinition &Definition);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicResidentInventoryEdit;
#endif
    using FEdit = TFunctionRef<bool(TArray<FMythicInventorySlotEntry> &Slots)>;
    static const TArray<FMythicInventorySlotEntry> &GetSlots(UMythicLivingWorldSubsystem &Living);
    /** Saves the belongings only when Change returns true and the result fits the save limits. */
    static bool Edit(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, FEdit Change);
    static bool EditCondition(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicCarriedStack &Stack,
        TFunctionRef<void(UDurabilityFragment &)> Change);
};
