#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

class UMythicLifeComponent;
class UMythicAbilitySystemComponent;
class UAbilitySystemComponent;
class UGameplayEffect;
struct FGameplayEffectContextHandle;
struct FGameplayEffectSpec;

/** Reads the final roll and the authored timing once at admission. */
struct FMythicVitalEffect {
    static TOptional<FMythicVitalEffect> Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> ReadAmount);
    static TOptional<bool> TryApplySkill(UAbilitySystemComponent &Target, const FGameplayEffectSpec &Spec);

    float Food() const { return bHeal || IsTimed() ? 0.f : Amount; }
    bool IsTimed() const { return !Period.IsZero(); }

    // Unset means a query or an observer needs Unreal's full effect lifecycle. False is a final rejection.
    TOptional<bool> TryApply(UAbilitySystemComponent &Target, const FGameplayEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags, const FGameplayEffectSpec *QuerySpec = nullptr) const;

private:
    friend class FMythicVitalSchedule;
    FMythicVitalEffect() = default;
    bool Deliver(UMythicAbilitySystemComponent *System, UMythicLifeComponent *Life,
        FGameplayEffectContextHandle Context, const FGameplayTagContainer &SourceTags) const;

    FTimespan Duration = FTimespan::Zero();
    FTimespan Period = FTimespan::Zero();

    const UGameplayEffect *Definition = nullptr;
    float Level = 0.f;
    float Amount = 0.f;
    bool bHeal = false;
};
