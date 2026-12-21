#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

class UAbilitySystemComponent;
class UGameplayEffect;
struct FGameplayEffectContextHandle;
struct FGameplayEffectSpec;

/** Holds the authored definition only until the synchronous application finishes. */
struct FMythicVitalEffect {
    static TOptional<FMythicVitalEffect> Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> ReadAmount);
    static TOptional<bool> TryApplySkill(UAbilitySystemComponent &Target, const FGameplayEffectSpec &Spec);

    float Food() const { return bHeal ? 0.f : Amount; }

    // Unset means a query or an observer needs Unreal's full effect lifecycle. False is a final rejection.
    TOptional<bool> TryApply(UAbilitySystemComponent &Target, const FGameplayEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags) const;

private:
    FMythicVitalEffect() = default;

    const UGameplayEffect *Definition = nullptr;
    float Level = 0.f;
    float Amount = 0.f;
    bool bHeal = false;
};
