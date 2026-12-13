
#include "World/Fishing/MythicGA_Drink.h"

#include "AbilitySystemComponent.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"

#include "World/Fishing/MythicTags_Fishing.h"
#include "World/Fishing/MythicWaterQuery.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "Mythic.h"

UMythicGE_Drink::UMythicGE_Drink() {
    DurationPolicy = EGameplayEffectDurationType::Instant;
    for (const auto &Gauge : {UMythicAttributeSet_Survival::GetHydrationAttribute(), UMythicAttributeSet_Survival::GetWetnessAttribute()}) {
        FSetByCallerFloat Caller;
        Caller.DataName = Gauge.GetUProperty()->GetFName();
        auto &Modifier = Modifiers.AddDefaulted_GetRef();
        Modifier.Attribute = Gauge;
        Modifier.ModifierOp = EGameplayModOp::Additive;
        Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(Caller);
    }
}

bool UMythicGE_Drink::Apply(UAbilitySystemComponent &ASC, float Hydration, float Wetness) {
    if (!ASC.IsOwnerActorAuthoritative() || !ASC.GetSet<UMythicAttributeSet_Survival>()) return false;
    FGameplayEffectSpec Spec(GetDefault<UMythicGE_Drink>(), ASC.MakeEffectContext(), 1.f);
    Spec.SetSetByCallerMagnitude(UMythicAttributeSet_Survival::GetHydrationAttribute().GetUProperty()->GetFName(), FMath::Max(0.f, Hydration));
    Spec.SetSetByCallerMagnitude(UMythicAttributeSet_Survival::GetWetnessAttribute().GetUProperty()->GetFName(), FMath::Max(0.f, Wetness));
    return ASC.ApplyGameplayEffectSpecToSelf(Spec).WasSuccessfullyApplied();
}

UMythicGA_Drink::UMythicGA_Drink() {
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    ActivationPolicy = EMythicAbilityActivationPolicy::OnInputTriggered;
    ActivationGroup = EMythicAbilityActivationGroup::Independent;

    FAbilityTriggerData Trigger;
    Trigger.TriggerTag = TAG_FieldActivity_Drink;
    Trigger.TriggerSource = EGameplayAbilityTriggerSource::GameplayEvent;
    AbilityTriggers.Add(Trigger);
}

void UMythicGA_Drink::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *ActorInfo,
                                      const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData *TriggerEventData) {
    Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

    if (!ActorInfo || !ActorInfo->IsNetAuthority()) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
        return;
    }

    AActor *Avatar = ActorInfo->AvatarActor.Get();
    UWorld *World = GetWorld();
    UAbilitySystemComponent *ASC = ActorInfo->AbilitySystemComponent.Get();
    if (!Avatar || !World || !ASC) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    FHitResult Hit;
    const bool bHitWater = MythicWaterQuery::TraceWaterDown(World, Avatar->GetActorLocation(), WaterTraceDepth, Hit);
    const float Dist = bHitWater ? Hit.Distance : TNumericLimits<float>::Max();
    if (!MythicWaterQuery::IsWithinDrinkRange(bHitWater, Dist, MaxDrinkDistance)) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    const auto *Survival = ASC->GetSet<UMythicAttributeSet_Survival>();
    const bool bFeetInWater = bHitWater && Hit.Distance <= FeetInWaterDistance;
    const float Wetness = Survival && MythicWaterQuery::WetnessShouldApply(bFeetInWater, Survival->GetWetness() > 0.f)
        ? ImmersionWetness : 0.f;
    if (!Survival || !UMythicGE_Drink::Apply(*ASC, HydrationRestored, Wetness)) {
        EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
        return;
    }

    UE_LOG(Myth, Log, TEXT("Drink: %s drank at water (+%.0f hydration%s)"), *GetNameSafe(Avatar), HydrationRestored,
           bFeetInWater ? TEXT(", feet wet") : TEXT(""));

    EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}
