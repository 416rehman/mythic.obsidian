#include "Mass/MythicNpcAgent.h"

#include "Avoidance/MassAvoidanceFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplateRegistry.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassSimulationLOD.h"
#include "Settings/MythicCombatSettings.h"
#include "SmoothOrientation/MassSmoothOrientationFragments.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "Steering/MassSteeringFragments.h"

void FMythicNpcFightFragment::Order(const FMythicEntityId& Target, double Now) {
    if (!Target.IsValid()) return;
    Focus = Target;
    bOrdered = true;
    ThreatDecay = 0.f;
    RememberUntil = Now + MythicEncounter::GetTuning().Utility.OrderMemorySeconds;
}

void FMythicNpcFightFragment::Forgive(const FMythicEntityId& Target) {
    if (Focus != Target) return;
    Focus = {};
    bOrdered = false;
    ThreatDecay = 0.f;
    RememberUntil = 0.;
}

void FMythicNpcFightFragment::RememberWound(const FMythicEntityId& Victim, const FMythicEntityId& Attacker,
        const FMythicDamageOriginRules& Origin, float HealthLost, double Now) {
    if (Attacker == Victim || HealthLost <= 0.f || Origin.ThreatWeight <= 0.f || Origin.DamageSenseWeight <= 0.f) return;
    RememberHit(Attacker, Now, HealthLost * Origin.ThreatWeight,
        MythicEncounter::GetTuning().Assessment.StruckMemorySeconds * Origin.DamageSenseWeight);
}

void FMythicNpcFightFragment::RememberHit(const FMythicEntityId& Target, double Now, float Strength, float Duration) {
    if (!Target.IsValid() || Strength <= 0.f || Duration <= 0.f) return;
    // A weaker hit cannot steal attention from a fresh wound. The same attacker's hits reinforce it.
    if (Focus.IsValid() && Now < RememberUntil) {
        if (bOrdered) return;
        const float Remaining = ThreatAt(Now);
        if (Focus == Target) Strength += Remaining;
        else if (Strength <= Remaining) return;
    }
    bOrdered = false;
    Focus = Target;
    ThreatDecay = Strength / Duration;
    RememberUntil = Now + Duration;
}

void UMythicNpcAgentTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
    BuildContext.AddFragment<FTransformFragment>();
    BuildContext.AddFragment<FMythicCombatCapsuleFragment>();
    BuildContext.AddFragment<FMythicNpcAnimationFragment>();
    BuildContext.AddFragment<FMythicNpcFightFragment>();
    BuildContext.AddFragment<FMythicNpcAgentFragment>();
}

namespace MythicNpcSpawner {
bool SupportsAgents(const FMassEntityTemplate& Definition) {
    const auto& Row = Definition.GetCompositionDescriptor();
    const auto LOD = Definition.GetSharedFragmentValues().GetConstSharedFragmentStruct(FMassSimulationLODParameters::StaticStruct());
    return LOD.IsValid() && LOD.Get<FMassSimulationLODParameters>().bSetLODTags
        && !Row.Contains<FMythicIdentityFragment>() && !Row.Contains<FMythicConditionFragment>()
        && Row.Contains<FMythicNpcFightFragment>()
        && Row.Contains<FMythicNpcAgentFragment>() && Row.Contains<FMythicNpcAnimationFragment>()
        && Row.Contains<FMythicCombatCapsuleFragment>() && Row.Contains<FTransformFragment>()
        && Row.Contains<FAgentRadiusFragment>() && Row.Contains<FAgentHeightFragment>()
        && Row.Contains<FMassVelocityFragment>() && Row.Contains<FMassForceFragment>()
        && Row.Contains<FMassDesiredMovementFragment>() && Row.Contains<FMassMovementParameters>()
        && Row.Contains<FMassMoveTargetFragment>() && Row.Contains<FMassMovingSteeringParameters>()
        && Row.Contains<FMassSteeringFragment>() && Row.Contains<FMassMovingAvoidanceParameters>()
        && Row.Contains<FMassGhostLocationFragment>() && Row.Contains<FMassStandingSteeringParameters>()
        && Row.Contains<FMassSmoothOrientationParameters>() && Row.Contains<FMassNavigationObstacleGridCellLocationFragment>()
        && Row.Contains<FMassNavMeshCachedPathFragment>() && Row.Contains<FMassNavMeshShortPathFragment>()
        && Row.Contains<FMassCollectDistanceLODViewerInfoTag>() && Row.Contains<FMassOffLODTag>()
        && Row.Contains<FMassSimulationLODFragment>() && Row.Contains<FMassSimulationVariableTickFragment>()
        && Row.Contains<FMassSimulationVariableTickChunkFragment>();
}
}
