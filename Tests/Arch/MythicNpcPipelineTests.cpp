#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Avoidance/MassAvoidanceProcessors.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "MassLODDistanceCollectorProcessor.h"
#include "MassNavigationProcessors.h"
#include "MassNavMeshNavigationProcessors.h"
#include "MassSimulationLOD.h"
#include "Movement/MassMovementProcessors.h"
#include "SmoothOrientation/MassSmoothOrientationProcessors.h"
#include "Steering/MassSteeringProcessors.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcPipelineTest, "Mythic.Arch.Population.NpcMovement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcPipelineTest::RunTest(const FString&) {
    const UMassProcessor* Replaced[] = {
        GetDefault<UMassSteerToMoveTargetProcessor>(), GetDefault<UMassApplyForceProcessor>(),
        GetDefault<UMassApplyMovementProcessor>(), GetDefault<UMassNavigationSmoothHeightProcessor>(),
        GetDefault<UMassSmoothOrientationProcessor>()
    };
    for (const auto* Processor : Replaced) {
        TestFalse(*Processor->GetName(), Processor->ShouldAutoAddToGlobalList());
    }

    const UMassProcessor* Stock[] = {
        GetDefault<UMassLODDistanceCollectorProcessor>(), GetDefault<UMassSimulationLODProcessor>(),
        GetDefault<UMassNavMeshPathFollowProcessor>(), GetDefault<UMassNavigationObstacleGridProcessor>(),
        GetDefault<UMassMovingAvoidanceProcessor>(), GetDefault<UMassStandingAvoidanceProcessor>()
    };
    for (const auto* Processor : Stock) {
        TestTrue(*Processor->GetName(), Processor->ShouldAutoAddToGlobalList()
            && Processor->ShouldExecute(EProcessorExecutionFlags::Server));
    }

    const UMassProcessor* Authority[] = {
        GetDefault<UMythicNpcSteeringProcessor>(), GetDefault<UMythicNpcMovementProcessor>(),
        GetDefault<UMythicNpcPathProcessor>()
    };
    for (const auto* Processor : Authority) {
        TestTrue(*Processor->GetName(), Processor->ShouldAutoAddToGlobalList()
            && (Processor->GetExecutionFlags() & EProcessorExecutionFlags::AllNetModes)
                == (EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone));
    }
    return true;
}
#endif
