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

/** An effect one source puts on a player. The asset and the source are read once, when it is made. */
struct FMythicHeldEffect {
    const UGameplayEffect *Definition = nullptr;
    float Level = 1.f;
    /** Zero keeps it until the source drops it. */
    FTimespan Duration;
    FGameplayEffectContextHandle Context;
    /** One stack of each modifier. */
    TArray<float, TInlineAllocator<4>> Amounts;

    FMythicHeldEffect() = default;
    /** For an effect whose amounts are all fixed. */
    explicit FMythicHeldEffect(const UGameplayEffect &Effect, FTimespan Lifetime = FTimespan::Zero());
    /** Unset when a player cannot hold this effect or an amount is missing. The source can also end it itself. */
    static TOptional<FMythicHeldEffect> Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> Supplied, bool bUntilDropped = false);
};

/** Any live effect on a player, for tools that explain where a stat came from. */
struct FMythicPlayerEffect {
    UE::MassAbilities::FEffectHandle Handle;
    const UGameplayEffect *Definition = nullptr;
    FGameplayEffectContextHandle Context;
    float Level = 1.f;
    int32 Stacks = 1;
    /** Seconds left, or -1 when it lasts until its owner removes it. */
    double Remaining = -1.;
};

/** One clock entry for the entire world. A timed effect belongs to one body, so a new body cannot inherit it. An effect
 *  without a duration belongs to the character. It pauses while they have no body on Mass and returns with the next one. */
class FMythicVitalSchedule : public TSharedFromThis<FMythicVitalSchedule> {
    using FHandle = UE::MassAbilities::FEffectHandle;

    struct FDelivery {
        TWeakObjectPtr<UMythicLifeComponent> Body;
        FGameplayEffectContextHandle Context;
        FGameplayTagContainer SourceTags;
        TWeakObjectPtr<UMythicAbilitySystemComponent> Recipient;
        FGameplayEffectSpecHandle Status;
        float Level = 1.f;
        /** Belongs to the character, so it outlasts this body. */
        bool bKept = false;
    };

    struct FSource {
        uint32 Generation = 0;
        int32 Groups = 0;
    };

    TSparseMap<FMythicStatusKey, FSource> Sources;
    uint32 Generation = 0;

    UE::MassAbilities::FActiveEffects Effects;
    // A source can keep an effect that also has a timed form, and the two follow different rules.
    TMap<TPair<TWeakObjectPtr<const UGameplayEffect>, bool>, int32> Indices;
    TArray<TStrongObjectPtr<const UGameplayEffect>> Definitions;
    TMap<FHandle, FDelivery> Deliveries;
    UMythicClockSubsystem &Clock;
    uint64 WakeHandle = 0;
    FTimespan NextWake = FTimespan::MaxValue();
    bool bAdvancing = false;
    bool bStopped = false;

    int32 Define(const UGameplayEffect &Definition, int32 Captures, bool bUntilDropped = false);
    static UMythicLifeComponent *StatusBody(const UAbilitySystemComponent &System);
    static UMythicLifeComponent *PresentBody(const UMythicAbilitySystemComponent &System);
    static FMythicStatusKey CharacterKey(const UAbilitySystemComponent &System);
    UE::MassAbilities::FParticipant FindSource(const FMythicStatusKey &Key) const;
    void SetPaused(UMythicAbilitySystemComponent &System, bool bPaused);
    UE::MassAbilities::FParticipant AcquireSource(const FMythicStatusKey &Key);
    void ReleaseSource(UE::MassAbilities::FParticipant From);
    bool Describe(FHandle Handle, FMythicTimedStatus &Out) const;
    void Wake();
    void Schedule();
    void Execute(const UE::MassAbilities::FActiveEffect &Active);
    void ChangeTags(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System, const UGameplayEffect &Effect,
        int32 Delta, const FGameplayEffectSpec *Spec = nullptr) const;
    void PublishModifiers(FHandle Handle);
    void Show(FHandle Handle);
    void Hide(const UE::MassAbilities::FActiveEffect &Active, const FDelivery &Delivery);
    void Release(const UE::MassAbilities::FActiveEffect &Active);
    void Remove(FHandle Handle);

public:
    explicit FMythicVitalSchedule(UMythicClockSubsystem &Time) : Clock(Time) {}
    TOptional<bool> Apply(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System, const FMythicVitalEffect &Grant,
        const FGameplayEffectContextHandle &Context, const FGameplayTagContainer &SourceTags, const FGameplayEffectSpec *QuerySpec);
    /** Null unless the player has a body on Mass. */
    static TSharedPtr<FMythicVitalSchedule> ForStatus(const UAbilitySystemComponent &System, bool bCreate = false);
    /** A source can start an effect before the player joins Mass. */
    static TSharedPtr<FMythicVitalSchedule> ForPlayer(const UAbilitySystemComponent &System);
    FGameplayEffectSpecHandle FindStack(const UAbilitySystemComponent &System, const FGameplayEffectSpec &Spec) const;
    bool ApplyStatus(UMythicAbilitySystemComponent &System, const FGameplayEffectSpecHandle &Spec, FTimespan Duration,
        FTimespan Period, TOptional<FTimespan> UntilPulse = {});
    void VisitStatuses(const UAbilitySystemComponent &System, TFunctionRef<void(const FMythicTimedStatus &)> Visit) const;
    bool ReadStatus(const UAbilitySystemComponent &System, FHandle Handle, FMythicTimedStatus &Out) const;
    bool RemoveStatus(const UAbilitySystemComponent &System, FHandle Handle);
    bool HasDueStatus(const UAbilitySystemComponent &System, FTimespan Through) const;
    /** Keep an effect's tags and stat changes on a player. */
    FHandle Hold(UMythicAbilitySystemComponent &System, const FMythicHeldEffect &Effect);
    bool Holds(FHandle Handle) const { return Deliveries.Contains(Handle); }
    /** Whether replacing it with this effect would change nothing. */
    bool Matches(FHandle Handle, const FMythicHeldEffect &Effect) const;
    /** Suspend what the character keeps, because their body died or left Mass. */
    static void Pause(UMythicAbilitySystemComponent &System);
    /** Put it back once a body is on Mass again. Does nothing until then. */
    static void Resume(UMythicAbilitySystemComponent &System);
    /** World time when it ends, or zero once it is gone. */
    double EndsAt(FHandle Handle) const;
    static void Drop(const UWorld *World, FHandle &Handle);
    void VisitEffects(const UAbilitySystemComponent &System, TFunctionRef<void(const FMythicPlayerEffect &)> Visit) const;
    /** Without everything, only healing and food over time stop. */
    void Cancel(FMassEntityHandle Entity, bool bEverything);
    /** A restored world brings its own clock and conditions. What each character keeps is unaffected. */
    void CancelBodies();
    void Drain();
    void Stop();
};
