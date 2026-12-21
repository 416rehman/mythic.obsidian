#include "AI/Cognition/MythicEngagement.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Engine/World.h"
#include "MassSimulationSubsystem.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

TRACE_DECLARE_INT_COUNTER(MythicStrikeDemand, TEXT("Mythic/Decision/StrikeRequests"));
TRACE_DECLARE_INT_COUNTER(MythicStrikeOverflow, TEXT("Mythic/Decision/StrikeSupportRequests"));

namespace {
auto &RoleCount(auto &Counts, EMythicStrikeRole Role) {
    switch (Role) {
        case EMythicStrikeRole::Ranged: return Counts.Ranged;
        case EMythicStrikeRole::Flank: return Counts.Flank;
        default: return Counts.Melee;
    }
}

EMythicEngagementAction SupportAction(const FMythicEntityId &Attacker, const FMythicEntityId &Target) {
    constexpr EMythicEngagementAction Choices[] = {
        EMythicEngagementAction::Circle, EMythicEngagementAction::Threaten, EMythicEngagementAction::Wait
    };
    return Choices[HashCombineFast(GetTypeHash(Attacker), GetTypeHash(Target)) % UE_ARRAY_COUNT(Choices)];
}
}

EMythicEngagementAction FMythicEngagementSlots::Request(const FMythicEntityId &Attacker,
    const FMythicEntityId &Target, EMythicStrikeRole Role, const FMythicEngagementLimits &Limits, bool bCanReserve) {
    if (!Attacker.IsValid() || !Target.IsValid() || Attacker == Target) return EMythicEngagementAction::Wait;
    if (const auto *Strike = Strikes.Find(Attacker)) {
        if (bCanReserve && Strike->Target == Target && Strike->Role == Role) return EMythicEngagementAction::Strike;
        Release(Attacker);
    }

    const int32 Limit = RoleCount(Limits, Role);
    if (!bCanReserve || Limit <= 0) return SupportAction(Attacker, Target);
    int32 &Count = RoleCount(Counts.FindOrAdd(Target), Role);
    if (Count >= Limit) return SupportAction(Attacker, Target);

    Strikes.Add(Attacker, FStrike{Target, Role});
    ++Count;
    return EMythicEngagementAction::Strike;
}

bool FMythicEngagementSlots::Holds(const FMythicEntityId &Attacker, const FMythicEntityId &Target) const {
    const auto *Strike = Strikes.Find(Attacker);
    return Strike && Strike->Target == Target;
}

void FMythicEngagementSlots::Release(const FMythicEntityId &Attacker) {
    FStrike Strike;
    if (!Strikes.RemoveAndCopyValue(Attacker, Strike)) return;
    auto &Active = Counts.FindChecked(Strike.Target);
    --RoleCount(Active, Strike.Role);
    if (!Active.Melee && !Active.Flank && !Active.Ranged) Counts.Remove(Strike.Target);
}

void FMythicEngagementSlots::Retire(const FMythicEntityId &Entity) {
    Release(Entity);
    if (Counts.Remove(Entity)) {
        for (auto It = Strikes.CreateIterator(); It; ++It) {
            if (It.Value().Target == Entity) It.RemoveCurrent();
        }
    }
}

void UMythicCognitiveBrainSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    if (GetWorld()->GetNetMode() == NM_Client) return;
    Collection.InitializeDependency<UMassSimulationSubsystem>();
    if (auto *Registry = Collection.InitializeDependency<UMythicEntityPresentationRegistry>()) {
        // Resetting the world clears the authority index before the callbacks run.
        RetiredHandle = Registry->OnPresentationUnregistered.AddWeakLambda(this,
            [this, Registry](const FMythicEntityPresentationInstance &Instance, UMythicEntityPresentationComponent *) {
                FMythicEntityId Entity;
                if (Registry->ResolveAuthorityEntity(Instance, Entity)) Engagements.Retire(Entity);
                else Engagements = {};
            });
    }
}

void UMythicCognitiveBrainSubsystem::Deinitialize() {
    if (auto *Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Registry->OnPresentationUnregistered.Remove(RetiredHandle);
    }
    Engagements = {};
    RetiredHandle.Reset();
    Super::Deinitialize();
}

EMythicEngagementAction UMythicCognitiveBrainSubsystem::RequestStrike(const FMythicEntityId &Attacker,
    const FMythicEntityId &Target, EMythicStrikeRole Role, const FPrimaryAssetId &Definition, bool bCanReserve) {
    check(IsInGameThread());
    if (!RetiredHandle.IsValid() || GetWorld()->GetNetMode() == NM_Client) return EMythicEngagementAction::Wait;
    const bool bPlayer = Target.GetDomain() == EMythicEntityDomain::PlayerCharacter;
    TRACE_COUNTER_INCREMENT(MythicStrikeDemand);
    const auto &Limits = UMythicDecisionSettings::Get().SlotsFor(Definition, bPlayer);
    const auto Action = Engagements.Request(Attacker, Target, Role, Limits, bCanReserve);
    if (Action != EMythicEngagementAction::Strike) {
        TRACE_COUNTER_INCREMENT(MythicStrikeOverflow);
    }
    return Action;
}
