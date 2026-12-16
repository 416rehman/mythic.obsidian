#include "Mass/MythicNpcAgent.h"

#include "Avoidance/MassAvoidanceFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplateRegistry.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassSimulationLOD.h"
#include "SmoothOrientation/MassSmoothOrientationFragments.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "Steering/MassSteeringFragments.h"

void FMythicNpcFightFragment::Remember(const FMythicEntityId& Target, double Now, bool bOrder) {
    if (!Target.IsValid() || (!bOrder && bOrdered && Now < RememberUntil)) return;
    const auto& Tuning = MythicEncounter::GetTuning();
    Focus = Target;
    bOrdered = bOrder;
    RememberUntil = Now + (bOrder ? Tuning.Utility.OrderMemorySeconds : Tuning.Assessment.StruckMemorySeconds);
}

void UMythicNpcAgentTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
    BuildContext.AddFragment<FTransformFragment>();
    BuildContext.AddFragment<FMythicCombatCapsuleFragment>();
    BuildContext.AddFragment<FMythicNpcAnimationFragment>();
    BuildContext.AddFragment<FMythicNpcFightFragment>();
    BuildContext.AddFragment<FMythicNpcAgentFragment>();
}

namespace MythicPedFactory {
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
