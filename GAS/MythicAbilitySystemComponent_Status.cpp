#include "GAS/MythicAbilitySystemComponent.h"

#include "GameplayEffect.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

void UMythicAbilitySystemComponent::TrackStatusPulse(FActiveGameplayEffectHandle Handle, double Period, double FirstDelay) {
    const auto *Effect = GetActiveGameplayEffect(Handle);
    if (!Effect || !IsOwnerActorAuthoritative() || !(Period > 0.) || !GetWorld()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const double Ends = Now + Effect->GetDuration();
    for (auto &Pulse : StatusPulses) {
        if (Pulse.Handle == Handle) {
            // The shipped statuses refresh duration without postponing the next tick.
            Pulse.Ends = Ends;
            if (Pulse.Next <= Ends) ArmStatusDeadline(Pulse.Next);
            return;
        }
    }

    if (auto *Events = GetActiveEffectEventSet(Handle)) {
        Events->OnEffectRemoved.AddUObject(this, &ThisClass::OnPulseRemoved, Handle);
        const double Next = Now + FirstDelay;
        StatusPulses.Add(FStatusPulse{Handle, Period, Next, Ends});
        if (Next <= Ends) ArmStatusDeadline(Next);
    }
}

bool UMythicAbilitySystemComponent::GetStatusPhase(FActiveGameplayEffectHandle Handle, double Now, double &SecondsUntilPulse) const {
    for (const auto &Pulse : StatusPulses) {
        if (Pulse.Handle == Handle) {
            SecondsUntilPulse = FMath::Max(0., Pulse.Next - Now);
            return true;
        }
    }
    return false;
}

void UMythicAbilitySystemComponent::OnPulseRemoved(const FGameplayEffectRemovalInfo &, FActiveGameplayEffectHandle Handle) {
    StatusPulses.RemoveAllSwap([Handle](const FStatusPulse &Pulse) { return Pulse.Handle == Handle; }, EAllowShrinking::No);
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

void UMythicAbilitySystemComponent::ProcessStatusPulses() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicASC_ProcessStatusPulses);
    StatusDeadlineHandle = 0;
    if (!IsOwnerActorAuthoritative() || !GetWorld()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (;;) {
        FStatusPulse *First = nullptr;
        for (auto &Pulse : StatusPulses) {
            if (Pulse.Next <= Pulse.Ends && (!First || Pulse.Next < First->Next)) First = &Pulse;
        }
        if (!First) return;
        if (First->Next > Now) {
            ArmStatusDeadline(First->Next);
            return;
        }
        // Advance first because a GAS callback can remove or refresh this group.
        const auto Handle = First->Handle;
        const double Next = First->Next + First->Period;
        if (Next <= First->Next) return;
        First->Next = Next;
        ExecutePeriodicEffect(Handle);
    }
}
