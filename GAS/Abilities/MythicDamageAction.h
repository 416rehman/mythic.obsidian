#pragma once

#include "GAS/MythicEffectContext.h"
#include "GameplayTagContainer.h"
#include "GAS/Effects/MythicStatusRoll.h"

class UMythicCombatComponent;
class UAttackFragment;
class UItemFragment;
struct FMythicEventData;
struct FMassEntityManager;
struct FMythicEntityId;
struct FMythicEffectContext;
struct FMythicAbilityDamageResult;
struct FMythicMassContact;
struct FMythicStrikeTarget;
namespace MythicMassCombat { class FCombat; }

/** What one action brings to every target it strikes. */
struct FMythicMassDamageSource {
    /** The weapon, skill or rune behind the strike. Empty when the action deals no damage. */
    FGameplayTagContainer ActionTags;
    /** Action Tags together with the attacker's own. */
    FGameplayTagContainer Tags;
    FMythicSkillStatus SkillStatus;

    void Capture(const UMythicCombatComponent &Attacker, FGameplayTagContainer InActionTags);
    void Refresh(const UMythicCombatComponent &Attacker);
};

namespace MythicCombat {
struct FHitRollKey;
MYTHIC_API void DispatchCombatEvent(UMythicCombatComponent &Source, FMythicEventData &Event, const FMythicStrikeTarget *Target);
MYTHIC_API bool ApplyActorContact(UMythicCombatComponent &ASC, AActor &Target, const FMythicEffectContextHandle &Handle,
    FMythicMassDamageSource &Damage);
MYTHIC_API FHitRollKey ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
    const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const FHitRollKey &Reserved,
    UMythicCombatComponent &ASC, const FMythicEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
    FMythicAbilityDamageResult *Outcome = nullptr);
MYTHIC_API void ApplySkillStatus(const UObject &Action, AActor *Instigator, AActor *Target, FGameplayTag Status,
    float Chance, float Duration, const FMythicEffectContextHandle &Context);
MYTHIC_API void ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
    const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const FHitRollKey &Key,
    UMythicCombatComponent &ASC, const FMythicEffectContext &Context, FGameplayTag Status, float Duration);
}

/**
 * Exact typed identity for a destructible collision target.
 *
 * Component implementations own their FHitResult instance index; actor implementations own one actor-wide
 * identity. Unrelated sibling components are never inferred as the target.
 */
struct MYTHIC_API FMythicDestructibleTargetIdentity {
    const UObject *TargetObject = nullptr;
    int32 InstanceIndex = INDEX_NONE;
    bool bPerInstance = false;

    bool IsValid() const { return TargetObject != nullptr; }

    /** Resolves an exact hit component first, then an exact actor implementation, and otherwise fails closed. */
    static FMythicDestructibleTargetIdentity Resolve(const FHitResult &Hit);

    /** Resolves only an actor-level implementation for target data that carries no component geometry. */
    static FMythicDestructibleTargetIdentity ResolveActor(const AActor *Actor);
};

struct MYTHIC_API FMythicDamageAction {
    const UObject &Action;
    UMythicCombatComponent &System;
    const FGameplayTagContainer &ContextTags;
    const FGameplayTagContainer &AssetTags = FGameplayTagContainer::EmptyContainer;

    /** Strikes every contact in the order the attack met it. Returns false when it could not start. */
    bool Apply(const FMythicEffectContextHandle &Handle,
        TConstArrayView<FHitResult> Hits, TConstArrayView<FMythicMassContact> MassContacts) const;
    static bool ResolveHitEquipment(FMythicEffectContext &Context, UMythicCombatComponent &System,
        const FGameplayTagContainer &AssetTags);
    static bool TryWear(const UItemFragment *Fragment, int32 Amount);
    /** Strikes with the equipped weapon and wears it down once for the whole swing. */
    static bool SwingWeapon(const UObject &Action, UMythicCombatComponent &System, const UAttackFragment &Attack,
        TConstArrayView<FHitResult> Hits, TConstArrayView<FMythicMassContact> MassHits, bool &bWearPaid);
};
