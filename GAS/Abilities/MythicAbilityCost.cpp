#include "MythicAbilityCost.h"

#include "AbilitySystemComponent.h"
#include "MythicGameplayAbility.h"
#include "GameFramework/PlayerController.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicAbilityCost)

bool FMythicAbilityPayment::Collect(const UMythicGameplayAbility &Ability, FGameplayAbilitySpecHandle Handle,
                                    const FGameplayAbilityActorInfo &Info, bool bIncludeHitCosts, FGameplayTagContainer *Failure) {
    if (Ability.AdditionalCosts.IsEmpty()) return true;
    const int32 Level = Ability.GetAbilityLevel(Handle, &Info);
    for (const auto &Part : Ability.AdditionalCosts) {
        if (!Part || (!bIncludeHitCosts && Part->ShouldOnlyApplyCostOnHit())) continue;
        if (!Part->AddTo(*this, &Ability, Level)) {
            if (Failure) Failure->AddTag(NOTIFY_ABILITY_ACTIVATION_FAILED_COST);
            return false;
        }
    }
    return true;
}

bool FMythicAbilityPayment::AddItem(const UItemDefinition *Definition, const UMythicItemInstance *Source, float Quantity, FGameplayTag Failure) {
    if (!IsValid(Definition) || !FMath::IsFinite(Quantity) || Quantity < 0.f || double(Quantity) > MAX_int32) return false;
    const int32 Count = static_cast<int32>(Quantity);
    if (Quantity != static_cast<float>(Count)) return false;
    if (Count) Items.Add({Definition, Count, Source, Failure});
    return true;
}

bool FMythicAbilityPayment::CanPay(const FGameplayAbilityActorInfo &Info, FGameplayTagContainer *Failure) const {
    return Resolve(Info, nullptr, nullptr, Failure);
}

bool FMythicAbilityPayment::Pay(const FGameplayAbilityActorInfo &Info, const UMythicGameplayAbility *Ability, float &StaminaPaid) const {
    return Info.IsNetAuthority() && Resolve(Info, Ability, &StaminaPaid, nullptr);
}

bool FMythicAbilityPayment::Resolve(const FGameplayAbilityActorInfo &Info, const UMythicGameplayAbility *Ability,
                                   float *Receipt, FGameplayTagContainer *Failure) const {
    const auto Reject = [Failure](FGameplayTag Reason) {
        if (Failure) Failure->AddTag(Reason.IsValid() ? Reason : NOTIFY_ABILITY_ACTIVATION_FAILED_COST.GetTag());
        return false;
    };
    const bool bCommit = Receipt != nullptr;
    const float Cost = Stamina.Total();
    const float Fraction = HealthFraction.Total();
    auto *Life = Cost > 0.f || Fraction > 0.f ? UMythicLifeComponent::FindHealthComponent(Info.AvatarActor.Get()) : nullptr;
    if (bCommit && Items.IsEmpty()) {
        if (Fraction == 0.f) return Cost == 0.f || (Life && Life->PayStamina(Cost, *Receipt));
        if (Cost == 0.f) return Life && Life->TrySpendHealth(Fraction, Ability, true);
    }
    if (Cost > 0.f && (!Life || !Life->CanSpendStamina(Cost))) return Reject(StaminaFailure);
    if (Fraction > 0.f && (!Life || !Life->TrySpendHealth(Fraction, Ability, false))) return Reject(NOTIFY_ABILITY_ACTIVATION_FAILED_COST);
    if (!Items.IsEmpty()) {
        AActor *Owner = Info.PlayerController.IsValid() ? static_cast<AActor *>(Info.PlayerController.Get()) : Info.OwnerActor.Get();
        int32 Failed = 0;
        if (!Owner || !UMythicInventoryComponent::TrySpendItems(*Owner, Items, bCommit, &Failed)) return Reject(Items[Failed].FailureTag);
    }
    if (!bCommit) return true;
    if (Cost > 0.f && !Life->PayStamina(Cost, *Receipt)) return false;
    return Fraction == 0.f || Life->TrySpendHealth(Fraction, Ability, true);
}

double FMythicAbilityPayment::SecondsUntilChange(const FGameplayAbilityActorInfo &Info) const {
    const auto *Life = Stamina.Total() > 0.f ? UMythicLifeComponent::FindHealthComponent(Info.AvatarActor.Get()) : nullptr;
    const double Energy = Life ? Life->SecondsUntilStaminaCostChanges(Stamina.Total()) : 0.;
    const double Health = SecondsUntilHealthChanges(Info);
    if (Health <= 0.) return Energy;
    return Energy > 0. ? FMath::Min(Energy, Health) : Health;
}
