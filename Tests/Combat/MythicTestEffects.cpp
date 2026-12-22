#include "Tests/Combat/MythicTestEffects.h"

#include "AbilitySystemComponent.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"

UMythicTestPassiveAbility::UMythicTestPassiveAbility() {
    ActivationPolicy = EMythicAbilityActivationPolicy::OnSpawn;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
}

UMythicTestTriggeredAbility::UMythicTestTriggeredAbility() {
    ActivationPolicy = EMythicAbilityActivationPolicy::OnSpawn;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
}

#if WITH_DEV_AUTOMATION_TESTS

void UMythicTestPassiveAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, const FGameplayEventData *Event) {
    Super::ActivateAbility(Handle, Info, Activation, Event);
    auto *ASC = Info->AbilitySystemComponent.Get();
    auto Spec = ASC->MakeOutgoingSpec(UMythicTestPassiveEffect::StaticClass(), 1.f, ASC->MakeEffectContext());
    Spec.Data->SetSetByCallerMagnitude(GAS_STATE_HEALTH_CRITICAL, ResolveRolledValue(GAS_STATE_HEALTH_CRITICAL, 0.4f));
    Applied = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
}

void UMythicTestPassiveAbility::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, bool bReplicate, bool bCancelled) {
    if (auto *ASC = Info->AbilitySystemComponent.Get()) ASC->RemoveActiveGameplayEffect(Applied);
    Super::EndAbility(Handle, Info, Activation, bReplicate, bCancelled);
}

void UMythicTestTriggeredAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, const FGameplayEventData *Event) {
    Super::ActivateAbility(Handle, Info, Activation, Event);
    auto *ASC = Info->AbilitySystemComponent.Get();
    const auto *Talent = Cast<UTalentDefinition>(GetSourceObject(Handle, Info));
    const auto Resolve = [this](FGameplayTag Parameter, float Default) { return ResolveRolledValue(Parameter, Default); };
    State = MakeShared<FMythicTriggerState>();
    if (!Talent || !Talent->HasSharedRules() || !State->Bind(Talent->Triggers, Talent->GetPathName(), Resolve)) {
        EndAbility(Handle, Info, Activation, true, true);
        return;
    }
    for (const auto &Rule : Talent->Triggers) {
        const auto Tag = Rule.TriggerEvent;
        if (Bound.Contains(Tag)) continue;
        Bound.Add(Tag, ASC->GenericGameplayEventCallbacks.FindOrAdd(Tag).AddUObject(this, &ThisClass::OnEvent, Tag));
    }
    SetCanBeCanceled(false);
}

void UMythicTestTriggeredAbility::OnEvent(const FGameplayEventData *Payload, FGameplayTag Tag) {
    const auto *Talent = Cast<UTalentDefinition>(GetCurrentSourceObject());
    auto *ASC = GetAbilitySystemComponentFromActorInfo();
    const auto Active = State;
    if (Talent && ASC && Active) Active->Dispatch(*Talent, *ASC, Payload, Tag, [&] { return State == Active; });
}

void UMythicTestTriggeredAbility::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, bool bReplicate, bool bCancelled) {
    if (auto *ASC = Info->AbilitySystemComponent.Get()) {
        for (const auto &[Tag, Listener] : Bound) {
            if (auto *Events = ASC->GenericGameplayEventCallbacks.Find(Tag)) Events->Remove(Listener);
        }
    }
    Bound.Reset();
    State.Reset();
    Super::EndAbility(Handle, Info, Activation, bReplicate, bCancelled);
}

#endif
