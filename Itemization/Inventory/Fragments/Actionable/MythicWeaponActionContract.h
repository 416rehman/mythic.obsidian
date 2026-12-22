#pragma once
#include "CoreMinimal.h"
class UAttackFragment;
class UItemDefinition;
class UMythicInventoryComponent;
class UMythicItemInstance;
class UMythicHarvestToolTypeDefinition;
class UItemFragment;
struct FGameplayAbilityActorInfo;
enum class EMythicAttackSourceDomain : uint8 { Invalid, Weapon, HarvestTool };

namespace MythicWeaponAction {
    MYTHIC_API EMythicAttackSourceDomain ResolveAttackSourceDomain(const UMythicItemInstance &Item);
    MYTHIC_API EMythicAttackSourceDomain ResolveAttackSourceDomain(const UAttackFragment *Attack);
    MYTHIC_API const UMythicHarvestToolTypeDefinition *ResolveHarvestToolFamily(const UAttackFragment *Attack);
    MYTHIC_API const UAttackFragment *EquippedAttack(const UMythicInventoryComponent *Inventory, bool bSecondary,
        FGuid Tool = {}, const UAttackFragment **OutDefinition = nullptr);
    MYTHIC_API const UItemFragment *EquippedSecondary(const UMythicInventoryComponent *Inventory, FGuid &Item);
    /** The editor and the server enforce the same primary and secondary roles. */
    MYTHIC_API bool ValidateDefinition(const UItemDefinition* Definition,FText* Error=nullptr);
    MYTHIC_API bool MatchesDefinition(const UItemFragment* Fragment);
    MYTHIC_API bool IsEquippedSource(const UItemFragment* Fragment,const FGameplayAbilityActorInfo* Info);
}
