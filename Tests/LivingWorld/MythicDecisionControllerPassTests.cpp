#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCAIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "MassSimulationSubsystem.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicUnifiedDecisionSchedulerTest,
    "Mythic.LivingWorld.DecisionControllers.UnifiedScheduler",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicUnifiedDecisionSchedulerTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    if (AWorldSettings *Settings = World->GetWorldSettings()) {
        Settings->NotifyBeginPlay();
    }

    auto *BrainSub = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Simulation = World->GetSubsystem<UMassSimulationSubsystem>();
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    UClass *BodyClass = Living && Living->GetSettings() ? Living->GetSettings()->EmbodiedNPCClass.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("CognitiveBrainSubsystem"), BrainSub) || !TestNotNull(TEXT("EmbodiedNPCClass"), BodyClass)) {
        return false;
    }
    TestTrue(TEXT("MassSimulation started and unpaused"), Simulation && Simulation->IsSimulationStarted() && !Simulation->IsSimulationPaused());
    TestTrue(TEXT("World has begun play and is unpaused"), World->HasBegunPlay() && !World->IsPaused());

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *PawnA = World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform::Identity, Spawn);
    auto *PawnB = World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform(FVector(300.0, 0.0, 0.0)), Spawn);
    auto *CtrlA = World->SpawnActor<AMythicNPCAIController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto *CtrlB = World->SpawnActor<AMythicNPCAIController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("PawnA"), PawnA) || !TestNotNull(TEXT("PawnB"), PawnB)
        || !TestNotNull(TEXT("CtrlA"), CtrlA) || !TestNotNull(TEXT("CtrlB"), CtrlB)) {
        return false;
    }

    for (AMythicNPCCharacter *Pawn : {PawnA, PawnB}) {
        if (AController *Existing = Pawn->GetController()) {
            Existing->UnPossess();
            Existing->Destroy();
        }
    }

    CtrlA->Possess(PawnA);
    CtrlB->Possess(PawnB);
    TestEqual(TEXT("Possessing registers both controllers for repeating idle dispatch"),
        BrainSub->GetScheduledIdleControllerCount(), 2);

    // Earliest-deadline scheduling: longer first then shorter shortens deadline; shorter first stays earliest.
    CtrlA->ScheduleDecisionBehavior(5.0f);
    CtrlA->ScheduleDecisionBehavior(0.15f);
    CtrlB->ScheduleDecisionBehavior(0.20f);
    CtrlB->ScheduleDecisionBehavior(5.0f);
    TestEqual(TEXT("Scheduled one-shot controllers tracked in subsystem"),
        BrainSub->GetScheduledBehaviorControllerCount(), 2);

    for (int32 Step = 0; Step < 4; ++Step) {
        ++GFrameCounter;
        World->Tick(LEVELTICK_All, 0.1f);
    }
    TestEqual(TEXT("Shortened one-shot deadline fired by 0.4s"), CtrlA->TestScheduledBehaviorCount, 1);
    TestEqual(TEXT("Earlier one-shot deadline preserved over 5s request"), CtrlB->TestScheduledBehaviorCount, 1);
    TestEqual(TEXT("Fired one-shot slots are automatically removed"),
        BrainSub->GetScheduledBehaviorControllerCount(), 0);
    TestEqual(TEXT("Repeating idle dispatch has not fired before 2s interval"), CtrlA->TestIdleDispatchCount, 0);

    for (int32 Step = 0; Step < 20; ++Step) {
        ++GFrameCounter;
        World->Tick(LEVELTICK_All, 0.1f);
    }
    TestEqual(TEXT("CtrlA repeating idle fired after 2.0s"), CtrlA->TestIdleDispatchCount, 1);
    TestEqual(TEXT("CtrlB repeating idle fired after 2.0s"), CtrlB->TestIdleDispatchCount, 1);

    CtrlA->ScheduleDecisionBehavior(1.0f);
    TestEqual(TEXT("CtrlA scheduled before UnPossess"), BrainSub->GetScheduledBehaviorControllerCount(), 1);
    CtrlA->UnPossess();
    TestEqual(TEXT("UnPossess unregisters idle controller cleanly"),
        BrainSub->GetScheduledIdleControllerCount(), 1);
    TestEqual(TEXT("UnPossess unregisters scheduled behavior slot cleanly"),
        BrainSub->GetScheduledBehaviorControllerCount(), 0);

    CtrlB->ScheduleDecisionBehavior(1.0f);
    TestEqual(TEXT("Scheduled count increments again"), BrainSub->GetScheduledBehaviorControllerCount(), 1);
    CtrlB->Destroy();
    TestEqual(TEXT("EndPlay removes both idle and scheduled slots on controller destroy"),
        BrainSub->GetScheduledIdleControllerCount(), 0);
    TestEqual(TEXT("Scheduled behavior slot cleaned up on destroy"),
        BrainSub->GetScheduledBehaviorControllerCount(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicScanNearbyMerchantTest,
    "Mythic.LivingWorld.DecisionControllers.ScanNearbyMerchant",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicScanNearbyMerchantTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    UClass *BodyClass = Living && Living->GetSettings() ? Living->GetSettings()->EmbodiedNPCClass.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("EmbodiedNPCClass"), BodyClass)) {
        return false;
    }

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *Buyer = World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform::Identity, Spawn);
    auto *Ctrl = World->SpawnActor<AMythicNPCAIController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Buyer"), Buyer) || !TestNotNull(TEXT("BuyerController"), Ctrl)) {
        return false;
    }
    if (AController *Existing = Buyer->GetController()) {
        Existing->UnPossess();
        Existing->Destroy();
    }
    Buyer->AddMerchantOfferForTest();
    Ctrl->Possess(Buyer);

    // Spawn 15 closer hidden merchants and non-merchant bystanders before spawning visible merchants.
    for (int32 Index = 0; Index < 15; ++Index) {
        auto *HiddenMerchant = World->SpawnActor<AMythicNPCCharacter>(
            BodyClass, FTransform(FVector(100.0 + Index, 0.0, 0.0)), Spawn);
        HiddenMerchant->AddMerchantOfferForTest();
        HiddenMerchant->SetActorHiddenInGame(true);
    }
    for (int32 Index = 0; Index < 3; ++Index) {
        World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform(FVector(150.0 + Index, 0.0, 0.0)), Spawn);
    }

    auto *FarVisible = World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform(FVector(950.0, 0.0, 0.0)), Spawn);
    auto *NearVisible = World->SpawnActor<AMythicNPCCharacter>(BodyClass, FTransform(FVector(450.0, 0.0, 0.0)), Spawn);
    FarVisible->AddMerchantOfferForTest();
    NearVisible->AddMerchantOfferForTest();

    bool bFound = false;
    AActor *Picked = Ctrl->ScanNearbyMerchant(2000.0f, bFound);
    TestTrue(TEXT("ScanNearbyMerchant succeeds past >12 hidden/non-merchant actors"), bFound);
    TestEqual(TEXT("ScanNearbyMerchant picks nearest visible merchant and skips self/hidden"),
        Picked, static_cast<AActor *>(NearVisible));

    bool bFoundTight = true;
    AActor *Missed = Ctrl->ScanNearbyMerchant(300.0f, bFoundTight);
    TestFalse(TEXT("ScanNearbyMerchant excludes out-of-radius merchants and close hidden merchants"), bFoundTight);
    TestNull(TEXT("No merchant returned outside radius"), Missed);
    return true;
}

#endif
