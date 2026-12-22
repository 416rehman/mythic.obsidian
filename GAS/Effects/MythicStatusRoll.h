#pragma once

#include "CoreMinimal.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "MassAbilities/Magnitudes.h"

class UAbilitySystemComponent;
class FMythicStatusApplierStats;
struct FMythicStrikeStats;
struct FGameplayAttribute;
class UMythicStatusEffectDefinition;
struct FGameplayEffectContextHandle;
enum class EMythicStatusControlOperation : uint8;

struct FMythicSkillStatus {
    TWeakObjectPtr<UMythicStatusEffectDefinition> Definition;
    float Duration = 0.f;
    TOptional<float> Buildup;

    const UMythicStatusEffectDefinition *Resolve(const MythicCombat::FHitRollKey &Key, float Share,
        TFunctionRef<float(const FGameplayAttribute &)> Source, TFunctionRef<float(const FGameplayAttribute &)> Target,
        TOptional<float> &Gain) const;
};

struct FMythicStatusAmounts {
    float Damage = 0.f;
    float Duration = 0.f;
    TOptional<float> Control;
    uint32 Branch = 0;
};

/** Share only between applications with the same captured source stats, target tags and duration override. */
struct FMythicStatusRoll {
    FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FGameplayEffectContextHandle &SourceContext,
                      float DurationOverride, int32 StackLimit)
        : FMythicStatusRoll(Definition, SourceContext, DurationOverride, StackLimit, 0, nullptr, nullptr) {}

    FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FMythicStrikeStats &Source,
                      float DurationOverride, int32 StackLimit, int32 Stacks);

    FMythicStatusAmounts Resolve(const MythicCombat::FHitRollKey &Key, uint32 ParentBranch, int32 Stacks,
                                 float PreviousDamage, float PreviousControl) const;

private:
    friend class UMythicStatusRegistry;
    FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FGameplayEffectContextHandle &SourceContext,
                      float DurationOverride, int32 StackLimit, int32 Stacks, const AActor *Instigator, const UAbilitySystemComponent *Source);

    FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FMythicStatusApplierStats &Applier,
                      float DurationOverride, int32 StackLimit, int32 Stacks);

    UE::MassAbilities::FRange Damage{};
    UE::MassAbilities::FRange Duration{};
    TOptional<UE::MassAbilities::FRange> Control;
    TOptional<float> FixedDuration;
    uint32 StatusHash;
    int32 Limit;
    EMythicStatusControlOperation Operation;
    float MaxReduction;
};
