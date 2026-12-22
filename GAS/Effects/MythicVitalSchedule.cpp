#include "MythicVitalSchedule.h"

#include "Algo/Compare.h"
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

const float *NothingSupplied(FGameplayTag) { return nullptr; }
}

FMythicHeldEffect::FMythicHeldEffect(const UGameplayEffect &Effect, FTimespan Lifetime) : Definition(&Effect), Duration(Lifetime) {
    ensureMsgf(MythicEffectTranslation::ReadAmounts(Effect, Level, NothingSupplied, Amounts),
        TEXT("%s has an amount that only its source can supply"), *Effect.GetName());
}

TOptional<FMythicHeldEffect> FMythicHeldEffect::Bind(const UGameplayEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> Supplied, bool bUntilDropped) {
    if (!FMath::IsFinite(Level) || Level <= 0.f) return {};
    FTimespan Duration = FTimespan::Zero();
    if (!bUntilDropped && Effect.DurationPolicy == EGameplayEffectDurationType::HasDuration) {
        float Seconds;
        if (!MythicEffectTranslation::ReadAmount(Effect.DurationMagnitude, Level, Supplied, Seconds)) return {};
        const bool bTimed = Seconds != FGameplayEffectConstants::INFINITE_DURATION;
        if (bTimed && (Seconds <= 0.f || !FMassAbilityAmount::ReadTime(Seconds, Duration) || Duration.IsZero())) return {};
    }
    FMythicHeldEffect Held;
    if (!MythicEffectTranslation::UnsupportedHold(Effect, Duration.IsZero()).IsEmpty()
        || !MythicEffectTranslation::ReadAmounts(Effect, Level, Supplied, Held.Amounts)) return {};
    Held.Definition = &Effect;
    Held.Level = Level;
    Held.Duration = Duration;
    return Held;
}

FMythicStatusKey::FMythicStatusKey(const FMythicEntityId &Id, const AActor *Actor, const UObject *Status)
    : Entity(Id), Local(Id.IsValid() ? nullptr : Actor), Definition(Status) {}

int32 FMythicVitalSchedule::Define(const UGameplayEffect &Definition, int32 Captures, bool bUntilDropped) {
    if (const auto *Index = Indices.Find({&Definition, bUntilDropped})) return *Index;
    const auto Policy = bUntilDropped ? UE::MassAbilities::FEffectPolicy{UE::MassAbilities::ELifetime::Infinite}
        : MythicEffectTranslation::LifetimeOf(Definition);
    const int32 Index = Effects.Define(Policy, Captures);
    if (Index != INDEX_NONE) {
        Indices.Add({&Definition, bUntilDropped}, Index);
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

UMythicLifeComponent *FMythicVitalSchedule::PresentBody(const UMythicAbilitySystemComponent &System) {
    // A corpse stays on Mass for a while, but its stats are already unbound.
    return System.BoundStats.IsValid() ? StatusBody(System) : nullptr;
}

TSharedPtr<FMythicVitalSchedule> FMythicVitalSchedule::ForStatus(const UAbilitySystemComponent &System, bool bCreate) {
    if (!System.IsOwnerActorAuthoritative() || !StatusBody(System)) return {};
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(System.GetWorld());
    if (!Living) return {};
    if (bCreate) return Living->VitalEffects();
    return Living->FindVitalEffects();
}

TSharedPtr<FMythicVitalSchedule> FMythicVitalSchedule::ForPlayer(const UAbilitySystemComponent &System) {
    auto *Living = System.IsOwnerActorAuthoritative() ? UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(System.GetWorld()) : nullptr;
    return Living ? Living->VitalEffects().ToSharedPtr() : nullptr;
}

FMythicStatusKey FMythicVitalSchedule::CharacterKey(const UAbilitySystemComponent &System) {
    return {{}, System.GetOwnerActor(), nullptr};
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

UE::MassAbilities::FParticipant FMythicVitalSchedule::FindSource(const FMythicStatusKey &Key) const {
    const auto Id = Sources.FindId(Key);
    if (!Id.IsValidId()) return {};
    return {MAX_uint32 - uint32(Id.AsInteger()), Sources.Get(Id).Value.Generation};
}

FGameplayEffectSpecHandle FMythicVitalSchedule::FindStack(const UAbilitySystemComponent &System, const FGameplayEffectSpec &Spec) const {
    const auto *Life = StatusBody(System);
    const auto *Index = Indices.Find({Spec.Def.Get(), false});
    if (!Life || !Index) return {};
    const auto Target = MythicMassCombat::Participant(Life->PlayerValuesEntity);
    auto Source = Target;
    if (Spec.Def->GetStackingType() == EGameplayEffectStackingType::AggregateBySource) {
        Source = FindSource(StatusKey(Spec));
        if (!Source.IsValid()) return {};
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
    TArray<float, TInlineAllocator<4>> Amounts;
    if (!MythicEffectTranslation::ReadAmounts(*Spec.Def, Spec.GetLevel(),
            [&](FGameplayTag Tag) { return Spec.SetByCallerTagMagnitudes.Find(Tag); }, Amounts)) return false;
    const int32 Index = Define(*Spec.Def, Amounts.Num());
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
        Handle = Effects.Resume(Request, Duration, *UntilPulse, {}, Amounts);
    } else {
        FEffectEvent Event;
        const auto Result = Effects.Apply(Request, Event, false, Amounts);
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
    PublishModifiers(Handle);
    if (!bNew && IsValid(Life) && Life->GetOwner()) {
        if (auto *Display = Life->GetOwner()->FindComponentByClass<UMythicEntityPresentationComponent>()) {
            Display->RequestAuthorityStatusRefresh();
        }
    }
    Schedule();
    return true;
}

UE::MassAbilities::FEffectHandle FMythicVitalSchedule::Hold(UMythicAbilitySystemComponent &System, const FMythicHeldEffect &Effect) {
    using namespace UE::MassAbilities;
    const bool bKept = Effect.Duration.IsZero();
    if (bStopped || !Effect.Definition || Effect.Amounts.Num() != Effect.Definition->Modifiers.Num()) return {};
    const int32 Index = Define(*Effect.Definition, Effect.Amounts.Num(), bKept);
    if (Index == INDEX_NONE) return {};
    if (!bKept) Drain();
    if (bStopped || !IsValid(&System) || !System.GetOwnerActor()) return {};
    auto *Life = bKept ? PresentBody(System) : StatusBody(System);
    if (!bKept && (!Life || Life->IsDead())) return {};

    const auto Target = bKept ? AcquireSource(CharacterKey(System)) : MythicMassCombat::Participant(Life->PlayerValuesEntity);
    const bool bPaused = bKept && !Life;
    FEffectEvent Event;
    const auto Result = Effects.Apply({Index, Target, Target, 0, Effect.Duration}, Event, bPaused, Effect.Amounts);
    if (Result == EApplyResult::Cleared) Release(Event.Effect);
    if (Result != EApplyResult::Accepted) {
        if (bKept) ReleaseSource(Target);
        Schedule();
        return {};
    }
    const auto Handle = Event.Effect.Handle;
    Deliveries.Add(Handle, FDelivery{Life, Effect.Context, {}, &System, {}, Effect.Level, bKept});
    if (Event.Change != EEffectChange::Applied) PublishModifiers(Handle);
    else if (!bPaused) Show(Handle);
    Schedule();
    // A tag or stat listener can drop the effect or take the player out of play.
    return Holds(Handle) ? Handle : FHandle{};
}

bool FMythicVitalSchedule::Matches(FHandle Handle, const FMythicHeldEffect &Effect) const {
    UE::MassAbilities::FEffectPhase Phase;
    const auto *Active = Effects.Read(Handle, Phase);
    return Active && Deliveries.FindChecked(Handle).bKept && Effect.Duration.IsZero()
        && Definitions[Active->Spec.Definition].Get() == Effect.Definition
        && Algo::Compare(Effects.Captures(Handle), Effect.Amounts);
}

void FMythicVitalSchedule::Pause(UMythicAbilitySystemComponent &System) {
    const auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(System.GetWorld());
    if (const auto Clock = Living ? Living->FindVitalEffects() : nullptr) Clock->SetPaused(System, true);
}

void FMythicVitalSchedule::Resume(UMythicAbilitySystemComponent &System) {
    const auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(System.GetWorld());
    if (const auto Clock = Living ? Living->FindVitalEffects() : nullptr) Clock->SetPaused(System, false);
}

void FMythicVitalSchedule::SetPaused(UMythicAbilitySystemComponent &System, bool bPaused) {
    using namespace UE::MassAbilities;
    TArray<FHandle, TInlineAllocator<8>> Kept;
    Effects.Visit(FindSource(CharacterKey(System)), [&](const auto &Active) { Kept.Add(Active.Handle); });
    for (const auto Handle : Kept) {
        // A listener on one effect can drop another or move the player again.
        auto *Life = PresentBody(System);
        if (bPaused == (Life != nullptr)) return;
        FEffectEvent Event;
        if (Effects.Inhibit(Handle, EInhibitReason::Requirements, bPaused, Event) != EInhibitResult::Changed) continue;
        auto &Delivery = Deliveries.FindChecked(Handle);
        if (bPaused) {
            Hide(Event.Effect, FDelivery(Delivery));
        } else {
            Delivery.Body = Life;
            Show(Handle);
        }
    }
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
    if (!Life || !System.GetWorld()) return;
    const double Now = UMythicClockSubsystem::Now(*System.GetWorld());
    const auto Describe = [&](const UE::MassAbilities::FActiveEffect &Active) {
        if (!Active.Inhibition.IsActive()) return;
        const auto &Delivery = Deliveries.FindChecked(Active.Handle);
        const auto &Status = Delivery.Status;
        Visit({Active.Handle, Definitions[Active.Spec.Definition].Get(),
            Status.IsValid() ? Status.Data->GetContext() : Delivery.Context, Delivery.Level, Active.Spec.Stacks,
            Active.Spec.Duration.IsZero() ? -1. : FMath::Max(0., EndsAt(Active.Handle) - Now)});
    };
    Effects.Visit(MythicMassCombat::Participant(Life->PlayerValuesEntity), Describe);
    Effects.Visit(FindSource(CharacterKey(System)), Describe);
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

void FMythicVitalSchedule::PublishModifiers(FHandle Handle) {
    UE::MassAbilities::FEffectPhase Phase;
    const auto *Active = Effects.Read(Handle, Phase);
    if (!Active || !Active->Inhibition.IsActive() || !Active->Spec.Period.IsZero()) return;
    if (auto *System = Deliveries.FindChecked(Handle).Recipient.Get()) {
        System->SetEffectModifiers(Handle, *Definitions[Active->Spec.Definition], Effects.Captures(Handle), Active->Spec.Stacks);
    }
}

void FMythicVitalSchedule::Show(FHandle Handle) {
    UE::MassAbilities::FEffectPhase Phase;
    const auto &Effect = *Definitions[Effects.Read(Handle, Phase)->Spec.Definition];
    const auto &Delivery = Deliveries.FindChecked(Handle);
    auto *Life = Delivery.Body.Get();
    auto *System = Delivery.Recipient.Get();
    if (Life && System) ChangeTags(*Life, *System, Effect, 1);
    // A tag listener can end the effect or take the player out of play.
    PublishModifiers(Handle);
}

void FMythicVitalSchedule::Hide(const UE::MassAbilities::FActiveEffect &Active, const FDelivery &Delivery) {
    auto *System = Delivery.Recipient.Get();
    if (!System) return;
    const auto &Effect = *Definitions[Active.Spec.Definition];
    if (Active.Spec.Period.IsZero()) System->SetEffectModifiers(Active.Handle, Effect, {}, 0);
    if (auto *Life = Delivery.Body.Get()) ChangeTags(*Life, *System, Effect, -1, Delivery.Status.Data.Get());
    else System->RemoveLooseGameplayTags(Effect.GetGrantedTags(), 1, EGameplayTagReplicationState::SimulatedTagOnly);
}

void FMythicVitalSchedule::Release(const UE::MassAbilities::FActiveEffect &Active) {
    const auto Delivery = Deliveries.FindAndRemoveChecked(Active.Handle);
    const auto &Effect = *Definitions[Active.Spec.Definition];
    if (Delivery.Status.IsValid()) {
        if (Effect.GetStackingType() == EGameplayEffectStackingType::AggregateBySource) ReleaseSource(Active.Spec.Source);
    } else if (Delivery.bKept) {
        ReleaseSource(Active.Spec.Target);
    }
    if (Active.Inhibition.IsActive()) Hide(Active, Delivery);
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

void FMythicVitalSchedule::CancelBodies() {
    TArray<FHandle> Pending;
    for (const auto &[Handle, Delivery] : Deliveries) {
        if (!Delivery.bKept) Pending.Add(Handle);
    }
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
        if (Through < Effects.GetTime()) Effects.Rewind(Through);
        UE::MassAbilities::FEffectEvent Event;
        while (Effects.Poll(Through, Event)) {
            switch (Event.Change) {
            case UE::MassAbilities::EEffectChange::Executed: Execute(Event.Effect); break;
            case UE::MassAbilities::EEffectChange::Expired: Release(Event.Effect); break;
            case UE::MassAbilities::EEffectChange::Reduced: PublishModifiers(Event.Effect.Handle); break;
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
