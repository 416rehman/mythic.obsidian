#pragma once

#include "CoreMinimal.h"
#include "GameplayEffectTypes.h"
#include "MassAbilities/ActiveEffects.h"
#include "UObject/StrongObjectPtr.h"

class UMythicClockSubsystem;
class UMythicAbilitySystemComponent;
class UMythicLifeComponent;
struct FMythicVitalEffect;
struct FMassEntityHandle;

/** One clock entry for the entire world. The Mass generation prevents a new body inheriting an old grant. */
class FMythicVitalSchedule : public TSharedFromThis<FMythicVitalSchedule> {
    using FHandle = UE::MassAbilities::FEffectHandle;

    struct FDelivery {
        TWeakObjectPtr<UMythicLifeComponent> Body;
        FGameplayEffectContextHandle Context;
        FGameplayTagContainer SourceTags;
    };

    UE::MassAbilities::FActiveEffects Effects;
    TMap<TWeakObjectPtr<const UGameplayEffect>, int32> Indices;
    TArray<TStrongObjectPtr<const UGameplayEffect>> Definitions;
    TMap<FHandle, FDelivery> Deliveries;
    UMythicClockSubsystem &Clock;
    uint64 WakeHandle = 0;
    FTimespan NextWake = FTimespan::MaxValue();
    bool bAdvancing = false;
    bool bStopped = false;

    int32 Define(const UGameplayEffect &Definition);
    void Drain();
    void Wake();
    void Schedule();
    void Execute(const UE::MassAbilities::FActiveEffect &Active);
    void Release(const UE::MassAbilities::FActiveEffect &Active);
    void Remove(FHandle Handle);

public:
    explicit FMythicVitalSchedule(UMythicClockSubsystem &Time) : Clock(Time) {}
    TOptional<bool> Apply(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System, const FMythicVitalEffect &Grant,
        const FGameplayEffectContextHandle &Context, const FGameplayTagContainer &SourceTags, const FGameplayEffectSpec *QuerySpec);
    void Cancel(FMassEntityHandle Entity);
    void Stop();
};
