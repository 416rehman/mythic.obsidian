#include "MythicAttributeSet_Survival.h"

#include "Net/UnrealNetwork.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GameplayEffectExtension.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

UMythicAttributeSet_Survival::UMythicAttributeSet_Survival() {
    const auto &Values = UMythicValuesSettings::Get();
    InitMaxNourishment(Values.NourishmentCapacity);
    InitNourishment(GetMaxNourishment());
    InitMaxHydration(Values.HydrationCapacity);
    InitHydration(GetMaxHydration());
    InitMaxWarmth(Values.WarmthCapacity);
    InitWarmth(Values.NeutralWarmthFraction * GetMaxWarmth());
    InitMaxWetness(Values.WetnessCapacity);
    InitWetness(0.0f);
}

TConstArrayView<FGameplayAttribute> UMythicAttributeSet_Survival::GetStateAttributes() const {
    static const FGameplayAttribute Attributes[] = {
        GetNourishmentDecayRateAttribute(), GetHydrationDecayRateAttribute(),
        GetWarmthPerSecondAttribute(), GetWetnessPerSecondAttribute(), GetWarmthGoalAttribute()
    };
    return Attributes;
}

TConstArrayView<FMythicBoundedAttributePair>
UMythicAttributeSet_Survival::GetBoundedAttributePairs() const {
    static const FMythicBoundedAttributePair Pairs[] = {
        {GetNourishmentAttribute(), GetMaxNourishmentAttribute(), 0.0f,
         0.0f, EMythicAttributeBaseOverflowPolicy::Discard},
        {GetHydrationAttribute(), GetMaxHydrationAttribute(), 0.0f, 0.0f,
         EMythicAttributeBaseOverflowPolicy::Discard},
        {GetWarmthAttribute(), GetMaxWarmthAttribute(), 0.0f, 0.0f,
         EMythicAttributeBaseOverflowPolicy::Discard},
        {GetWetnessAttribute(), GetMaxWetnessAttribute(), 0.0f, 0.0f,
         EMythicAttributeBaseOverflowPolicy::Discard}
    };
    return Pairs;
}

FMythicMetabolism FMythicMetabolism::Initial(const FMythicEntityId &Id, bool bHunter) {
    const auto &Values = UMythicValuesSettings::Get();
    FMythicMetabolism Result;
    Result.MaxNourishment = Values.NourishmentCapacity;
    Result.MaxHydration = Values.HydrationCapacity;
    Result.Nourishment.Value = Result.MaxNourishment;
    Result.Hydration.Value = Result.MaxHydration;
    Result.Warmth = Values.NeutralWarmthFraction * Values.WarmthCapacity;
    if (!Values.bSurvivalNeedsEnabled) return Result;

    Result.Hydration.PerSecond = -Values.HydrationDecayPerSecond;
    Result.Nourishment.PerSecond = -Values.NourishmentDecayPerSecond;
    if (bHunter && Values.HunterAppetiteSteps > 1) {
        const uint32 Steps = static_cast<uint32>(Values.HunterAppetiteSteps);
        const float Fraction = static_cast<float>(GetTypeHash(Id) % Steps) / static_cast<float>(Steps - 1);
        const float Hunger = FMath::Lerp(Values.InitialHunterHungerMin, Values.InitialHunterHungerMax, Fraction);
        Result.Nourishment.Value = (1.f - Hunger) * Result.MaxNourishment;
        Result.Nourishment.PerSecond = -Values.HunterHungerPerSecond * Result.MaxNourishment;
    }
    return Result;
}

FMythicMetabolism FMythicMetabolism::Capture(const UMythicAttributeSet_Survival &Set) {
    FMythicMetabolism Result;
    Result.MaxNourishment = Set.GetMaxNourishment();
    Result.MaxHydration = Set.GetMaxHydration();
    Result.Nourishment = {Set.GetNourishment(), -FMath::Max(0.f, Set.GetNourishmentDecayRate())};
    Result.Hydration = {Set.GetHydration(), -FMath::Max(0.f, Set.GetHydrationDecayRate())};
    Result.Warmth = Set.GetWarmth();
    Result.Wetness = Set.GetWetness();
    return Result;
}

float FMythicMetabolism::Hunger(double Elapsed) const {
    return MaxNourishment > 0.f ? 1.f - Nourishment.Read(Elapsed, MaxNourishment) / MaxNourishment : 0.f;
}

float FMythicMetabolism::Thirst(double Elapsed) const {
    return MaxHydration > 0.f ? 1.f - Hydration.Read(Elapsed, MaxHydration) / MaxHydration : 0.f;
}

bool UMythicAttributeSet_Survival::PreGameplayEffectExecute(FGameplayEffectModCallbackData &Data) {
    if (!Super::PreGameplayEffectExecute(Data)) return false;
    auto &Modifier = Data.EvaluatedData;
    if (Modifier.ModifierOp == EGameplayModOp::Additive) {
        if (Modifier.Magnitude == 0.f) return false;
        if (Modifier.Attribute == GetNourishmentAttribute()) Modifier.Magnitude += GetNourishment() - Nourishment.GetCurrentValue();
        else if (Modifier.Attribute == GetHydrationAttribute()) Modifier.Magnitude += GetHydration() - Hydration.GetCurrentValue();
        else if (Modifier.Attribute == GetWarmthAttribute()) Modifier.Magnitude += GetWarmth() - Warmth.GetCurrentValue();
        else if (Modifier.Attribute == GetWetnessAttribute()) Modifier.Magnitude += GetWetness() - Wetness.GetCurrentValue();
    }
    return true;
}

void UMythicAttributeSet_Survival::PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) {
    if (Attribute == GetNourishmentAttribute()) VitalChanged(EMythicVital::Nourishment, true);
    else if (Attribute == GetHydrationAttribute()) VitalChanged(EMythicVital::Hydration, true);
    else if (Attribute == GetNourishmentDecayRateAttribute()) VitalChanged(EMythicVital::Nourishment, false);
    else if (Attribute == GetHydrationDecayRateAttribute()) VitalChanged(EMythicVital::Hydration, false);
    else if (Attribute == GetMaxNourishmentAttribute()) VitalChanged(EMythicVital::Nourishment, false, OldValue);
    else if (Attribute == GetMaxHydrationAttribute()) VitalChanged(EMythicVital::Hydration, false, OldValue);
    else if (VitalOwner.IsValid() && (Attribute == GetWarmthAttribute() || Attribute == GetWetnessAttribute())) {
        const bool bHeat = Attribute == GetWarmthAttribute();
        auto &Stamp = bHeat ? HeatRate : MoistureRate;
        Stamp.PerSecond = bHeat ? GetWarmthPerSecond() : GetWetnessPerSecond();
        Stamp.WrittenAt = UMythicClockSubsystem::Now(*GetWorld());
    }
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
    auto *ASC = VitalOwner.Get();
    if (ASC && ASC->bSurvivalBound && !ASC->PlayerSurvival.IsValid() && !ASC->bCommittingVitals) {
        ASC->RefreshSurvivalStates();
    }
}

void UMythicAttributeSet_Survival::OnRep_WarmthGoal(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, WarmthGoal, OldValue);
}

void UMythicAttributeSet_Survival::OnRep_Nourishment(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, Nourishment, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxNourishment(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxNourishment, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_Hydration(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, Hydration, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxHydration(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxHydration, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_Warmth(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, Warmth, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxWarmth(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxWarmth, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_Wetness(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, Wetness, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxWetness(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxWetness, OldValue);
}

void UMythicAttributeSet_Survival::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, WarmthGoal, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION(UMythicAttributeSet_Survival, HeatRate, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicAttributeSet_Survival, MoistureRate, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicAttributeSet_Survival, FoodRate, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicAttributeSet_Survival, WaterRate, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, Nourishment, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxNourishment, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, Hydration, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxHydration, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, Warmth, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxWarmth, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, Wetness, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxWetness, COND_OwnerOnly, REPNOTIFY_Always);
}
