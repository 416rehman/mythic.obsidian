#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSpawnProtectionPlacementTest,
    "Mythic.LivingWorld.SpawnAdmission.ProtectedPlacement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnProtectionPlacementTest::RunTest(const FString& Parameters) {
    const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
        .CreatePhysicsScene(true)
        .EnableTraceCollision(true)
        .ShouldSimulatePhysics(false)
        .CreateNavigation(false)
        .CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(
        EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
    if (!TestNotNull(TEXT("Test world"), World)) {
        return false;
    }

    AActor* Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Protection owner"), Owner)) {
        World->DestroyWorld(false);
        return false;
    }

    const FVector LowerFloor(0.0f, 0.0f, 100.0f);
    const FVector UpperFloor(0.0f, 0.0f, 500.0f);
    FMythicPlacementParams Params;
    TestEqual(TEXT("Open space can pass the final bounds check"),
              MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Ready);

    UMythicSpawnProtectionComponent* Protection = NewObject<UMythicSpawnProtectionComponent>(Owner);
    Owner->AddInstanceComponent(Protection);
    Owner->SetRootComponent(Protection);
    Protection->SetBoxExtent(FVector(220.0f, 220.0f, 130.0f));
    Protection->SetWorldLocation(LowerFloor);
    Protection->RegisterComponent();
    TestEqual(TEXT("A newly deployed shielded volume cancels the earlier placement"),
              MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Protected);
    TestEqual(TEXT("Capsule overlap protects across the boundary before the center enters"),
              MythicPlacement::CheckSpawn(World, Params, LowerFloor + FVector(240.0f, 0.0f, 0.0f)),
              EMythicSpawnPlacementResult::Protected);
    TestEqual(TEXT("A different floor sharing the same XY is not protected by this volume"),
              MythicPlacement::CheckSpawn(World, Params, UpperFloor), EMythicSpawnPlacementResult::Ready);
    TestEqual(TEXT("A prepared body cannot activate before navigation is ready"),
              MythicPlacement::CheckPreparedSpawn(World, Params, UpperFloor), EMythicSpawnPlacementResult::NavigationUnavailable);

    Protection->DestroyComponent();
    TestEqual(TEXT("Removing the protection permits a fresh bounds check"),
              MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Ready);
    World->DestroyWorld(false);
    return true;
}
