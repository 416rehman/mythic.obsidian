#pragma once
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "MythicDamageContainer.generated.h"

class UMythicCombatComponent;
class UGameplayEffect;
class UItemFragment;
struct FGameplayEventData;
struct FMassEntityManager;
struct FMythicEntityId;
struct FMythicGameplayEffectContext;
struct FMythicAbilityDamageResult;
struct FMythicMassContact;
struct FMythicStrikeTarget;
namespace MythicMassCombat { class FCombat; }

struct FMythicMassDamageSource {
    const UGameplayEffect *Effect = nullptr;
    FGameplayTagContainer DynamicTags;
    FTagContainerAggregator Tags;
    FMythicSkillStatus SkillStatus;

    bool Capture(const UGameplayEffect *Application, const UMythicCombatComponent &Attacker, FGameplayTagContainer ActionTags);
    void Refresh(const UMythicCombatComponent &Attacker);
};

namespace MythicCombat {
struct FHitRollKey;
MYTHIC_API void DispatchCombatEvent(UMythicCombatComponent &Source, FGameplayEventData &Event, const FMythicStrikeTarget *Target);
MYTHIC_API bool ApplyActorContact(UMythicCombatComponent &ASC, AActor &Target, const FGameplayEffectContextHandle &Handle,
    FMythicMassDamageSource &Damage);
MYTHIC_API FHitRollKey ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
    const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const FHitRollKey &Reserved,
    UMythicCombatComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
    FMythicAbilityDamageResult *Outcome = nullptr);
MYTHIC_API void ApplySkillStatus(const UObject &Action, AActor *Instigator, AActor *Target, FGameplayTag Status,
    float Chance, float Duration, const FGameplayEffectContextHandle &Context);
MYTHIC_API void ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
    const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const FHitRollKey &Key,
    UMythicCombatComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration);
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

USTRUCT(BlueprintType, Blueprintable)
struct FMythicDamageContainer {
    GENERATED_BODY()

    FMythicDamageContainer() {}
    /**
     * Effect applied to the attacker to calculate the hit from live GAS attributes, such as writing TotalDamage.
     */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MythicDamageContainer,
              meta = (ToolTip = "Effect applied to the attacker to calculate the hit from live GAS attributes."))
    TSubclassOf<UGameplayEffect> DamageCalculationEffect;

    /**
     * Effect applied once to each resolved target to consume the calculated damage, such as subtracting TotalDamage
     * from Health.
     */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = MythicDamageContainer,
              meta = (ToolTip = "Effect applied once to each resolved target to consume the calculated damage."))
    TSubclassOf<UGameplayEffect> DamageApplicationEffect;
};

struct MYTHIC_API FMythicDamageAction {
    const UObject &Action;
    UMythicCombatComponent &System;
    const FGameplayTagContainer &ContextTags;
    const FGameplayTagContainer &AssetTags = FGameplayTagContainer::EmptyContainer;

    /** Strikes every contact in the order the attack met it. Returns false when it could not start. */
    bool Apply(const FMythicDamageContainer &Container, const FGameplayEffectContextHandle &Handle,
        TConstArrayView<FHitResult> Hits, TConstArrayView<FMythicMassContact> MassContacts) const;
    static bool ResolveHitEquipment(FMythicGameplayEffectContext &Context, UMythicCombatComponent &System,
        const FGameplayTagContainer &AssetTags);
    static bool TryWear(const UItemFragment *Fragment, int32 Amount);
};
