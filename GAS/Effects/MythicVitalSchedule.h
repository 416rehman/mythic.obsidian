#pragma once

#include "CoreMinimal.h"
#include "GameplayEffectTypes.h"
#include "MassAbilities/ActiveEffects.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicEntityId.h"

class UAbilitySystemComponent;
class UMythicClockSubsystem;
class UMythicAbilitySystemComponent;
class UMythicLifeComponent;
struct FMythicVitalEffect;
struct FMassEntityHandle;

struct FMythicStatusKey {
    FMythicEntityId Entity;
    FObjectKey Local;
    FObjectKey Definition;

    FMythicStatusKey() = default;
    FMythicStatusKey(const FMythicEntityId &Id, const AActor *Actor, const UObject *Status);

    bool operator==(const FMythicStatusKey &) const = default;
    friend uint32 GetTypeHash(const FMythicStatusKey &Key) {
        const uint32 Owner = Key.Entity.IsValid() ? GetTypeHash(Key.Entity) : GetTypeHash(Key.Local);
        return HashCombineFast(Owner, GetTypeHash(Key.Definition));
    }
};

struct FMythicTimedStatus {
    UE::MassAbilities::FEffectHandle Handle;
    FGameplayEffectSpecHandle Spec;
    UE::MassAbilities::FEffectPhase Phase;
    bool bInhibited = false;

    double Remaining(FTimespan Now) const { return FMath::Max(0., (Phase.Ends - Now).GetTotalSeconds()); }
};

/** One clock entry for the entire world. The Mass generation prevents a new body inheriting an old grant. */
class FMythicVitalSchedule : public TSharedFromThis<FMythicVitalSchedule> {
    using FHandle = UE::MassAbilities::FEffectHandle;

    struct FDelivery {
        TWeakObjectPtr<UMythicLifeComponent> Body;
        FGameplayEffectContextHandle Context;
        FGameplayTagContainer SourceTags;
        TWeakObjectPtr<UMythicAbilitySystemComponent> Recipient;
        FGameplayEffectSpecHandle Status;
    };

    struct FSource {
        uint32 Generation = 0;
        int32 Groups = 0;
    };

    TSparseMap<FMythicStatusKey, FSource> Sources;
    uint32 Generation = 0;

    UE::MassAbilities::FActiveEffects Effects;
    TMap<TWeakObjectPtr<const UGameplayEffect>, int32> Indices;
    TArray<TStrongObjectPtr<const UGameplayEffect>> Definitions;
    TMap<FHandle, FDelivery> Deliveries;
    UMythicClockSubsystem &Clock;
    uint64 WakeHandle = 0;
    FTimespan NextWake = FTimespan::MaxValue();
    bool bAdvancing = false;
    bool bStopped = false;

    int32 Define(const UGameplayEffect &Definition, int32 Captures);
    static UMythicLifeComponent *StatusBody(const UAbilitySystemComponent &System);
    UE::MassAbilities::FParticipant AcquireSource(const FMythicStatusKey &Key);
    void ReleaseSource(UE::MassAbilities::FParticipant From);
    bool Describe(FHandle Handle, FMythicTimedStatus &Out) const;
    void Wake();
    void Schedule();
    void Execute(const UE::MassAbilities::FActiveEffect &Active);
    void ChangeTags(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System, const UGameplayEffect &Effect,
        int32 Delta, const FGameplayEffectSpec *Spec = nullptr) const;
    void Release(const UE::MassAbilities::FActiveEffect &Active);
    void Remove(FHandle Handle);

public:
    explicit FMythicVitalSchedule(UMythicClockSubsystem &Time) : Clock(Time) {}
    TOptional<bool> Apply(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System, const FMythicVitalEffect &Grant,
        const FGameplayEffectContextHandle &Context, const FGameplayTagContainer &SourceTags, const FGameplayEffectSpec *QuerySpec);
    static TSharedPtr<FMythicVitalSchedule> ForStatus(const UAbilitySystemComponent &System, bool bCreate = false);
    FGameplayEffectSpecHandle FindStack(const UAbilitySystemComponent &System, const FGameplayEffectSpec &Spec) const;
    bool ApplyStatus(UMythicAbilitySystemComponent &System, const FGameplayEffectSpecHandle &Spec, FTimespan Duration,
        FTimespan Period, TOptional<FTimespan> UntilPulse = {});
    void VisitStatuses(const UAbilitySystemComponent &System, TFunctionRef<void(const FMythicTimedStatus &)> Visit) const;
    bool ReadStatus(const UAbilitySystemComponent &System, FHandle Handle, FMythicTimedStatus &Out) const;
    bool RemoveStatus(const UAbilitySystemComponent &System, FHandle Handle);
    bool HasDueStatus(const UAbilitySystemComponent &System, FTimespan Through) const;
    void Cancel(FMassEntityHandle Entity, bool bIncludeStatuses);
    void Drain();
    void Stop();
};
