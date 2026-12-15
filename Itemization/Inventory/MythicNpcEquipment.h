#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicNpcEquipment.generated.h"

class UAttackFragment;
class UMythicInventoryComponent;
struct FMythicResidentRecord;
struct FMythicIdentityFragment;
struct FMythicAppearancePublicState;

USTRUCT()
struct FMythicNpcEquipment {
    GENERATED_BODY()

    bool Prepare(AActor &Owner, FMythicEntityId Id, const FMythicResidentRecord &Resident);
    const UAttackFragment *Weapon() const;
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
