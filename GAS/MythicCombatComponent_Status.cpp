#include "GAS/MythicCombatComponent.h"

#include "Engine/World.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicTagComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

bool UMythicCombatComponent::HasDueEffect(double Now) const {
    const auto Clock = FMythicVitalSchedule::ForStatus(*this);
    return Clock && Clock->HasDueEffect(*this, FTimespan::FromSeconds(Now));
}

bool UMythicCombatComponent::IsStatusPulseDue() const {
    const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    return Clock && IsOwnerActorAuthoritative() && !IsConditionTransitionActive()
        && HasDueEffect(Clock->GetWorldTime());
}

bool UMythicCombatComponent::ExecuteDueStatusPulses() {
    if (!IsStatusPulseDue()) return false;
    FMythicVitalSchedule::ForStatus(*this)->Drain();
    return true;
}

void UMythicCombatComponent::PayStatusDamage(FMythicEffectSpec &Spec) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DirectStatusPayment);
    TGuardValue<bool> Applying(bApplyingCondition, true);
    Spec.TargetTags = UMythicTagComponent::Read(this);
    FMythicDamageApplication::ExecuteTargetDamage(Spec, this, GAS_SETBYCALLER_STATUS_DAMAGE);
}
