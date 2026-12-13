#include "GAS/MythicAbilitySystemComponent.h"

#include "Engine/World.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

void UMythicAbilitySystemComponent::TrackStatusPulse(FActiveGameplayEffectHandle Handle, double Period, double FirstDelay, bool bExpiresNow) {
    const auto *Effect = GetActiveGameplayEffect(Handle);
    if (!Effect || !IsOwnerActorAuthoritative() || !(Period > 0.) || !GetWorld()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const double Ends = bExpiresNow ? Now : Now + Effect->GetDuration();
    for (auto &Pulse : StatusPulses) {
        if (Pulse.Handle == Handle) {
            // The shipped statuses refresh duration without postponing the next tick.
            Pulse.Ends = Ends;
            Pulse.bExpiresNow = bExpiresNow;
            if (Pulse.Next <= Ends) ArmStatusDeadline(Pulse.Next);
            return;
        }
    }

    if (auto *Events = GetActiveEffectEventSet(Handle)) {
        Events->OnEffectRemoved.AddUObject(this, &ThisClass::OnPulseRemoved, Handle);
        const double Next = Now + FirstDelay;
        StatusPulses.Add(FStatusPulse{Handle, Period, Next, Ends, bExpiresNow});
        if (Next <= Ends) ArmStatusDeadline(Next);
    }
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
    return false;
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
