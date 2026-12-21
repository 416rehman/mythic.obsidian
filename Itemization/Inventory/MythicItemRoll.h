#pragma once

#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/MythicItemFactoryTypes.h"
#include "Itemization/Sockets/MythicSocketTypes.h"

class UMythicItemizationDataRegistrySubsystem;
struct FCompiledAffixProfile;

/** The factory assigns an identity and rolls the item before anyone needs an inventory object. */
struct FMythicItemRoll {
    TWeakObjectPtr<UItemDefinition> Definition;
    FGuid Id;
    int32 Level = 0;
    int32 Quantity = 0;
    int32 Durability = 0;
    double FreshSince = 0.;
    FGameplayTagContainer Tags;
    TArray<FRolledAffix> Affixes;
    TArray<FRolledAffix> Grants;
    TArray<FMythicReplicatedSocketItem> Sockets;
    TArray<FTalentSpec> Talents;

private:
    friend class UMythicItemFactorySubsystem;
    FMythicItemInitializeResult Generate(const FMythicCreateItemRequest &Request, const FCompiledAffixProfile *Profile,
        const UMythicItemizationDataRegistrySubsystem *Registry);
};

struct FMythicIssuedItem {
    FMythicItemRoll Roll;
    int32 Slot = INDEX_NONE;
    bool bCanPlayerTake = false;
};
