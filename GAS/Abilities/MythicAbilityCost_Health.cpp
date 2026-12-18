#include "MythicAbilityCost_Health.h"
#include "MythicGA_AbilityWindow.h"
#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include <cmath>

UMythicAbilityCost_Health::UMythicAbilityCost_Health()
    : MaxHealthFraction(GetDefault<UMythicCombatSettings>()->DefaultHealthCostFraction) {}

float UMythicAbilityCost_Health::ResolveFraction(const UMythicGameplayAbility *Ability) const {
    const auto *Window = Cast<UMythicGA_AbilityWindow>(Ability);
    const float Fraction = Window && FractionParameter.IsValid() ? Window->GetAbilityNumber(FractionParameter, MaxHealthFraction)
                                                                 : MaxHealthFraction;
    const float Limit = GetDefault<UMythicCombatSettings>()->MaxHealthCostFraction;
    if (!FMath::IsFinite(Fraction) || Fraction < 0.f || !FMath::IsWithinInclusive(Limit, 0.f, 1.f)) return 1.f;
    return FMath::Min(Fraction, Limit);
}

bool UMythicAbilityCost_Health::CanSpend(float Health, float Cost) {
    return FMath::IsFinite(Health) && FMath::IsFinite(Cost) && Cost >= 0.f && Health > Cost;
}

bool UMythicAbilityCost_Health::CheckCost(const UMythicGameplayAbility *Ability, FGameplayAbilitySpecHandle,
                                         const FGameplayAbilityActorInfo *Info, FGameplayTagContainer *Tags) const {
    const auto *ASC = Info ? Info->AbilitySystemComponent.Get() : nullptr;
    const auto *Life = ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    const float Cost = Life ? Life->GetMaxHealth() * ResolveFraction(Ability) : 0.f;
    const bool bCanPay = Life && CanSpend(Life->GetHealth(), Cost)
        && (Cost == 0.f || GetDefault<UMythicCombatSettings>()->HealthPaymentEffect());
    if (!bCanPay && Tags) Tags->AddTag(NOTIFY_ABILITY_ACTIVATION_FAILED_COST);
    return bCanPay;
}

double UMythicAbilityCost_Health::SecondsUntilCostChanges(const UMythicGameplayAbility *Ability, FGameplayAbilitySpecHandle,
                                                          const FGameplayAbilityActorInfo *ActorInfo) const {
    const auto *ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
    const auto *Life = ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    if (!Life) return 0.;
    const float Maximum = Life->GetMaxHealth();
    const float Cost = Maximum * ResolveFraction(Ability);
    if (Cost >= Maximum) return 0.;
    // A health cost must leave the user alive.
    return Life->GetVitalRate().SecondsUntilAffordabilityChanges(Life->GetHealth(), Maximum, std::nextafter(Cost, Maximum));
}

void UMythicAbilityCost_Health::ApplyCost(const UMythicGameplayAbility *Ability, FGameplayAbilitySpecHandle,
                                         const FGameplayAbilityActorInfo *Info, FGameplayAbilityActivationInfo) {
    auto *ASC = Info && Info->IsNetAuthority() ? Info->AbilitySystemComponent.Get() : nullptr;
    const auto *Life = ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr;
    if (!Life) return;
    const float Cost = Life->GetMaxHealth() * ResolveFraction(Ability);
    if (Cost == 0.f || !CanSpend(Life->GetHealth(), Cost)) return;
    UClass *Effect = GetDefault<UMythicCombatSettings>()->HealthPaymentEffect();
    if (!Effect) return;
    auto Handle = ASC->MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    if (!Context) return;
    Context->DamageOrigin = GAS_HIT_SELF;
    if (Ability) Handle.SetAbility(Ability);
    const auto Spec = ASC->MakeOutgoingSpec(Effect, 1.f, Handle);
    if (!Spec.IsValid()) return;
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Cost);
    ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
}
