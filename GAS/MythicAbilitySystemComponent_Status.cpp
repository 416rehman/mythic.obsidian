#include "GAS/MythicAbilitySystemComponent.h"

#include "AbilitySystemGlobals.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameplayEffect.h"
#include "TimerManager.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "MassAbilities/Timeline.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

struct UMythicAbilitySystemComponent::FStatusSchedule {
    struct FBinding {
        UE::MassAbilities::FEffectHandle Time;
        FMythicStatusKey Source;
        double Period;
    };

    UE::MassAbilities::FTimeline Timeline;
    TSparseMap<FActiveGameplayEffectHandle, FBinding> Groups;
    TMap<FMythicStatusKey, FActiveGameplayEffectHandle> BySource;
    bool bDraining = false;

    void Forget(FActiveGameplayEffectHandle Handle) {
        FBinding Group;
        if (!Groups.RemoveAndCopyValue(Handle, Group)) return;
        Timeline.Cancel(Group.Time);
        if (Group.Source.Definition != FObjectKey{} && BySource.FindRef(Group.Source) == Handle) BySource.Remove(Group.Source);
    }
};

const FActiveGameplayEffect *UMythicAbilitySystemComponent::FindSourceStatus(
        const UMythicStatusEffectDefinition &Definition, const FMythicEntityId &Source, const AActor *LocalSource) const {
    if (!StatusSchedule || (!Source.IsValid() && !LocalSource)) return nullptr;
    const auto *Handle = StatusSchedule->BySource.Find({Source, LocalSource, &Definition});
    return Handle ? GetActiveGameplayEffect(*Handle) : nullptr;
}

void UMythicAbilitySystemComponent::TrackStatusPulse(FActiveGameplayEffectHandle Handle, double Period, double FirstDelay, bool bExpiresNow) {
    auto *Effect = ActiveGameplayEffects.GetActiveGameplayEffect(Handle);
    auto *World = GetWorld();
    const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(World);
    if (!Effect || Effect->IsPendingRemove || !IsOwnerActorAuthoritative() || !Clock
        || Effect->GetDuration() <= 0.f || !Effect->Spec.Def
        || Effect->Spec.Def->GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack) return;
    if (!StatusSchedule) StatusSchedule = MakePimpl<FStatusSchedule>();
    auto &Schedule = *StatusSchedule;
    const auto Now = FTimespan::FromSeconds(Clock->GetWorldTime());
    const auto Ends = bExpiresNow ? Now : Now + FTimespan::FromSeconds(Effect->GetDuration());
    if (const auto *Current = Schedule.Groups.Find(Handle)) {
        if (!ensure(Schedule.Timeline.SetExpiry(Current->Time, Ends))) return;
    } else {
        auto &Binding = Schedule.Groups.Add(Handle);
        const auto Index = Schedule.Groups.FindId(Handle).AsInteger();
        const auto Next = Period > 0. ? Now + FTimespan::FromSeconds(FirstDelay) : FTimespan::MaxValue();
        Binding.Time = Schedule.Timeline.Resume(Index, {Ends, FTimespan::FromSeconds(Period), Next});
        if (!ensure(Binding.Time.IsValid())) {
            Schedule.Groups.Remove(Handle);
            return;
        }
        Binding.Period = Period;
        if (Effect->Spec.Def->GetStackingType() == EGameplayEffectStackingType::AggregateBySource) {
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Effect->Spec.GetContext());
            if (Context && (Context->StatusSource.IsValid() || Context->GetOriginalInstigator())) {
                Binding.Source = {Context->StatusSource, Context->GetOriginalInstigator(), Context->GetSourceObject()};
                Schedule.BySource.Add(Binding.Source, Handle);
            }
        }
        Effect->EventSet.OnEffectRemoved.AddUObject(this, &ThisClass::OnPulseRemoved, Handle);
    }

    // A GAS timer could remove the effect before its last pulse on a long frame.
    if (Effect->DurationHandle.IsValid()) World->GetTimerManager().ClearTimer(Effect->DurationHandle);
    ArmStatusDeadline();
}

float UMythicAbilitySystemComponent::ReadStatusRemaining(const FActiveGameplayEffect &Effect, float GameTime, uint64 *Order) const {
    const auto *Binding = StatusSchedule ? StatusSchedule->Groups.Find(Effect.Handle) : nullptr;
    UE::MassAbilities::FEffectPhase Phase;
    if (Binding && GetWorld() && StatusSchedule->Timeline.Read(Binding->Time, Phase)) {
        if (Order) *Order = Binding->Time.ApplicationOrder();
        return static_cast<float>(FMath::Max(0., Phase.Ends.GetTotalSeconds() - UMythicClockSubsystem::Now(*GetWorld())));
    }
    if (Order) *Order = GetTypeHash(Effect.Handle);
    return Effect.GetTimeRemaining(GameTime);
}

bool UMythicAbilitySystemComponent::CaptureStatusPhase(FActiveGameplayEffectHandle Handle, double Now,
        FMythicStatusSpill &Group, uint64 *Order) const {
    if (const auto *Binding = StatusSchedule ? StatusSchedule->Groups.Find(Handle) : nullptr) {
        UE::MassAbilities::FEffectPhase Phase;
        const auto At = FTimespan::FromSeconds(Now);
        if (!StatusSchedule->Timeline.Read(Binding->Time, Phase)
            || (Phase.NextPulse <= Phase.Ends && Phase.NextPulse <= At)) return false;
        if (Order) *Order = Binding->Time.ApplicationOrder();
        Group.Period = Binding->Period;
        Group.FirstPulse = FMath::Clamp((Phase.NextPulse - At).GetTotalSeconds(), 0., Group.Period);
        Group.Remaining = FMath::Max(0., (Phase.Ends - At).GetTotalSeconds());
        return true;
    }
    // Non-periodic definitions with custom expiration retain their own GAS policy.
    const auto *Effect = GetActiveGameplayEffect(Handle);
    return Effect && Effect->Spec.Def && Effect->Spec.Def->Period.GetValueAtLevel(Effect->Spec.GetLevel()) <= 0.f;
}

void UMythicAbilitySystemComponent::OnPulseRemoved(const FGameplayEffectRemovalInfo &, FActiveGameplayEffectHandle Handle) {
    StatusSchedule->Forget(Handle);
    ArmStatusDeadline();
}

void UMythicAbilitySystemComponent::ArmStatusDeadline() {
    if (StatusSchedule->bDraining) return;
    const auto Next = StatusSchedule->Timeline.NextDeadline();
    if (StatusDeadlineHandle && StatusDeadline == Next) return;
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) {
        if (StatusDeadlineHandle) Clock->Cancel(StatusDeadlineHandle);
        StatusDeadline = Next;
        StatusDeadlineHandle = Next == FTimespan::MaxValue() ? 0
            : Clock->ScheduleAt(Next.GetTotalSeconds(), FSimpleDelegate::CreateUObject(this, &ThisClass::ProcessStatusPulses));
    }
}

bool UMythicAbilitySystemComponent::HasDueStatus(double Now) const {
    const auto Through = FTimespan::FromSeconds(Now);
    if (StatusDeadlineHandle && StatusDeadline <= Through) return true;
    const auto Native = FMythicVitalSchedule::ForStatus(*this);
    return Native && Native->HasDueStatus(*this, Through);
}

bool UMythicAbilitySystemComponent::IsStatusPulseDue() const {
    const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    return Clock && IsOwnerActorAuthoritative() && !IsConditionTransitionActive()
        && HasDueStatus(Clock->GetWorldTime());
}

bool UMythicAbilitySystemComponent::ExecuteDueStatusPulses() {
    if (!IsStatusPulseDue()) return false;
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (auto Native = FMythicVitalSchedule::ForStatus(*this)) Native->Drain();
    if (IsValid(this) && IsValid(Clock) && StatusDeadlineHandle && StatusDeadline <= FTimespan::FromSeconds(Clock->GetWorldTime())) {
        Clock->Cancel(StatusDeadlineHandle);
        ProcessStatusPulses();
    }
    return true;
}

void UMythicAbilitySystemComponent::PayStatusDamage(FGameplayEffectSpec &Spec) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DirectStatusPayment);
    TGuardValue<bool> Applying(bApplyingCondition, true);
    FScopeCurrentGameplayEffectBeingApplied ApplyingEffect(&Spec, this);
    Spec.ModifiedAttributes.Reset();
    Spec.CapturedTargetTags.GetActorTags() = UMythicTagComponent::Read(this);
    UMythicDamageApplication::ExecuteTargetDamage(Spec, this, GAS_SETBYCALLER_STATUS_DAMAGE, nullptr);
}

void UMythicAbilitySystemComponent::ProcessStatusPulses() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicASC_ProcessStatusPulses);
    StatusDeadlineHandle = 0;
    if (!IsOwnerActorAuthoritative() || !GetWorld()) return;
    const auto Through = FTimespan::FromSeconds(UMythicClockSubsystem::Now(*GetWorld()));
    const auto *Game = GetWorld()->GetGameInstance();
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    auto &Schedule = *StatusSchedule;
    {
        TGuardValue<bool> Draining(Schedule.bDraining, true);
        TGuardValue<bool> Applying(bApplyingCondition, true);
        UE::MassAbilities::FDue Due;
        while (Schedule.Timeline.PopDue(Through, Due)) {
            const auto Id = FSetElementId::FromInteger(static_cast<int32>(Due.Payload));
            const auto &Group = Schedule.Groups.Get(Id);
            check(Group.Value.Time == Due.Effect);
            // A callback can remove the group and reuse its slot.
            const auto Handle = Group.Key;
            if (Due.bExpired) {
                Schedule.Forget(Handle);
                RemoveActiveGameplayEffect(Handle);
            } else if (auto *Effect = ActiveGameplayEffects.GetActiveGameplayEffect(Handle)) {
                if (Effect->bIsInhibited || Effect->IsPendingRemove) continue;
                auto &Spec = Effect->Spec;
                UMythicStatusRegistry::RefreshSource(Spec, *GetWorld());
                const auto *Source = Spec.GetContext().GetInstigatorAbilitySystemComponent();
                if (!Registry || !Registry->PaysDamageDirectly(Spec.Def.Get()) || OnPeriodicGameplayEffectExecuteDelegateOnSelf.IsBound()
                    || (Source && Source->OnPeriodicGameplayEffectExecuteDelegateOnTarget.IsBound())) {
                    ExecutePeriodicEffect(Handle);
                } else {
                    // A listener can consume the group during payment.
                    FScopedActiveGameplayEffectLock Lock(ActiveGameplayEffects);
                    PayStatusDamage(Spec);
                }
            } else {
                Schedule.Forget(Handle);
            }
            if (!IsValid(this) || !GetWorld()) return;
        }
    }
    ArmStatusDeadline();
}
