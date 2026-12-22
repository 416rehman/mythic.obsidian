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
    /** Packaged-runtime shape validation is also called by editor validation and authority item grants. */
    MYTHIC_API bool ValidateDefinition(const UItemDefinition* Definition,FText* Error=nullptr);
    MYTHIC_API bool MatchesDefinition(const UItemFragment* Fragment);
    MYTHIC_API bool IsEquippedSource(const UItemFragment* Fragment,const FGameplayAbilityActorInfo* Info);
}
