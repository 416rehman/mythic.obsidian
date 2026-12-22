
#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicTags_GAS.h"
#include "MythicTestEffects.generated.h"

/** A standing bonus for the comparison with GAS. */
UCLASS(NotBlueprintable, Hidden)
class UMythicTestPassiveEffect : public UGameplayEffect {
    GENERATED_BODY()

public:
    UMythicTestPassiveEffect() {
        DurationPolicy = EGameplayEffectDurationType::Infinite;

        FGameplayModifierInfo Mod;
        Mod.Attribute = UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute();
        Mod.ModifierOp = EGameplayModOp::Additive;
        FSetByCallerFloat SetByCaller;
        SetByCaller.DataTag = GAS_STATE_HEALTH_CRITICAL;
        Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(SetByCaller);
        Modifiers.Add(Mod);
    }
};

UCLASS(NotBlueprintable, Hidden)
class UMythicTestPassiveAbility : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicTestPassiveAbility();
#if WITH_DEV_AUTOMATION_TESTS
    virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, const FGameplayEventData *Event) override;
    virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, bool bReplicate, bool bCancelled) override;

private:
    FActiveGameplayEffectHandle Applied;
#endif
};

/** Only the GAS comparison grants a talent as an ability. */
UCLASS(NotBlueprintable, Hidden)
class UMythicTestTriggeredAbility : public UMythicGameplayAbility {
    GENERATED_BODY()

public:
    UMythicTestTriggeredAbility();
#if WITH_DEV_AUTOMATION_TESTS
    virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, const FGameplayEventData *Event) override;
    virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, bool bReplicate, bool bCancelled) override;

private:
    TMap<FGameplayTag, FDelegateHandle> Bound;
    TSharedPtr<struct FMythicTriggerState> State;
    void OnEvent(const FGameplayEventData *Payload, FGameplayTag Tag);
#endif
};
