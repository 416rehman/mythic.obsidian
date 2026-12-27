#pragma once

#include "CoreMinimal.h"
#include "GAS/MythicEffectContext.h"
#include "MassAbilities/ActiveEffects.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicEntityId.h"

class UMythicEffect;
class UMythicCombatComponent;
class UMythicClockSubsystem;
class UMythicLifeComponent;
struct FMythicEffectSpec;
struct FMythicRunningEffect;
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
    TSharedPtr<FMythicEffectSpec> Spec;
    UE::MassAbilities::FEffectPhase Phase;

    double Remaining(FTimespan Now) const { return FMath::Max(0., (Phase.Ends - Now).GetTotalSeconds()); }
};

/** An effect one source puts on a player. The asset and the source are read once, when it is made. */
struct FMythicHeldEffect {
    const UMythicEffect *Definition = nullptr;
    float Level = 1.f;
    /** Zero keeps it until the source drops it. */
    FTimespan Duration;
    FMythicEffectContextHandle Context;
    /** One stack of each modifier. */
    TArray<float, TInlineAllocator<4>> Amounts;

    FMythicHeldEffect() = default;
    /** For an effect whose amounts are all fixed. */
    explicit FMythicHeldEffect(const UMythicEffect &Effect, FTimespan Lifetime = FTimespan::Zero());
    /** Unset when a player cannot hold this effect or an amount is missing. The source can also end it itself. */
    static TOptional<FMythicHeldEffect> Bind(const UMythicEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> Supplied, bool bUntilDropped = false);
};

/** Any live effect on a player, for tools that explain where a stat came from. */
struct FMythicPlayerEffect {
    UE::MassAbilities::FEffectHandle Handle;
    const UMythicEffect *Definition = nullptr;
    FMythicEffectContextHandle Context;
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
        FMythicEffectContextHandle Context;
        FGameplayTagContainer SourceTags;
        TWeakObjectPtr<UMythicCombatComponent> Recipient;
        TSharedPtr<FMythicEffectSpec> Status;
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
    TMap<TPair<TWeakObjectPtr<const UMythicEffect>, bool>, int32> Indices;
    TArray<TStrongObjectPtr<const UMythicEffect>> Definitions;
    TMap<FHandle, FDelivery> Deliveries;
    UMythicClockSubsystem &Clock;
    uint64 WakeHandle = 0;
    FTimespan NextWake = FTimespan::MaxValue();
    bool bAdvancing = false;
    bool bStopped = false;

    int32 Define(const UMythicEffect &Definition, int32 Captures, bool bUntilDropped = false);
    static UMythicLifeComponent *StatusBody(const UMythicCombatComponent &System);
    static UMythicLifeComponent *PresentBody(const UMythicCombatComponent &System);
    static FMythicStatusKey CharacterKey(const UMythicCombatComponent &System);
    UE::MassAbilities::FParticipant FindSource(const FMythicStatusKey &Key) const;
    void SetPaused(UMythicCombatComponent &System, bool bPaused);
    UE::MassAbilities::FParticipant AcquireSource(const FMythicStatusKey &Key);
    void ReleaseSource(UE::MassAbilities::FParticipant From);
    FTimespan Now() const;
    bool Describe(FHandle Handle, FMythicTimedStatus &Out) const;
    void Wake();
    void Schedule();
    void Execute(const UE::MassAbilities::FActiveEffect &Active);
    void ChangeTags(const UMythicCombatComponent &System, const UMythicEffect &Effect, int32 Delta,
        const FMythicEffectSpec *Spec = nullptr) const;
    void PublishModifiers(FHandle Handle);
    void Show(FHandle Handle);
    void Hide(const UE::MassAbilities::FActiveEffect &Active, const FDelivery &Delivery);
    void Release(const UE::MassAbilities::FActiveEffect &Active);
    void Remove(FHandle Handle);
    void RemoveFrom(FMassEntityHandle Entity,
        TFunctionRef<bool(const UE::MassAbilities::FActiveEffect &, const FDelivery &)> Matches);
    void Pay(const UE::MassAbilities::FEffectSpec &Spec, TConstArrayView<float> Amounts, const FDelivery &Delivery, int64 Pulses = 1);

public:
    explicit FMythicVitalSchedule(UMythicClockSubsystem &Time) : Clock(Time) {}
    bool Apply(UMythicLifeComponent &Life, UMythicCombatComponent &System, const FMythicVitalEffect &Grant,
        const FMythicEffectContextHandle &Context, const FGameplayTagContainer &SourceTags);
    /** Null unless the player has a body on Mass. */
    static TSharedPtr<FMythicVitalSchedule> ForStatus(const UMythicCombatComponent &System, bool bCreate = false);
    /** A source can start an effect before the player joins Mass. */
    static TSharedPtr<FMythicVitalSchedule> ForPlayer(const UMythicCombatComponent &System);
    TSharedPtr<FMythicEffectSpec> FindStack(const UMythicCombatComponent &System, const FMythicEffectSpec &Spec) const;
    bool ApplyStatus(UMythicCombatComponent &System, const TSharedPtr<FMythicEffectSpec> &Spec, FTimespan Duration,
        FTimespan Period, TOptional<FTimespan> UntilPulse = {});
    void VisitStatuses(const UMythicCombatComponent &System, TFunctionRef<void(const FMythicTimedStatus &)> Visit) const;
    bool ReadStatus(const UMythicCombatComponent &System, FHandle Handle, FMythicTimedStatus &Out) const;
    bool RemoveStatus(const UMythicCombatComponent &System, FHandle Handle);
    /** Whether a pulse or an expiry on this body has come up and not been handled yet. */
    bool HasDueEffect(const UMythicCombatComponent &System, FTimespan Through) const;
    /** Keep an effect's tags and stat changes on a player. */
    FHandle Hold(UMythicCombatComponent &System, const FMythicHeldEffect &Effect);
    bool Holds(FHandle Handle) const { return Deliveries.Contains(Handle); }
    /** Whether replacing it with this effect would change nothing. */
    bool Matches(FHandle Handle, const FMythicHeldEffect &Effect) const;
    /** Suspend what the character keeps, because their body died or left Mass. */
    static void Pause(UMythicCombatComponent &System);
    /** Put it back once a body is on Mass again. Does nothing until then. */
    static void Resume(UMythicCombatComponent &System);
    /** World time when it ends, or zero once it is gone. */
    double EndsAt(FHandle Handle) const;
    static void Drop(const UWorld *World, FHandle &Handle);
    void VisitEffects(const UMythicCombatComponent &System, TFunctionRef<void(const FMythicPlayerEffect &)> Visit) const;
    /** Copy the timed buffs and recovery on a body, oldest first. False while a pulse is still waiting to be paid. */
    bool CaptureRunning(const UMythicCombatComponent &System, TArray<FMythicRunningEffect> &Out) const;
    void ClearRunning(const UMythicCombatComponent &System);
    /** Whether the asset still accepts the stored amounts. */
    static bool CanContinue(const FMythicRunningEffect &Saved);
    /** Pick one up after time away. Pulses that came up meanwhile are paid at once. */
    bool Continue(UMythicCombatComponent &System, const FMythicRunningEffect &Saved, FTimespan Away);
    /** A timed bonus from this asset, such as one a save brought back for a rune. */
    FHandle FindTimed(const UMythicCombatComponent &System, const UMythicEffect &Effect, const UObject &From) const;
    /** End every timed bonus from this asset. Healing it already started goes on. */
    void DropTimed(const UMythicCombatComponent &System, const UObject &From);
    /** Without everything, only healing and food over time stop. */
    void Cancel(FMassEntityHandle Entity, bool bEverything);
    /** A restored world brings its own clock and conditions. What each character keeps is unaffected. */
    void CancelBodies();
    void Drain();
    void Stop();
};
