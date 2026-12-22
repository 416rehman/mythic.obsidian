// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Interface.h"
#include "AbilitySystemComponent.h"
#include "Inventory/MythicInventoryComponent.h"
#include "Inventory/MythicItemInstance.h"
#include "InventoryProviderInterface.generated.h"

#define UE_API GAMEPLAYABILITIES_API


UINTERFACE(MinimalAPI, Blueprintable)
class UInventoryProviderInterface : public UInterface {
    GENERATED_UINTERFACE_BODY()
};

class IInventoryProviderInterface {
    GENERATED_IINTERFACE_BODY()
    /** Borrowed until the provider's next layout change. Read-only iteration never copies a component list. */
    virtual TConstArrayView<UMythicInventoryComponent *> GetInventoryView() const = 0;

    /** Hold the original membership across synchronous inventory callbacks. Larger layouts spill normally. */
    auto GetInventorySnapshot() const {
        const auto View = GetInventoryView();
        return TArray<UMythicInventoryComponent *, TInlineAllocator<2>>(View.GetData(), View.Num());
    }

    /** The inventory that supplies this combatant's worn effects. Storage providers have none. */
    virtual UMythicInventoryComponent *GetEquipmentInventory() const { return nullptr; }

    static UMythicInventoryComponent *FindEquipment(const UObject *Owner) {
        const auto *Provider = Cast<IInventoryProviderInterface>(Owner);
        return Provider ? Provider->GetEquipmentInventory() : nullptr;
    }

    virtual UAbilitySystemComponent *GetSchematicsASC() const = 0;

    virtual UMythicInventoryComponent *GetInventoryForItemType(const FGameplayTag &ItemType) const;

    virtual UMythicInventoryComponent *GetInventoryForItemDefinition(const UItemDefinition *ItemDefinition) const;

    virtual UMythicInventoryComponent *GetInventoryForItemInstance(const UMythicItemInstance *ItemInstance) const;

    virtual UMythicInventoryComponent *GetInventoryForWorldItem(const AMythicWorldItem *WorldItem) const;
};

#undef UE_API
