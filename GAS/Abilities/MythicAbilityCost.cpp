#include "MythicAbilityCost.h"
#include "MythicGA_AbilityWindow.h"

#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicAbilityCost)

bool FMythicAbilityPayment::Collect(TConstArrayView<TObjectPtr<UMythicAbilityCost>> Costs, FGameplayTagContainer *Failure) {
    for (const auto &Part : Costs) {
        if (!Part) continue;
        if (!Part->AddTo(*this)) {
            if (Failure) Failure->AddTag(NOTIFY_ABILITY_ACTIVATION_FAILED_COST);
            return false;
        }
    }
    return true;
}

bool FMythicAbilityPayment::AddItem(const UItemDefinition *Definition, const UMythicItemInstance *Stack, float Quantity, FGameplayTag Failure) {
    if (!IsValid(Definition) || !FMath::IsFinite(Quantity) || Quantity < 0.f || double(Quantity) > MAX_int32) return false;
    const int32 Count = static_cast<int32>(Quantity);
    if (Quantity != static_cast<float>(Count)) return false;
    if (Count) Items.Add({Definition, Count, Stack, Failure});
    return true;
}

bool FMythicAbilityPayment::CanPay(FGameplayTagContainer *Failure, EMythicSkillRefusal *Reason) const {
    return Resolve(nullptr, Failure, Reason);
}

bool FMythicAbilityPayment::Pay(float &StaminaPaid, EMythicSkillRefusal *Reason) const {
    return Resolve(&StaminaPaid, nullptr, Reason);
}

bool FMythicAbilityPayment::Resolve(float *Receipt, FGameplayTagContainer *Failure, EMythicSkillRefusal *Reason) const {
    using EFailure = EMythicSkillRefusal;
    if (Reason) *Reason = EFailure::None;
    const auto Reject = [Failure, Reason](EFailure Why, FGameplayTag Detail = {}) {
        if (Reason) *Reason = Why;
        if (Failure) Failure->AddTag(Detail.IsValid() ? Detail : NOTIFY_ABILITY_ACTIVATION_FAILED_COST.GetTag());
        return false;
    };
    const bool bCommit = Receipt != nullptr;
    const float Cost = Stamina.Total();
    const float Fraction = HealthFraction.Total();
    const UObject *Payer = Fraction > 0.f && Ability && Ability->IsA<UMythicGA_AbilityWindow>() ? Source : Ability;
    if (bCommit && Items.IsEmpty()) {
        if (Fraction == 0.f) return Cost == 0.f || (Life && Life->PayStamina(Cost, *Receipt)) || Reject(EFailure::Stamina, StaminaFailure);
        if (Cost == 0.f) return (Life && Life->TrySpendHealth(Fraction, Payer, true)) || Reject(EFailure::Health);
    }
    if (Cost > 0.f && (!Life || !Life->CanSpendStamina(Cost))) return Reject(EFailure::Stamina, StaminaFailure);
    if (Fraction > 0.f && (!Life || !Life->TrySpendHealth(Fraction, Payer, false))) return Reject(EFailure::Health);
    if (!Items.IsEmpty()) {
        int32 Failed = 0;
        if (!Owner || !UMythicInventoryComponent::TrySpendItems(*Owner, Items, bCommit, &Failed)) return Reject(EFailure::MissingItem, Items[Failed].FailureTag);
    }
    if (!bCommit) return true;
    if (Cost > 0.f && !Life->PayStamina(Cost, *Receipt)) return Reject(EFailure::Stamina, StaminaFailure);
    return Fraction == 0.f || Life->TrySpendHealth(Fraction, Payer, true) || Reject(EFailure::Health);
}

double FMythicAbilityPayment::SecondsUntilChange() const {
    const double Energy = Life && Stamina.Total() > 0.f ? Life->SecondsUntilStaminaCostChanges(Stamina.Total()) : 0.;
    const double Health = SecondsUntilHealthChanges();
    if (Health <= 0.) return Energy;
    return Energy > 0. ? FMath::Min(Energy, Health) : Health;
}
