#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Mounts/MythicRiddenPawn.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Player/MythicCharacter_Player.h"
#include "Avoidance/MassAvoidanceProcessors.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "MassLODDistanceCollectorProcessor.h"
#include "MassNavigationProcessors.h"
#include "MassNavMeshNavigationBoundaryProcessor.h"
#include "MassNavMeshNavigationProcessors.h"
#include "MassReplicationGridProcessor.h"
#include "MassReplicationProcessor.h"
#include "MassSimulationLOD.h"
#include "Movement/MassMovementProcessors.h"
#include "Replication/MythicNpcSendProcessor.h"
#include "SmoothOrientation/MassSmoothOrientationProcessors.h"
#include "Steering/MassSteeringProcessors.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcPipelineTest, "Mythic.Arch.Population.NpcMovement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcPipelineTest::RunTest(const FString&) {
    const UMassProcessor* Replaced[] = {
        GetDefault<UMassSteerToMoveTargetProcessor>(), GetDefault<UMassApplyForceProcessor>(),
        GetDefault<UMassApplyMovementProcessor>(), GetDefault<UMassNavigationSmoothHeightProcessor>(),
        GetDefault<UMassSmoothOrientationProcessor>(), GetDefault<UMassReplicationProcessor>(),
        GetDefault<UMassReplicationGridProcessor>(), GetDefault<UMassNavMeshPathFollowProcessor>(),
        GetDefault<UMassNavMeshNavigationBoundaryProcessor>(), GetDefault<UMassMovingAvoidanceProcessor>(),
        GetDefault<UMassStandingAvoidanceProcessor>(), GetDefault<UMassOffLODNavigationProcessor>()
    };
    for (const auto* Processor : Replaced) {
        TestFalse(*Processor->GetName(), Processor->ShouldAutoAddToGlobalList());
    }

    const UMassProcessor* Stock[] = {
        GetDefault<UMassLODDistanceCollectorProcessor>(), GetDefault<UMassSimulationLODProcessor>(),
        GetDefault<UMassNavigationObstacleGridProcessor>()
    };
    for (const auto* Processor : Stock) {
        TestTrue(*Processor->GetName(), Processor->ShouldAutoAddToGlobalList()
            && Processor->ShouldExecute(EProcessorExecutionFlags::Server));
    }

    const UMassProcessor* Authority[] = {
        GetDefault<UMythicNpcPathProcessor>(), GetDefault<UMythicNpcSteeringProcessor>(), GetDefault<UMythicNpcGroundProcessor>()
    };
    for (const auto* Processor : Authority) {
        TestTrue(*Processor->GetName(), Processor->ShouldAutoAddToGlobalList()
            && (Processor->GetExecutionFlags() & EProcessorExecutionFlags::AllNetModes)
                == (EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone));
    }
    const auto* Sender = GetDefault<UMythicNpcSendProcessor>();
    TestTrue(TEXT("One step sends NPCs from the server and nobody else"), Sender->ShouldAutoAddToGlobalList()
        && (Sender->GetExecutionFlags() & EProcessorExecutionFlags::AllNetModes) == EProcessorExecutionFlags::Server);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNoNpcPawnsTest, "Mythic.Arch.Mass.NoNpcPawns",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicNoNpcPawnsTest::RunTest(const FString&) {
    const auto* Player = AMythicCharacter_Player::StaticClass();
    const auto* Mount = AMythicRiddenPawn::StaticClass();
    TestTrue(TEXT("The shared player base stays abstract"), AMythicCharacter::StaticClass()->HasAnyClassFlags(CLASS_Abstract));

    for (TObjectIterator<UClass> It; It; ++It) {
        const UClass* Class = *It;
        if (!Class->IsNative() || !Class->IsChildOf(APawn::StaticClass())
            || Class->GetOutermost() != Player->GetOutermost()) continue;
        TestTrue(Class->GetPathName(), Class == AMythicCharacter::StaticClass() || Class == Player || Class == Mount
            || (Class->IsChildOf(Player) && Class->HasAnyClassFlags(CLASS_Transient)));
    }

    // Include unloaded game Blueprints. Third-party demonstration maps ship their own pawns.
    auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    Registry.SearchAllAssets(true);
    TSet<FTopLevelAssetPath> Pawns, Players;
    Registry.GetDerivedClassNames({APawn::StaticClass()->GetClassPathName()}, {}, Pawns);
    Registry.GetDerivedClassNames({Player->GetClassPathName()}, {}, Players);
    int32 PlayerBlueprints = 0;
    for (const auto& Class : Pawns) {
        if (!Class.GetPackageName().ToString().StartsWith(TEXT("/Game/Mythic/"))) continue;
        if (TestTrue(Class.ToString(), Players.Contains(Class))) ++PlayerBlueprints;
    }
    TestTrue(TEXT("The scan includes the player Blueprint"), PlayerBlueprints > 0);
    return true;
}
#endif
