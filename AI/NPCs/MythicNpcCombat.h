#pragma once

#include "CoreMinimal.h"
#include "AttributeSet.h"
#include "AI/MonsterAffixes/MonsterAffixGranter.h"
#include "World/Entity/MythicEntityId.h"

class UAttackFragment;
class UGameplayEffect;
class UMythicGameplayAbility;
class UMythicLifeComponent;
class UMythicAttributeSet_Life;
struct FMythicNPCData;
struct FMythicNpcAssignment;
struct FMythicTierScaling;

struct FMythicNpcCombatSpec {
    const FMythicNPCData &Data;
    FMythicEntityId Id;
    FGameplayTag Kind;
    FGameplayTag BodyTag;
    FGameplayTag Tier;
    FGameplayTag Bestiary;
    TSubclassOf<UMythicGameplayAbility> Attack;
    TConstArrayView<TSubclassOf<UGameplayEffect>> Effects;
    const UMonsterAffixPool *Affixes;
    float PartyHealth;
    float PartyDamage;
    const FMythicNpcAssignment* Job = nullptr;

    TArray<FGameplayTag> SelectAffixes(const AActor &Avatar) const;
};

struct FMythicNpcCombat {
    static FMythicTierScaling ResolveScaling(const UWorld& World, const FMythicEntityId& Id, int32 CombatLevel,
        FGameplayTag Tier, float PartyHealth, float PartyDamage, bool bTrained);
    static UClass *AttackClass(const UObject *Source);
    static const UAttackFragment *AttackWeapon(const UObject *Source, const UClass *Ability);

    bool IsPrimed() const { return !Bases.IsEmpty(); }
    void Prime(UAbilitySystemComponent &ASC, float Reward);
    bool PrepareAttack(UAbilitySystemComponent &ASC, TSubclassOf<UMythicGameplayAbility> Skill);
    bool Initialize(UAbilitySystemComponent &ASC, UMythicLifeComponent &Life,
                    UMythicAttributeSet_Life &Vitals, const FMythicNpcCombatSpec &Spec);
    void Refresh(UAbilitySystemComponent &ASC, UMythicLifeComponent &Life, const FMythicNpcCombatSpec &Spec);
    void Reset(UAbilitySystemComponent &ASC, TSubclassOf<UMythicGameplayAbility> Skill);

    FGameplayAbilitySpecHandle Attack;
    bool bReady = false;

private:
    void ResetGrants(UAbilitySystemComponent &ASC, TSubclassOf<UMythicGameplayAbility> Skill);
    TArray<TPair<FGameplayAttribute, float>> Bases;
    FActiveGameplayEffectHandle Scaling;
    FMonsterAffixGrantHandles Grants;
    float BaseXP = 0.f;
};
