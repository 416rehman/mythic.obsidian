#pragma once
#include "Abilities/GameplayAbilityTargetTypes.h"
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "MythicDamageContainer.generated.h"

class UAbilitySystemComponent;
class UGameplayEffect;
class UItemFragment;
struct FGameplayEventData;
struct FGameplayEffectAttributeCaptureSpecContainer;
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

    bool Capture(const UGameplayEffect *Application, const FGameplayEffectContextHandle &Context,
        FGameplayTagContainer ActionTags);
    void Refresh(const FGameplayEffectContextHandle &Context);
};

namespace MythicCombat {
struct FHitRollKey;
MYTHIC_API int32 DispatchCombatEvent(UAbilitySystemComponent &Source, FGameplayEventData &Event, const FMythicStrikeTarget *Target);
MYTHIC_API FHitRollKey ApplyMassContact(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
    const FMythicMassContact &Contact, const FMythicEntityId &Attacker, const FHitRollKey &Reserved,
    UAbilitySystemComponent &ASC, const FGameplayEffectContextHandle &Handle, FMythicMassDamageSource &Damage,
    const FGameplayEffectAttributeCaptureSpecContainer *Captures = nullptr, FMythicAbilityDamageResult *Outcome = nullptr);
MYTHIC_API void ApplySkillStatus(const UObject &Action, AActor *Instigator, AActor *Target, FGameplayTag Status,
    float Chance, float Duration, const FGameplayEffectContextHandle &Context);
MYTHIC_API void ApplyMassStatus(MythicMassCombat::FCombat &Combat, FMassEntityManager &Manager,
    const FMythicStrikeTarget &Target, const FMythicEntityId &Attacker, const FHitRollKey &Key,
    UAbilitySystemComponent &ASC, const FMythicGameplayEffectContext &Context, FGameplayTag Status, float Duration);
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


USTRUCT(BlueprintType, Blueprintable)
struct FMythicDamageContainerSpec {
    GENERATED_BODY()

    FMythicDamageContainerSpec() {}

    /** Effect context shared by the calculation and per-target application specs for this damage dispatch. */
    UPROPERTY(BlueprintReadOnly, Category = GameplayEffectContainer,
              meta = (ToolTip = "Effect context shared by every Gameplay Effect spec in this damage dispatch."))
    FGameplayEffectContextHandle EffectContextHandle;

    /** Canonical living-actor targets that receive the damage-application spec once each. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = GameplayEffectContainer,
              meta = (ToolTip = "Canonical living-actor targets that receive the damage-application spec once each."))
    FGameplayAbilityTargetDataHandle TargetsHandle;

    /** Exact actor or component-instance hit data routed to destructible-world handling. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = GameplayEffectContainer,
              meta = (ToolTip = "Exact destructible hits routed to world handling; component hits retain their component, instance Item, and geometry."))
    FGameplayAbilityTargetDataHandle DestructibleTargetsHandle;

    /** Source-side spec that calculates this hit from the attacker's captured GAS attributes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = GameplayEffectContainer,
              meta = (ToolTip = "Source-side spec that calculates this hit from the attacker's captured GAS attributes."))
    FGameplayEffectSpecHandle DamageCalculationEffectSpec;

    /** Per-target spec that consumes the calculated damage and emits target-side hit feedback. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = GameplayEffectContainer,
              meta = (ToolTip = "Per-target spec that consumes the calculated damage and emits target-side hit feedback."))
    FGameplayEffectSpecHandle DamageApplicationEffectSpec;

    /** Deferred pure source-intent effect used when native hit dispatch resolves intents without allocating a spec. */
    const UGameplayEffect *DeferredCalculationEffect = nullptr;
    int32 DeferredCalculationLevel = INDEX_NONE;
    const UGameplayEffect *MassApplication = nullptr;

    /**
     * Adds exact hit data and actor-only data without inferring destructible sibling components. Component-backed
     * destructibles must arrive as FHitResult entries so their component, instance Item, and geometry survive.
     */
    void AddTargets(const TArray<FHitResult> &HitResults, const TArray<AActor *> &TargetActors,
                    const UObject *Action = nullptr, const AActor *Attacker = nullptr);
};

struct MYTHIC_API FMythicDamageAction {
    enum class EDispatch : uint8 { Stored, Immediate, MassOnly };

    const UObject &Action;
    UAbilitySystemComponent &System;
    const FGameplayTagContainer &ContextTags;
    const FGameplayTagContainer &AssetTags = FGameplayTagContainer::EmptyContainer;

    FMythicDamageContainerSpec Prepare(const FMythicDamageContainer &Container, FGameplayEffectContextHandle Handle,
        int32 Level, EDispatch Dispatch) const;
    TArray<FActiveGameplayEffectHandle> Apply(const FMythicDamageContainerSpec &Spec, TConstArrayView<FMythicMassContact> MassContacts,
        TFunctionRef<bool(const FGameplayAbilityTargetData &)> CanApply = [](const auto &) { return true; }) const;
    static bool ResolveHitEquipment(FMythicGameplayEffectContext &Context, UAbilitySystemComponent &System,
        const FGameplayTagContainer &AssetTags);
    static bool TryWear(const UItemFragment *Fragment, int32 Amount);
};
