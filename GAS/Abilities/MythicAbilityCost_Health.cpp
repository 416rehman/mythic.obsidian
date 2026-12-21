#include "MythicAbilityCost_Health.h"
#include "MassAbilityAction.h"
#include "MythicGA_AbilityWindow.h"
#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include <cmath>

UMythicAbilityCost_Health::UMythicAbilityCost_Health()
    : MaxHealthFraction(GetDefault<UMythicCombatSettings>()->DefaultHealthCostFraction) {}

bool UMythicAbilityCost_Health::AddTo(FMythicAbilityPayment &Price, const UMythicGameplayAbility *Ability, int32) const {
    const auto *Window = Cast<UMythicGA_AbilityWindow>(Ability);
    const float Fraction = Window && FractionParameter.IsValid() ? Window->GetAbilityNumber(FractionParameter, MaxHealthFraction)
                                                                 : MaxHealthFraction;
    return Fraction <= 1.f && Price.HealthFraction.Add(Fraction);
}

bool UMythicAbilityCost_Health::CanSpend(float Health, float Cost) {
    return FMassAbilityCost::TrySpend(Cost, Health, true);
}

double FMythicAbilityPayment::SecondsUntilHealthChanges(const FGameplayAbilityActorInfo &Info) const {
    if (HealthFraction.Total() <= 0.f || HealthFraction.Total() >= 1.f) return 0.;
    const auto *ASC = Info.AbilitySystemComponent.Get();
    const auto *Life = ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    if (!Life) return 0.;
    const float Maximum = Life->GetMaxHealth();
    const float Cost = Maximum * HealthFraction.Total();
    return Life->GetHealthSample().SecondsUntilAffordabilityChanges(UMythicClockSubsystem::Now(*ASC->GetWorld()), std::nextafter(Cost, Maximum));
}

bool FMythicAbilityPayment::PrepareHealth(const FGameplayAbilityActorInfo &Info, const UMythicGameplayAbility *Ability,
                                         FGameplayEffectSpecHandle *Payment) const {
    if (HealthFraction.Total() == 0.f) return true;
    auto *ASC = Info.AbilitySystemComponent.Get();
    const auto *Life = ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    UClass *Effect = GetDefault<UMythicCombatSettings>()->HealthPaymentEffect();
    if (!Life || !Effect) return false;
    const float Cost = Life->GetMaxHealth() * HealthFraction.Total();
    if (Cost <= 0.f || !UMythicAbilityCost_Health::CanSpend(Life->GetHealth(), Cost)) return false;
    if (!Payment) return true;
    auto Handle = ASC->MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return false;
    Context->DamageOrigin = GAS_HIT_SELF;
    if (Ability) Handle.SetAbility(Ability);
    *Payment = ASC->MakeOutgoingSpec(Effect, 1.f, Handle);
    if (!Payment->IsValid()) return false;
    Payment->Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Cost);
    return true;
}
