#include "MythicAbilityCost.h"
#include "MythicGA_AbilityWindow.h"

#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicAbilityCost)

bool FMythicAbilityPayment::Collect(TConstArrayView<TObjectPtr<UMythicAbilityCost>> Costs, bool bIncludeHitCosts,
                                    FGameplayTagContainer *Failure) {
    for (const auto &Part : Costs) {
        if (!Part || (!bIncludeHitCosts && Part->ShouldOnlyApplyCostOnHit())) continue;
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

bool FMythicAbilityPayment::CanPay(FGameplayTagContainer *Failure) const {
    return Resolve(nullptr, Failure);
}

bool FMythicAbilityPayment::Pay(float &StaminaPaid) const {
    return Resolve(&StaminaPaid, nullptr);
}

bool FMythicAbilityPayment::Resolve(float *Receipt, FGameplayTagContainer *Failure) const {
    const auto Reject = [Failure](FGameplayTag Reason) {
        if (Failure) Failure->AddTag(Reason.IsValid() ? Reason : NOTIFY_ABILITY_ACTIVATION_FAILED_COST.GetTag());
        return false;
    };
    const bool bCommit = Receipt != nullptr;
    const float Cost = Stamina.Total();
    const float Fraction = HealthFraction.Total();
    const UObject *Payer = Fraction > 0.f && Ability && Ability->IsA<UMythicGA_AbilityWindow>() ? Source : Ability;
    if (bCommit && Items.IsEmpty()) {
        if (Fraction == 0.f) return Cost == 0.f || (Life && Life->PayStamina(Cost, *Receipt));
        if (Cost == 0.f) return Life && Life->TrySpendHealth(Fraction, Payer, true);
    }
    if (Cost > 0.f && (!Life || !Life->CanSpendStamina(Cost))) return Reject(StaminaFailure);
    if (Fraction > 0.f && (!Life || !Life->TrySpendHealth(Fraction, Payer, false))) return Reject(NOTIFY_ABILITY_ACTIVATION_FAILED_COST);
    if (!Items.IsEmpty()) {
        int32 Failed = 0;
        if (!Owner || !UMythicInventoryComponent::TrySpendItems(*Owner, Items, bCommit, &Failed)) return Reject(Items[Failed].FailureTag);
    }
    if (!bCommit) return true;
    if (Cost > 0.f && !Life->PayStamina(Cost, *Receipt)) return false;
    return Fraction == 0.f || Life->TrySpendHealth(Fraction, Payer, true);
}

double FMythicAbilityPayment::SecondsUntilChange() const {
    const double Energy = Life && Stamina.Total() > 0.f ? Life->SecondsUntilStaminaCostChanges(Stamina.Total()) : 0.;
    const double Health = SecondsUntilHealthChanges();
    if (Health <= 0.) return Energy;
    return Energy > 0. ? FMath::Min(Energy, Health) : Health;
}
