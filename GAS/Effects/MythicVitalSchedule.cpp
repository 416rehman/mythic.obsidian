#include "MythicVitalSchedule.h"

#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
enum ECapture : int32 { Strength, Rank, CaptureCount };

float Stacked(const UGameplayEffect &Effect, float Amount, int32 Count) {
    return Effect.bFactorInStackCount ? Amount * Count : Amount;
}
}

FMythicStatusKey::FMythicStatusKey(const FMythicEntityId &Id, const AActor *Actor, const UObject *Status)
    : Entity(Id), Local(Id.IsValid() ? nullptr : Actor), Definition(Status) {}

int32 FMythicVitalSchedule::Define(const UGameplayEffect &Definition, int32 Captures) {
    if (const auto *Index = Indices.Find(&Definition)) return *Index;
    const int32 Index = Effects.Define(MythicEffectTranslation::LifetimeOf(Definition), Captures);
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
    const int32 Index = Define(*Grant.Definition, CaptureCount);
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

    Deliveries.Add(Event.Effect.Handle, FDelivery{&Life, Context, SourceTags, &System, {}});
    if (Event.Change == EEffectChange::Applied) ChangeTags(Life, System, *Grant.Definition, 1);
    Drain();
    return true;
}

UMythicLifeComponent *FMythicVitalSchedule::StatusBody(const UAbilitySystemComponent &System) {
    auto *Life = UMythicLifeComponent::FindHealthComponent(System.GetAvatarActor());
    return IsValid(Life) && Life->AbilitySystemComponent == &System && Life->PlayerValuesEntity.IsSet() ? Life : nullptr;
}

TSharedPtr<FMythicVitalSchedule> FMythicVitalSchedule::ForStatus(const UAbilitySystemComponent &System, bool bCreate) {
    if (!System.IsOwnerActorAuthoritative() || !StatusBody(System)) return {};
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(System.GetWorld());
    if (!Living) return {};
    if (bCreate) return Living->VitalEffects();
    return Living->FindVitalEffects();
}

namespace {
FMythicStatusKey StatusKey(const FGameplayEffectSpec &Spec) {
    const auto &Handle = Spec.GetContext();
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
    return {Context ? Context->StatusSource : FMythicEntityId{}, Handle.GetOriginalInstigator(), Handle.GetSourceObject()};
}
}

UE::MassAbilities::FParticipant FMythicVitalSchedule::AcquireSource(const FMythicStatusKey &Key) {
    auto &Entry = Sources.FindOrAdd(Key);
    if (!Entry.Groups) {
        ++Generation;
        if (!Generation) ++Generation;
        Entry.Generation = Generation;
    }
    ++Entry.Groups;
    // Mass body numbers start at one and grow up. A source can survive the loss of its body.
    return {MAX_uint32 - uint32(Sources.FindId(Key).AsInteger()), Entry.Generation};
}

void FMythicVitalSchedule::ReleaseSource(UE::MassAbilities::FParticipant From) {
    const auto Slot = FSetElementId::FromInteger(int32(MAX_uint32 - From.Number));
    auto &Entry = Sources.Get(Slot);
    check(Entry.Value.Generation == From.Generation && Entry.Value.Groups > 0);
    if (--Entry.Value.Groups == 0) Sources.Remove(Entry.Key);
}

FGameplayEffectSpecHandle FMythicVitalSchedule::FindStack(const UAbilitySystemComponent &System, const FGameplayEffectSpec &Spec) const {
    const auto *Life = StatusBody(System);
    const auto *Index = Indices.Find(Spec.Def.Get());
    if (!Life || !Index) return {};
    const auto Target = MythicMassCombat::Participant(Life->PlayerValuesEntity);
    auto Source = Target;
    if (Spec.Def->GetStackingType() == EGameplayEffectStackingType::AggregateBySource) {
        const auto Id = Sources.FindId(StatusKey(Spec));
        if (!Id.IsValidId()) return {};
        Source = {MAX_uint32 - uint32(Id.AsInteger()), Sources.Get(Id).Value.Generation};
    }
    const auto Handle = Effects.FindGroup({*Index, Source, Target});
    const auto *Delivery = Deliveries.Find(Handle);
    return Delivery ? Delivery->Status : FGameplayEffectSpecHandle{};
}

bool FMythicVitalSchedule::Describe(FHandle Handle, FMythicTimedStatus &Out) const {
    const auto *Active = Effects.Read(Handle, Out.Phase);
    if (!Active) return false;
    const auto &Delivery = Deliveries.FindChecked(Handle);
    if (!Delivery.Status.IsValid()) return false;
    Out.Handle = Handle;
    Out.Spec = Delivery.Status;
    Out.bInhibited = !Active->Inhibition.IsActive();
    return true;
}

void FMythicVitalSchedule::VisitStatuses(const UAbilitySystemComponent &System,
        TFunctionRef<void(const FMythicTimedStatus &)> Visit) const {
    if (const auto *Life = StatusBody(System)) {
        Effects.Visit(MythicMassCombat::Participant(Life->PlayerValuesEntity), [&](const auto &Active) {
            FMythicTimedStatus Status;
            if (Describe(Active.Handle, Status)) Visit(Status);
        });
    }
}

bool FMythicVitalSchedule::ReadStatus(const UAbilitySystemComponent &System, FHandle Handle, FMythicTimedStatus &Out) const {
    const auto *Life = StatusBody(System);
    return Life && Effects.Recipient(Handle) == MythicMassCombat::Participant(Life->PlayerValuesEntity)
        && Describe(Handle, Out);
}

bool FMythicVitalSchedule::RemoveStatus(const UAbilitySystemComponent &System, FHandle Handle) {
    FMythicTimedStatus Status;
    if (!ReadStatus(System, Handle, Status)) return false;
    Remove(Handle);
    Schedule();
    return true;
}

bool FMythicVitalSchedule::HasDueStatus(const UAbilitySystemComponent &System, FTimespan Through) const {
    if (Effects.NextDeadline() > Through) return false;
    bool bDue = false;
    VisitStatuses(System, [&](const auto &Status) {
        bDue |= Status.Phase.Ends <= Through || (!Status.bInhibited && Status.Phase.NextPulse <= Through);
    });
    return bDue;
}

bool FMythicVitalSchedule::ApplyStatus(UMythicAbilitySystemComponent &System, const FGameplayEffectSpecHandle &Payload,
        FTimespan Duration, FTimespan Period, TOptional<FTimespan> UntilPulse) {
    using namespace UE::MassAbilities;
    if (bStopped || !Payload.IsValid() || !Payload.Data->Def || Period.GetTicks() < 0) return false;
    const auto Stacking = Payload.Data->Def->GetStackingType();
    if (Stacking != EGameplayEffectStackingType::AggregateBySource
        && (Stacking != EGameplayEffectStackingType::AggregateByTarget || Period.GetTicks())) return false;
    auto *Life = StatusBody(System);
    if (!Life || Life->IsDead()) return false;
    auto &Spec = *Payload.Data;
    const int32 Index = Define(*Spec.Def, 0);
    if (Index == INDEX_NONE) return false;
    const auto Target = MythicMassCombat::Participant(Life->PlayerValuesEntity);
    if (UntilPulse) Drain();
    if (bStopped || !IsValid(&System) || StatusBody(System) != Life || Life->IsDead() || !Life->FindPlayerValues()
        || MythicMassCombat::Participant(Life->PlayerValuesEntity) != Target) return false;
    // A target-wide stack keeps its latest attacker in the payload without allocating a source slot.
    const bool bBySource = Stacking == EGameplayEffectStackingType::AggregateBySource;
    const auto Source = bBySource ? AcquireSource(StatusKey(Spec)) : Target;
    const auto Lifetime = UntilPulse ? FTimespan::FromSeconds(Spec.GetDuration()) : Duration;
    const FEffectSpec Request{Index, Source, Target, 0, Lifetime, Period, Spec.GetStackCount()};
    FHandle Handle;
    bool bNew = true;
    if (UntilPulse) {
        Handle = Effects.Resume(Request, Duration, *UntilPulse);
    } else {
        FEffectEvent Event;
        const auto Result = Effects.Apply(Request, Event);
        if (Result == EApplyResult::Cleared) Release(Event.Effect);
        if (Result == EApplyResult::Accepted) {
            Handle = Event.Effect.Handle;
            bNew = Event.Change == EEffectChange::Applied;
            Spec.SetStackCount(Event.Effect.Spec.Stacks);
        }
    }
    if (bBySource && (!Handle.IsValid() || !bNew)) ReleaseSource(Source);
    if (!Handle.IsValid()) {
        Schedule();
        return false;
    }
    Deliveries.Add(Handle, FDelivery{Life, {}, {}, &System, Payload, Spec.GetLevel()});
    ChangeTags(*Life, System, *Spec.Def, bNew ? 1 : 0, &Spec);
    if (Period.IsZero() && Holds(Handle)) System.SetEffectModifiers(Handle, *Spec.Def, Spec.GetLevel(), Spec.GetStackCount());
    if (!bNew && IsValid(Life) && Life->GetOwner()) {
        if (auto *Display = Life->GetOwner()->FindComponentByClass<UMythicEntityPresentationComponent>()) {
            Display->RequestAuthorityStatusRefresh();
        }
    }
    Schedule();
    return true;
}

UE::MassAbilities::FEffectHandle FMythicVitalSchedule::Hold(UMythicAbilitySystemComponent &System, const UGameplayEffect &Effect,
        FTimespan Duration) {
    using namespace UE::MassAbilities;
    auto *Life = StatusBody(System);
    const int32 Index = Life ? Define(Effect, 0) : INDEX_NONE;
    if (Index == INDEX_NONE) return {};
    const auto Self = MythicMassCombat::Participant(Life->PlayerValuesEntity);
    if (!Duration.IsZero()) Drain();
    if (bStopped || !IsValid(&System) || StatusBody(System) != Life || Life->IsDead()
        || MythicMassCombat::Participant(Life->PlayerValuesEntity) != Self) return {};
    const FEffectSpec Spec{Index, Self, Self, 0, Duration};
    FEffectEvent Event;
    if (Effects.Apply(Spec, Event) != EApplyResult::Accepted) return {};
    const auto Handle = Event.Effect.Handle;
    const float Level = Deliveries.Add(Handle, FDelivery{Life, {}, {}, &System}).Level;
    if (Event.Change == EEffectChange::Applied) ChangeTags(*Life, System, Effect, 1);
    // A tag or stat listener can take the player out of play.
    if (Holds(Handle)) System.SetEffectModifiers(Handle, Effect, Level, Event.Effect.Spec.Stacks);
    Schedule();
    return Holds(Handle) ? Handle : FHandle{};
}

double FMythicVitalSchedule::EndsAt(FHandle Handle) const {
    UE::MassAbilities::FEffectPhase Phase;
    return Effects.Read(Handle, Phase) ? Phase.Ends.GetTotalSeconds() : 0.;
}

void FMythicVitalSchedule::Drop(const UWorld *World, FHandle &Handle) {
    const auto Retiring = Handle;
    Handle = {};
    if (!Retiring.IsValid()) return;
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (const auto Clock = Living ? Living->FindVitalEffects() : nullptr) {
        Clock->Remove(Retiring);
        Clock->Schedule();
    }
}

void FMythicVitalSchedule::VisitEffects(const UAbilitySystemComponent &System,
        TFunctionRef<void(const FMythicPlayerEffect &)> Visit) const {
    const auto *Life = StatusBody(System);
    if (!Life) return;
    const double Now = UMythicClockSubsystem::Now(*System.GetWorld());
    Effects.Visit(MythicMassCombat::Participant(Life->PlayerValuesEntity), [&](const auto &Active) {
        const auto &Delivery = Deliveries.FindChecked(Active.Handle);
        const auto &Status = Delivery.Status;
        const bool bTimed = !Active.Spec.Duration.IsZero();
        Visit({Active.Handle, Definitions[Active.Spec.Definition].Get(),
            Status.IsValid() ? Status.Data->GetContext() : Delivery.Context, Delivery.Level, Active.Spec.Stacks,
            bTimed ? FMath::Max(0., EndsAt(Active.Handle) - Now) : -1.});
    });
}

void FMythicVitalSchedule::Execute(const UE::MassAbilities::FActiveEffect &Active) {
    const auto &Delivery = Deliveries.FindChecked(Active.Handle);
    auto *Life = Delivery.Body.Get();
    auto *System = Delivery.Recipient.Get();
    if (!Life || !IsValid(System) || Life->AbilitySystemComponent != System || System->GetAvatarActor() != Life->GetOwner()
        || MythicMassCombat::Participant(Life->PlayerValuesEntity) != Active.Spec.Target || !Life->FindPlayerValues()
        || Life->IsDead() || (Life->IsDowned() && !Delivery.Status.IsValid())) {
        Remove(Active.Handle);
        return;
    }

    // An event can consume another item, cancel this group or detach the player. Copy captures before dispatch.
    if (const auto Payload = Delivery.Status; Payload.IsValid()) {
        UMythicStatusRegistry::RefreshSource(*Payload.Data, *System->GetWorld());
        System->PayStatusDamage(*Payload.Data);
        return;
    }
    const auto Values = Effects.Captures(Active.Handle);
    FMythicVitalEffect Pulse;
    Pulse.Definition = Definitions[Active.Spec.Definition].Get();
    Pulse.bHeal = Pulse.Definition->Modifiers[0].Attribute == UMythicAttributeSet_Life::GetHealingAttribute();
    Pulse.Amount = Stacked(*Pulse.Definition, Values[Strength], Active.Spec.Stacks);
    Pulse.Level = Values[Rank];
    Pulse.Deliver(System, Life, Delivery.Context, Delivery.SourceTags);
}

void FMythicVitalSchedule::ChangeTags(UMythicLifeComponent &Life, UMythicAbilitySystemComponent &System,
        const UGameplayEffect &Effect, int32 Delta, const FGameplayEffectSpec *Spec) const {
    const auto &Tags = Effect.GetGrantedTags();
    Life.ChangeTimedTags(Tags, Delta, *this, Spec);
    if (Delta > 0) System.AddLooseGameplayTags(Tags, Delta, EGameplayTagReplicationState::SimulatedTagOnly);
    else if (Delta < 0) System.RemoveLooseGameplayTags(Tags, -Delta, EGameplayTagReplicationState::SimulatedTagOnly);
}

void FMythicVitalSchedule::Release(const UE::MassAbilities::FActiveEffect &Active) {
    auto Delivery = Deliveries.FindAndRemoveChecked(Active.Handle);
    const auto &Effect = *Definitions[Active.Spec.Definition].Get();
    if (Delivery.Status.IsValid() && Effect.GetStackingType() == EGameplayEffectStackingType::AggregateBySource) {
        ReleaseSource(Active.Spec.Source);
    }
    if (auto *System = Delivery.Recipient.Get(); System && Active.Inhibition.IsActive()) {
        if (Active.Spec.Period.IsZero()) System->SetEffectModifiers(Active.Handle, Effect, Delivery.Level, 0);
        if (auto *Life = Delivery.Body.Get()) ChangeTags(*Life, *System, Effect, -1, Delivery.Status.Data.Get());
        else System->RemoveLooseGameplayTags(Effect.GetGrantedTags(), 1, EGameplayTagReplicationState::SimulatedTagOnly);
    }
}

void FMythicVitalSchedule::Remove(FHandle Handle) {
    UE::MassAbilities::FEffectEvent Event;
    if (Effects.Remove(Handle, Event)) Release(Event.Effect);
}

void FMythicVitalSchedule::Cancel(FMassEntityHandle Entity, bool bEverything) {
    TArray<FHandle, TInlineAllocator<4>> Pending;
    Effects.Visit(MythicMassCombat::Participant(Entity), [&](const auto &Active) {
        const bool bRecovery = !Active.Spec.Period.IsZero() && !Deliveries.FindChecked(Active.Handle).Status.IsValid();
        if (bEverything || bRecovery) Pending.Add(Active.Handle);
    });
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
