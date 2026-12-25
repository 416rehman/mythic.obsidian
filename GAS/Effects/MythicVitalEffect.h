#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

class UMythicLifeComponent;
class UMythicCombatComponent;
class UGameplayEffect;
struct FGameplayEffectContextHandle;
struct FGameplayEffectSpec;

/** Reads the final roll and the authored timing once at admission. */
struct FMythicVitalEffect {
    static TOptional<FMythicVitalEffect> Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> Supplied);
    /** Heals or feeds by an amount a skill or rune worked out. False when the effect does neither, or the target cannot take it. */
    static bool Give(UMythicCombatComponent &Target, const UGameplayEffect &Effect, float Level, float Amount,
        const FGameplayEffectContextHandle &Context, const FGameplayTagContainer &SourceTags);

    float Food() const { return bHeal || IsTimed() ? 0.f : Amount; }
    bool IsTimed() const { return !Period.IsZero(); }
    /** True when it heals and false when it feeds. */
    bool Heals() const { return bHeal; }
    /** Everything it gives until it ends. */
    float Total() const { return IsTimed() ? Amount * static_cast<float>(Duration.GetTicks() / Period.GetTicks()) : Amount; }

    /** Over time, only a character on Mass can take it, and only from themselves. */
    bool TryApply(UMythicCombatComponent &Target, const FGameplayEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags) const;

private:
    friend class FMythicVitalSchedule;
    FMythicVitalEffect() = default;
    bool Deliver(UMythicCombatComponent *System, UMythicLifeComponent *Life,
        FGameplayEffectContextHandle Context, const FGameplayTagContainer &SourceTags) const;

    FTimespan Duration = FTimespan::Zero();
    FTimespan Period = FTimespan::Zero();

    const UGameplayEffect *Definition = nullptr;
    float Level = 0.f;
    float Amount = 0.f;
    bool bHeal = false;
};
