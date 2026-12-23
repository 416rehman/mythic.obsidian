#include "GAS/MythicCombatComponent.h"

#include "Engine/World.h"
#include "GameplayEffect.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicTagComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "World/Clock/MythicClockSubsystem.h"

bool UMythicCombatComponent::HasDueStatus(double Now) const {
    const auto Clock = FMythicVitalSchedule::ForStatus(*this);
    return Clock && Clock->HasDueStatus(*this, FTimespan::FromSeconds(Now));
}

bool UMythicCombatComponent::IsStatusPulseDue() const {
    const auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    return Clock && IsOwnerActorAuthoritative() && !IsConditionTransitionActive()
        && HasDueStatus(Clock->GetWorldTime());
}

bool UMythicCombatComponent::ExecuteDueStatusPulses() {
    if (!IsStatusPulseDue()) return false;
    FMythicVitalSchedule::ForStatus(*this)->Drain();
    return true;
}

void UMythicCombatComponent::PayStatusDamage(FGameplayEffectSpec &Spec) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_DirectStatusPayment);
    TGuardValue<bool> Applying(bApplyingCondition, true);
    Spec.CapturedTargetTags.GetActorTags() = UMythicTagComponent::Read(this);
    UMythicDamageApplication::ExecuteTargetDamage(Spec, this, GAS_SETBYCALLER_STATUS_DAMAGE);
}
