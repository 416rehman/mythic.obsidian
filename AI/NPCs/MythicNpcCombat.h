#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "World/Entity/MythicEntityId.h"

class UGameplayEffect;
class UMythicNpcAffixPool;
struct FMythicNPCData;
struct FMythicNpcAssignment;
struct FMythicTierScaling;

struct FMythicNpcCombatSpec {
    const FMythicNPCData &Data;
    FMythicEntityId Id;
    FGameplayTag Kind;
    FGameplayTag Tier;
    FGameplayTag Bestiary;
    bool bTrained;
    TConstArrayView<TSubclassOf<UGameplayEffect>> Effects;
    const UMythicNpcAffixPool *Affixes;
    float PartyHealth;
    float PartyDamage;
    const FMythicNpcAssignment* Job = nullptr;

    static FMythicTierScaling ResolveScaling(const UWorld& World, const FMythicEntityId& Id, int32 CombatLevel,
        FGameplayTag Tier, float PartyHealth, float PartyDamage, bool bTrained);
    FMythicTierScaling ScalingFor(const UWorld& World) const;
    TArray<FGameplayTag> SelectAffixes(const UWorld &World, const FVector &Location) const;
};
