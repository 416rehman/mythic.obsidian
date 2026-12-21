#include "MythicAttributeSet_Survival.h"

#include "Net/UnrealNetwork.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameplayEffectExtension.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

UMythicAttributeSet_Survival::UMythicAttributeSet_Survival() {
    const auto &Values = UMythicValuesSettings::Get();
    InitMaxNourishment(Values.NourishmentCapacity);
    InitMaxHydration(Values.HydrationCapacity);
    InitMaxWarmth(Values.WarmthCapacity);
    InitMaxWetness(Values.WetnessCapacity);
    if (Values.bSurvivalNeedsEnabled) {
        InitNourishmentDecayRate(Values.NourishmentDecayPerSecond);
        InitHydrationDecayRate(Values.HydrationDecayPerSecond);
    }
}

TConstArrayView<FGameplayAttribute> UMythicAttributeSet_Survival::GetStateAttributes() const {
    static const FGameplayAttribute Attributes[] = {
        GetNourishmentChangeAttribute(), GetNourishmentDecayRateAttribute(), GetHydrationDecayRateAttribute()
    };
    return Attributes;
}

UMythicAttributeSet_Survival::FLevel UMythicAttributeSet_Survival::FindBalance(const FGameplayAttribute &Capacity) {
    if (Capacity == GetMaxNourishmentAttribute()) return &FMythicNeedLevels::Nourishment;
    if (Capacity == GetMaxHydrationAttribute()) return &FMythicNeedLevels::Hydration;
    if (Capacity == GetMaxWarmthAttribute()) return &FMythicNeedLevels::Warmth;
    if (Capacity == GetMaxWetnessAttribute()) return &FMythicNeedLevels::Wetness;
    return nullptr;
}

FMythicAttributeLimits UMythicAttributeSet_Survival::GetFixedLimits(const FGameplayAttribute &Attribute) const {
    if (FindBalance(Attribute)) return {TEXT("non-negative"), 0.f, MAX_flt, true, 0.f};
    return {};
}

FMythicNeedLevels UMythicAttributeSet_Survival::GetLevels() const {
    if (const auto *Owner = Body.Get()) return Owner->GetSurvivalValues().Read(UMythicClockSubsystem::Now(*GetWorld()));
    if (PausedLevels) return *PausedLevels;
    return {GetMaxNourishment(), GetMaxHydration(), UMythicValuesSettings::Get().NeutralWarmthFraction * GetMaxWarmth(), 0.f};
}

float FMythicMetabolism::PredationMeal(float Capacity) {
    return UMythicValuesSettings::Get().PredationMealFraction * Capacity;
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
    const auto Levels = Set.GetLevels();
    Result.Nourishment = {Levels.Nourishment, -FMath::Max(0.f, Set.GetNourishmentDecayRate())};
    Result.Hydration = {Levels.Hydration, -FMath::Max(0.f, Set.GetHydrationDecayRate())};
    Result.Warmth = Levels.Warmth;
    Result.Wetness = Levels.Wetness;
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
    const auto &Mod = Data.EvaluatedData;
    if (Mod.Attribute != GetNourishmentChangeAttribute()) return true;
    return Data.Target.IsOwnerActorAuthoritative() && Body.IsValid() && FMath::IsFinite(Mod.Magnitude)
        && Mod.ModifierOp == EGameplayModOp::Additive;
}

void UMythicAttributeSet_Survival::PostGameplayEffectExecute(const FGameplayEffectModCallbackData &Data) {
    Super::PostGameplayEffectExecute(Data);
    if (Data.EvaluatedData.Attribute != GetNourishmentChangeAttribute()) return;
    SetNourishmentChange(0.f);
    if (auto *Owner = Body.Get()) Owner->AdjustNeeds({Data.EvaluatedData.Magnitude});
}

void UMythicAttributeSet_Survival::PostAttributeChange(const FGameplayAttribute &Attribute, float OldValue, float NewValue) {
    Super::PostAttributeChange(Attribute, OldValue, NewValue);
    auto *System = VitalOwner.Get();
    if (!System || Attribute == GetNourishmentChangeAttribute() || System->bApplyingCondition) return;
    const bool bExposure = Attribute == GetMaxWarmthAttribute() || Attribute == GetMaxWetnessAttribute();
    System->UpdateNeeds(GetLevels(), !bExposure, bExposure);
}

void UMythicAttributeSet_Survival::OnRep_MaxNourishment(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxNourishment, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxHydration(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxHydration, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxWarmth(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxWarmth, OldValue);
}
void UMythicAttributeSet_Survival::OnRep_MaxWetness(const FGameplayAttributeData &OldValue) {
    GAMEPLAYATTRIBUTE_REPNOTIFY(UMythicAttributeSet_Survival, MaxWetness, OldValue);
}

void UMythicAttributeSet_Survival::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxNourishment, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxHydration, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxWarmth, COND_OwnerOnly, REPNOTIFY_Always);
    DOREPLIFETIME_CONDITION_NOTIFY(UMythicAttributeSet_Survival, MaxWetness, COND_OwnerOnly, REPNOTIFY_Always);
}
