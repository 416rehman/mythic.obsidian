#include "MythicAbilityCost_Health.h"
#include "MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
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

double FMythicAbilityPayment::SecondsUntilHealthChanges(const FGameplayAbilityActorInfo &Info) const {
    if (HealthFraction.Total() <= 0.f || HealthFraction.Total() >= 1.f) return 0.;
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Info.AvatarActor.Get());
    if (!Life) return 0.;
    const float Maximum = Life->GetMaxHealth();
    const float Cost = Maximum * HealthFraction.Total();
    return Life->GetHealthSample().SecondsUntilAffordabilityChanges(UMythicClockSubsystem::Now(*Life->GetWorld()), std::nextafter(Cost, Maximum));
}
