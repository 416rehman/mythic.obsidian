#include "GAS/MythicAbilitySystemComponent.h"

#include "Engine/World.h"
#include "GameplayEffect.h"
#include "TimerManager.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

void UMythicAbilitySystemComponent::TrackStatusPulse(FActiveGameplayEffectHandle Handle, double Period, double FirstDelay, bool bExpiresNow) {
    auto *Effect = ActiveGameplayEffects.GetActiveGameplayEffect(Handle);
    auto *World = GetWorld();
    const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(World);
    if (!Effect || Effect->IsPendingRemove || !IsOwnerActorAuthoritative() || !Clock
        || Effect->GetDuration() <= 0.f || !Effect->Spec.Def
        || Effect->Spec.Def->GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack) return;
    // GAS installs a finite duration timer while applying the spec. Retain its duration and replace just the wake,
    // so the stock timer cannot remove a group before a coincident final pulse on a long frame.
    if (Effect->DurationHandle.IsValid()) World->GetTimerManager().ClearTimer(Effect->DurationHandle);
    const double Now = Clock->GetWorldTime();
    const double Ends = bExpiresNow ? Now : Now + Effect->GetDuration();
    for (auto &Pulse : StatusPulses) {
        if (Pulse.Handle == Handle) {
            // The shipped statuses refresh duration without postponing the next tick.
            Pulse.Ends = Ends;
            Pulse.bExpiresNow = bExpiresNow;
            ArmStatusDeadline(FMath::Min(Pulse.Next, Ends));
            return;
        }
    }

    Effect->EventSet.OnEffectRemoved.AddUObject(this, &ThisClass::OnPulseRemoved, Handle);
    const double Next = Period > 0. ? Now + FirstDelay : TNumericLimits<double>::Max();
    StatusPulses.Add(FStatusPulse{Handle, Period, Next, Ends, bExpiresNow});
    ArmStatusDeadline(FMath::Min(Next, Ends));
}

float UMythicAbilitySystemComponent::ReadStatusRemaining(const FActiveGameplayEffect &Effect, float GameTime) const {
    for (const auto &Pulse : StatusPulses) {
        if (Pulse.Handle == Effect.Handle && GetWorld()) {
            return static_cast<float>(FMath::Max(0., Pulse.Ends - UMythicClockSubsystem::Now(*GetWorld())));
        }
    }
    return Effect.GetTimeRemaining(GameTime);
}

bool UMythicAbilitySystemComponent::CaptureStatusPhase(FActiveGameplayEffectHandle Handle, double Now, FMythicStatusSpill &Group) const {
    for (int32 Index = 0; Index < StatusPulses.Num(); ++Index) {
        const auto &Pulse = StatusPulses[Index];
        if (Pulse.Handle == Handle) {
            if (Pulse.bExpiresNow || (Pulse.Next <= Pulse.Ends && Pulse.Next <= Now)) return false;
            Group.PulseOrder = Index;
            Group.Period = Pulse.Period;
            Group.FirstPulse = FMath::Clamp(Pulse.Next - Now, 0., Pulse.Period);
            Group.Remaining = FMath::Max(0., Pulse.Ends - Now);
            return true;
        }
    }
    // Non-periodic definitions with custom expiration retain their own GAS policy.
    const auto *Effect = GetActiveGameplayEffect(Handle);
    return Effect && Effect->Spec.Def && Effect->Spec.Def->Period.GetValueAtLevel(Effect->Spec.GetLevel()) <= 0.f;
}

void UMythicAbilitySystemComponent::OnPulseRemoved(const FGameplayEffectRemovalInfo &, FActiveGameplayEffectHandle Handle) {
    StatusPulses.RemoveAll([Handle](const FStatusPulse &Pulse) { return Pulse.Handle == Handle; });
    if (StatusPulses.IsEmpty() && StatusDeadlineHandle) {
        if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) Clock->Cancel(StatusDeadlineHandle);
        StatusDeadlineHandle = 0;
    }
}

void UMythicAbilitySystemComponent::ArmStatusDeadline(double Due) {
    if (StatusDeadlineHandle && StatusDeadline <= Due) return;
    if (auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld())) {
        if (StatusDeadlineHandle) Clock->Cancel(StatusDeadlineHandle);
        StatusDeadline = Due;
        StatusDeadlineHandle = Clock->ScheduleAt(Due, FSimpleDelegate::CreateUObject(this, &ThisClass::ProcessStatusPulses));
    }
}

bool UMythicAbilitySystemComponent::IsStatusPulseDue() const {
    const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    return Clock && IsOwnerActorAuthoritative() && !IsConditionTransitionActive()
        && StatusDeadlineHandle && StatusDeadline <= Clock->GetWorldTime();
}

bool UMythicAbilitySystemComponent::ExecuteDueStatusPulses() {
    if (!IsStatusPulseDue()) return false;
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    Clock->Cancel(StatusDeadlineHandle);
    ProcessStatusPulses();
    return true;
}

void UMythicAbilitySystemComponent::ProcessStatusPulses() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicASC_ProcessStatusPulses);
    StatusDeadlineHandle = 0;
    if (!IsOwnerActorAuthoritative() || !GetWorld()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    TGuardValue<bool> Applying(bApplyingCondition, true);
    for (;;) {
        int32 Index = INDEX_NONE;
        double Due = TNumericLimits<double>::Max();
        for (int32 Candidate = 0; Candidate < StatusPulses.Num(); ++Candidate) {
            const auto &Pulse = StatusPulses[Candidate];
            const double Boundary = FMath::Min(Pulse.Next, Pulse.Ends);
            if (Boundary < Due) {
                Index = Candidate;
                Due = Boundary;
            }
        }
        if (Index == INDEX_NONE) return;
        if (Due > Now) {
            ArmStatusDeadline(Due);
            return;
        }
        auto *First = &StatusPulses[Index];
        if (First->Ends < First->Next) {
            const auto Expired = First->Handle;
            StatusPulses.RemoveAt(Index, 1, EAllowShrinking::No);
            RemoveActiveGameplayEffect(Expired);
            if (!IsValid(this) || !GetWorld()) return;
            continue;
        }
        // Advance first because a GAS callback can remove or refresh this group.
        const auto Handle = First->Handle;
        const bool bExpiresNow = First->bExpiresNow;
        const double Next = First->Next + First->Period;
        if (Next <= First->Next) return;
        First->Next = Next;
        if (const auto *Effect = GetActiveGameplayEffect(Handle)) {
            UMythicStatusRegistry::RefreshSource(Effect->Spec, *GetWorld());
            ExecutePeriodicEffect(Handle);
            if (!IsValid(this) || !GetWorld()) return;
            if (bExpiresNow && StatusPulses.ContainsByPredicate([Handle](const FStatusPulse &Pulse) {
                    return Pulse.Handle == Handle && Pulse.bExpiresNow;
                })) RemoveActiveGameplayEffect(Handle);
        }
    }
}
