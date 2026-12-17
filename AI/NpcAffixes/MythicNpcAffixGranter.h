#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Abilities/GameplayAbilityTypes.h"
#include "ActiveGameplayEffectHandle.h"
#include "Containers/ArrayView.h"

class UAbilitySystemComponent;
class UMythicNpcAffixPool;

struct MYTHIC_API FMythicNpcAffixGrantHandles {
    TArray<FGameplayAbilitySpecHandle> AbilityHandles;
    TArray<FActiveGameplayEffectHandle> EffectHandles;

    bool IsEmpty() const { return AbilityHandles.Num() == 0 && EffectHandles.Num() == 0; }
    void Reset() { AbilityHandles.Reset(); EffectHandles.Reset(); }
};

struct MYTHIC_API FMythicNpcAffixGranter {
    static FMythicNpcAffixGrantHandles Grant(UAbilitySystemComponent *NpcASC,
                                                         TConstArrayView<FGameplayTag> AffixTags,
                                                         const UMythicNpcAffixPool *PoolAsset = nullptr);

    static void Remove(UAbilitySystemComponent *NpcASC, FMythicNpcAffixGrantHandles &Handles);
};
