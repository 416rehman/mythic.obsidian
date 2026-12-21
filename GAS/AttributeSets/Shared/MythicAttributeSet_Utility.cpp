

#include "MythicAttributeSet_Utility.h"

#include "Settings/MythicCombatSettings.h"
#include "Net/UnrealNetwork.h"
#include "Itemization/MythicLootSettings.h"


UMythicAttributeSet_Utility::UMythicAttributeSet_Utility() {
    InitMaxStamina(100.0f);
    InitStaminaRegenRate(10.0f);

    InitMaxCooldownReduction(0.60f);
    InitMovementSpeedMultiplier(1.0f);
    InitItemRarityFind(1.0f);
    InitItemQuantityFind(1.0f);
    InitHarvestWorkMultiplier(1.0f);
}

TConstArrayView<FMythicBoundedAttributePair>
UMythicAttributeSet_Utility::GetBoundedAttributePairs() const {
    static const FMythicBoundedAttributePair Pairs[] = {
        // Cooldown reduction is an investment stat: over-cap base investment
        // remains stored so later cap increases can expose it again.
        {GetCooldownReductionAttribute(), GetMaxCooldownReductionAttribute(),
         0.0f, 0.0f, EMythicAttributeBaseOverflowPolicy::Preserve}
    };
    return Pairs;
}

bool UMythicAttributeSet_Utility::IsReductionFractionAttribute(const FGameplayAttribute &Attribute) {
    return Attribute == GetStaminaCostReductionAttribute() || Attribute == GetCooldownReductionAttribute();
}

FMythicAttributeLimits UMythicAttributeSet_Utility::GetFixedLimits(const FGameplayAttribute &Attribute) const {
    if (Attribute == GetMaxStaminaAttribute()) return {TEXT("stamina capacity"), 0.f, MAX_flt, true, 0.f};
    if (Attribute == GetStaminaCostReductionAttribute()) return {TEXT("fraction"), 0.f, 1.f};
    if (Attribute == GetMovementSpeedMultiplierAttribute()) return {TEXT("nonnegative speed")};
    if (Attribute == GetHarvestWorkMultiplierAttribute()) {
        const auto *Settings = GetDefault<UMythicLootSettings>();
        if (!Settings || !Settings->HasValidHarvestWorkRange()) return {TEXT("harvest range"), 1.f, 1.f, true, 1.f};
        return {TEXT("harvest range"), Settings->MinimumWorkMultiplier, Settings->MaximumWorkMultiplier, true, 1.f};
    }
    return {};
}

void UMythicAttributeSet_Utility::PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) {
    if (Attribute == GetMaxStaminaAttribute()) VitalChanged(EMythicVital::Stamina, false, OldValue);
    else if (Attribute == GetStaminaRegenRateAttribute()) VitalChanged(EMythicVital::Stamina, false);
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
}

void UMythicAttributeSet_Utility::OnRep_Resolve(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, Resolve, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_MaxStamina(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, MaxStamina, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_StaminaRegenRate(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, StaminaRegenRate, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_StaminaCostReduction(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, StaminaCostReduction, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_CooldownReduction(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, CooldownReduction, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_MaxCooldownReduction(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, MaxCooldownReduction, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_ProficiencyXPBonus(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, ProficiencyXPBonus, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_MovementSpeedMultiplier(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, MovementSpeedMultiplier, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_ItemRarityFind(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, ItemRarityFind, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_ItemQuantityFind(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, ItemQuantityFind, OldValue);
}

void UMythicAttributeSet_Utility::OnRep_HarvestWorkMultiplier(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Utility, HarvestWorkMultiplier, OldValue);
}

void UMythicAttributeSet_Utility::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, Resolve, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, MaxStamina, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, StaminaRegenRate, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, StaminaCostReduction, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, CooldownReduction, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, MaxCooldownReduction, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, ProficiencyXPBonus, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, MovementSpeedMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, ItemRarityFind, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, ItemQuantityFind, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Utility, HarvestWorkMultiplier, COND_OwnerOnly, REPNOTIFY_Always);
}
