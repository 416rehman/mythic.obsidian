#include "MythicVitalSchedule.h"

#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
enum ECapture : int32 { Strength, Rank, CaptureCount };

float Stacked(const UGameplayEffect &Effect, float Amount, int32 Count) {
    return Effect.bFactorInStackCount ? Amount * Count : Amount;
}
}

int32 FMythicVitalSchedule::Define(const UGameplayEffect &Definition) {
    if (const auto *Index = Indices.Find(&Definition)) return *Index;
    const int32 Index = Effects.Define(MythicEffectTranslation::LifetimeOf(Definition), CaptureCount);
    if (Index != INDEX_NONE) {
        Indices.Add(&Definition, Index);
        Definitions.Emplace(&Definition);
    }
    return Index;
}

TOptional<bool> FMythicVitalSchedule::Apply(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System,
        const FMythicVitalEffect &Grant, const FGameplayEffectContextHandle &Context, const FGameplayTagContainer &SourceTags,
        const FGameplayEffectSpec *QuerySpec) {
    using namespace UE::MassAbilities;
    const auto Entity = Life.PlayerValuesEntity;
    if (!Entity.IsSet()) return {};
    const int32 Index = Define(*Grant.Definition);
    if (Index == INDEX_NONE) return {};

    Drain();
    if (bStopped || !IsValid(&System)) return false;
    if (!System.GameplayEffectApplicationQueries.IsEmpty()) {
        if (!QuerySpec) return false;
        for (const auto &Query : System.GameplayEffectApplicationQueries) {
            if (!Query.Execute(System.GetActiveGameplayEffects(), *QuerySpec)) return false;
        }
    }
    if (bStopped || !IsValid(&System) || !IsValid(&Life) || Life.PlayerValuesEntity != Entity || !Life.FindPlayerValues()
        || Life.IsDead() || Life.IsDowned() || Life.AbilitySystemComponent != &System
        || System.GetAvatarActor() != Life.GetOwner()) return false;

    const auto Self = MythicMassCombat::Participant(Entity);
    const FEffectSpec Spec{Index, Self, Self, 0, Grant.Duration, Grant.Period};
    const float Captured[CaptureCount] = {Grant.Amount, Grant.Level};
    FEffectEvent Event;
    const auto Result = Effects.Apply(Spec, Event, false, Captured, [&](int32 Count) {
        return FMath::IsFinite(Stacked(*Grant.Definition, Grant.Amount, Count));
    });
    if (Result == EApplyResult::Cleared) Release(Event.Effect);
    if (Result != EApplyResult::Accepted) {
        Schedule();
        return false;
    }

    Deliveries.Add(Event.Effect.Handle, FDelivery{&Life, Context, SourceTags});
    if (Event.Change == EEffectChange::Applied) {
        System.AddLooseGameplayTags(Grant.Definition->GetGrantedTags(), 1, EGameplayTagReplicationState::CountToOwner);
    }
    Drain();
    return true;
}

void FMythicVitalSchedule::Execute(const UE::MassAbilities::FActiveEffect &Active) {
    const auto &Delivery = Deliveries.FindChecked(Active.Handle);
    auto *Life = Delivery.Body.Get();
    auto *System = Cast<UMythicAbilitySystemComponent>(Delivery.Context.GetOriginalInstigatorAbilitySystemComponent());
    if (!Life || !IsValid(System) || Life->AbilitySystemComponent != System || System->GetAvatarActor() != Life->GetOwner()
        || MythicMassCombat::Participant(Life->PlayerValuesEntity) != Active.Spec.Target || !Life->FindPlayerValues()
        || Life->IsDead() || Life->IsDowned()) {
        Remove(Active.Handle);
        return;
    }

    // An event can consume another item, cancel this group or detach the player. Copy captures before dispatch.
    const auto Values = Effects.Captures(Active.Handle);
    FMythicVitalEffect Pulse;
    Pulse.Definition = Definitions[Active.Spec.Definition].Get();
    Pulse.bHeal = Pulse.Definition->Modifiers[0].Attribute == UMythicAttributeSet_Life::GetHealingAttribute();
    Pulse.Amount = Stacked(*Pulse.Definition, Values[Strength], Active.Spec.Stacks);
    Pulse.Level = Values[Rank];
    Pulse.Deliver(System, Life, Delivery.Context, Delivery.SourceTags);
}

void FMythicVitalSchedule::Release(const UE::MassAbilities::FActiveEffect &Active) {
    auto Delivery = Deliveries.FindAndRemoveChecked(Active.Handle);
    auto *System = Delivery.Context.GetOriginalInstigatorAbilitySystemComponent();
    if (IsValid(System)) {
        System->RemoveLooseGameplayTags(Definitions[Active.Spec.Definition]->GetGrantedTags(), 1, EGameplayTagReplicationState::CountToOwner);
    }
}

void FMythicVitalSchedule::Remove(FHandle Handle) {
    UE::MassAbilities::FEffectEvent Event;
    if (Effects.Remove(Handle, Event)) Release(Event.Effect);
}

void FMythicVitalSchedule::Cancel(FMassEntityHandle Entity) {
    TArray<FHandle, TInlineAllocator<4>> Pending;
    Effects.Visit(MythicMassCombat::Participant(Entity), [&](const auto &Active) { Pending.Add(Active.Handle); });
    for (const auto Handle : Pending) Remove(Handle);
    Schedule();
}

void FMythicVitalSchedule::Stop() {
    bStopped = true;
    if (WakeHandle) Clock.Cancel(WakeHandle);
    WakeHandle = 0;
    TArray<FHandle> Pending;
    Deliveries.GenerateKeyArray(Pending);
    for (const auto Handle : Pending) Remove(Handle);
}

void FMythicVitalSchedule::Drain() {
    if (bAdvancing || bStopped) return;
    {
        TGuardValue<bool> Guard(bAdvancing, true);
        // A nested application during catch-up belongs to the pulse that triggered it.
        const FTimespan Through(FMath::RoundToInt64(Clock.GetWorldTime() * ETimespan::TicksPerSecond));
        UE::MassAbilities::FEffectEvent Event;
        while (Effects.Poll(Through, Event)) {
            switch (Event.Change) {
            case UE::MassAbilities::EEffectChange::Executed: Execute(Event.Effect); break;
            case UE::MassAbilities::EEffectChange::Expired: Release(Event.Effect); break;
            default: break;
            }
        }
    }
    Schedule();
}

void FMythicVitalSchedule::Wake() {
    WakeHandle = 0;
    Drain();
}

void FMythicVitalSchedule::Schedule() {
    if (bStopped || bAdvancing) return;
    const auto Due = Effects.NextDeadline();
    if (WakeHandle && NextWake == Due) return;
    if (WakeHandle) Clock.Cancel(WakeHandle);
    NextWake = Due;
    WakeHandle = Due == FTimespan::MaxValue() ? 0
        : Clock.ScheduleAt(Due.GetTotalSeconds(), FSimpleDelegate::CreateSP(this, &FMythicVitalSchedule::Wake));
}
