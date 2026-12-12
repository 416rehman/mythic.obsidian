#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Mass/Processors/CreatureSpawnerProcessor.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicResidentReturnAdmissionTest, "Mythic.LivingWorld.SpawnAdmission.NearResidentAtCapacity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicResidentReturnAdmissionTest::RunTest(const FString&) {
    constexpr double Cell = 1000.;
    TestTrue(TEXT("A resident 6.5 metres away competes with a concealed body 90 metres away"),
        FMythicResidentAdmission::CanExchange(FMath::Square(650.), FMath::Square(9000.), Cell));
    TestFalse(TEXT("A resident beside another player retains their body"),
        FMythicResidentAdmission::CanExchange(FMath::Square(650.), FMath::Square(650.), Cell));
    TestFalse(TEXT("The middle distance cannot displace other residents"),
        FMythicResidentAdmission::CanExchange(FMath::Square(3500.), FMath::Square(9000.), Cell));
    TestFalse(TEXT("Far promotions cannot take a real returning resident's last slot"),
        FMythicResidentAdmission::HasRefillSlot(39, 40, 1, false));
    TestTrue(TEXT("That slot is immediately available to near arrivals"),
        FMythicResidentAdmission::HasRefillSlot(39, 40, 1, true));
    TestTrue(TEXT("The full ordinary capacity is available without a near return"),
        FMythicResidentAdmission::HasRefillSlot(39, 40, 0, false));
    TestTrue(TEXT("Only two slots are reserved when a crowd returns"),
        FMythicResidentAdmission::HasRefillSlot(37, 40, 10, false));
    TestFalse(TEXT("A near return cannot overrun the hard cap"),
        FMythicResidentAdmission::HasRefillSlot(40, 40, 1, true));

    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    APlayerController* Viewers[2]{};
    for (int32 Index = 0; Index < 2; ++Index) {
        auto* PC = World->SpawnActor<APlayerController>();
        auto* Pawn = World->SpawnActor<ACharacter>(ACharacter::StaticClass(), FVector(0., Index * 300., 200.), FRotator::ZeroRotator);
        if (!PC || !Pawn) return false;
        PC->Possess(Pawn);
        if (!TestTrue(TEXT("The observer possesses the actual pawn"), PC->GetPawn() == Pawn)) return false;
        PC->SetViewTarget(Pawn);
        PC->SetControlRotation(FRotator::ZeroRotator);
        Viewers[Index] = PC;
    }
    const FVector Site(1500., 150., 240.);
    constexpr float CapsuleRadius = 40.f;
    constexpr float CapsuleHalfHeight = 96.f;
    int32 Observers = 0;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        if (It->Get() == Viewers[0] || It->Get() == Viewers[1]) ++Observers;
    }
    if (!TestEqual(TEXT("The world registered both observer controllers"), Observers, 2)) return false;
    TestTrue(TEXT("The shared candidate is in front of the two cameras"),
        MythicPlacement::IsObserved(World, Site, CapsuleRadius, CapsuleHalfHeight));
    TestTrue(TEXT("The previous draw protects its location until every observer has it"),
        MythicPlacement::IsObserved(World, Site, CapsuleRadius, CapsuleHalfHeight, nullptr,
            [&](const APlayerController& PC) { return &PC == Viewers[0]; }));
    TestFalse(TEXT("Both confirmed draws permit an exact appearance-preserving swap"),
        MythicPlacement::IsObserved(World, Site, CapsuleRadius, CapsuleHalfHeight, nullptr, [](const APlayerController&) { return true; }));
    TestTrue(TEXT("An acknowledged draw still respects physical clearance"),
        MythicPlacement::IsObserved(World, Viewers[0]->GetPawn()->GetActorLocation(), CapsuleRadius, CapsuleHalfHeight, nullptr,
            [](const APlayerController&) { return true; }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPopulationPreparationTest, "Mythic.LivingWorld.SpawnAdmission.PreparationDistance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPopulationPreparationTest::RunTest(const FString&) {
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Preparation test world"), World)) return false;
    ACharacter* Observer = World->SpawnActor<ACharacter>();
    if (!TestNotNull(TEXT("Observer pawn"), Observer)) {
        World->DestroyWorld(false);
        return false;
    }

    auto* Settings = NewObject<UMythicLivingWorldSettings>();
    auto* Movement = Observer->GetCharacterMovement();
    TestEqual(TEXT("Stationary preparation range"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 10000.f);
    Movement->Velocity = FVector(360., 480., 900.);
    TestEqual(TEXT("Only horizontal speed contributes to the four-second lead"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 12400.f);
    TestEqual(TEXT("A world without a game instance retains the default policy"), MythicPlacement::GetPreparationDistance(*Observer), 12400.f);
    Movement->Velocity = FVector(3000., 0., 0.);
    TestEqual(TEXT("Default maximum range"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 20000.f);

    Settings->MinPreparationDistance = 1500.f;
    Settings->PreparationLookaheadSeconds = 1.5f;
    Settings->MaxPreparationDistance = 4000.f;
    TestEqual(TEXT("Authored maximum range"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 4000.f);
    Movement->Velocity = FVector(600., 0., 0.);
    TestEqual(TEXT("Authored minimum and lookahead"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 2400.f);
    Settings->MaxPreparationDistance = 1000.f;
    TestEqual(TEXT("An inverted range uses the default policy"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 12400.f);
    Settings->MaxPreparationDistance = 4000.f;
    Settings->PreparationLookaheadSeconds = std::numeric_limits<float>::quiet_NaN();
    TestEqual(TEXT("Nonfinite lookahead uses the default policy"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 12400.f);
    Settings->PreparationLookaheadSeconds = 0.f;
    TestEqual(TEXT("Zero lookahead preserves a fixed authored radius"), MythicPlacement::GetPreparationDistance(*Observer, *Settings), 1500.f);
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFixedAnchorPlacementTest, "Mythic.LivingWorld.SpawnAdmission.FixedAnchorPlacement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFixedAnchorPlacementTest::RunTest(const FString&) {
    FMythicPlacementParams Ambient;
    Ambient.bFindOutdoorGround = true;
    Ambient.bRequireConcealment = false;
    Ambient.bRequireOutdoorSpace = false;
    const FVector Anchor(-20450.0, -38700.0, -15240.0);
    const FMythicPlacementParams Fixed = MythicPlacement::MakeFixedAnchorParams(Ambient, Anchor);
    TestEqual(TEXT("The nominated floor anchors nav projection"), Fixed.CellCenterXY, Anchor);
    TestTrue(TEXT("Projection stays in a tight footprint on the nominated floor"),
        Fixed.NavExtent.Size2D() <= MythicPlacement::FixedAnchorHorizontalTolerance && Fixed.NavExtent.Z == 350.0);
    TestTrue(TEXT("Blocked or unwalkable anchors wait without scattering or changing floors"),
        Fixed.ScatterRadius == 0.0f && Fixed.RetryBudget == 1 && !Fixed.bAllowAlternateAnchor && !Fixed.bFindOutdoorGround);
    TestTrue(TEXT("Fixed debug bodies still require concealment and outdoor space"),
        Fixed.bRequireConcealment && Fixed.bRequireOutdoorSpace);
    TestEqual(TEXT("Placement uses the body's real collision capsule"), Fixed.CapsuleHalfHeight, Ambient.CapsuleHalfHeight);
    return true;
}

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

    UStaticMesh* RoofMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (TestNotNull(TEXT("Structural mesh fixture"), RoofMesh)) {
        auto* Root = NewObject<USceneComponent>(Owner);
        Owner->AddInstanceComponent(Root);
        Owner->SetRootComponent(Root);
        Root->RegisterComponent();

        auto* Roof = NewObject<UStaticMeshComponent>(Owner);
        Owner->AddInstanceComponent(Roof);
        Roof->SetupAttachment(Root);
        Roof->SetStaticMesh(RoofMesh);
        Roof->SetRelativeLocation(FVector(0.0f, 0.0f, 400.0f));
        Roof->SetRelativeScale3D(FVector(6.0f, 6.0f, 0.2f));
        Roof->SetCollisionProfileName(TEXT("BlockAll"));
        Roof->RegisterComponent();

        Params.bRequireOutdoorSpace = false;
        TestEqual(TEXT("An explicit interior placement can use a clear space under a roof"),
            MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Ready);
        Params.bRequireOutdoorSpace = true;
        TestEqual(TEXT("An ambient placement rejects the same roofed interior"),
            MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Protected);
        Params.bRequireOutdoorSpace = false;
        MythicPlacement::RegisterDeployedFootprint(*Owner);
        MythicPlacement::RegisterDeployedFootprint(*Owner);
        TInlineComponentArray<UMythicSpawnProtectionComponent*> Footprints(Owner);
        TestEqual(TEXT("Deploy registration adds one protection volume"), Footprints.Num(), 1);
        TestEqual(TEXT("A deployed roof protects the footprint down to its placement surface"),
            MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Protected);
        TestEqual(TEXT("The deployed protection respects the mesh footprint"),
            MythicPlacement::CheckSpawn(World, Params, LowerFloor + FVector(500.0f, 0.0f, 0.0f)),
            EMythicSpawnPlacementResult::Ready);
        Owner->Destroy();
        TestEqual(TEXT("Destroying the deployment releases the protection"),
            MythicPlacement::CheckSpawn(World, Params, LowerFloor), EMythicSpawnPlacementResult::Ready);
    }
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivestockAnchorRulesTest, "Mythic.LivingWorld.SpawnAdmission.LivestockAnchorRules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLivestockAnchorRulesTest::RunTest(const FString& Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    const auto* Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living) return false;
    const auto Domestic = Living->GetDomesticCreatureSpecies();
    const FMythicCreatureSpeciesRow* Wild = nullptr;
    for (int32 Index = 0; Index < MythicBiomeCount && !Wild; ++Index) {
        const auto Rows = Living->FindWildCreatureSpecies(static_cast<EMythicBiome>(Index));
        if (!Rows.IsEmpty()) Wild = Rows[0];
    }
    if (!TestNotNull(TEXT("A shipped wild kind"), Wild)
        || !TestTrue(TEXT("Two shipped domestic kinds"), Domestic.Num() >= 2)) return false;
    FMythicCreatureSpeciesRow Species = *Domestic[0];
    FMythicSpawnPoint Anchor;
    Anchor.Purpose = EMythicSpawnPointPurpose::Livestock;
    TestFalse(TEXT("A wild species cannot use a livestock anchor"),
        UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(Anchor, *Wild));
    TestTrue(TEXT("An unrestricted livestock anchor accepts a domestic species"),
        UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(Anchor, Species));
    Anchor.Purpose = EMythicSpawnPointPurpose::Any;
    TestFalse(TEXT("General settlement anchors cannot populate livestock"),
        UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(Anchor, Species));
    Anchor.Purpose = EMythicSpawnPointPurpose::Livestock;
    Anchor.LivestockSpecies.AddTag(Domestic[1]->SpeciesTag);
    TestFalse(TEXT("A specific farm does not get an unrelated species"),
        UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(Anchor, Species));
    Anchor.LivestockSpecies.AddTag(Species.SpeciesTag);
    TestTrue(TEXT("A specific farm gets its authored species"),
        UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(Anchor, Species));
    Species.DomesticAnimalsPerAnchor = 0;
    TestFalse(TEXT("An authored zero herd size opts a species out of population"),
        UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(Anchor, Species));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivestockBodyBudgetTest, "Mythic.LivingWorld.SpawnAdmission.LivestockBodyBudget",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLivestockBodyBudgetTest::RunTest(const FString& Parameters) {
    FMythicCreatureBodyBudget Budget;
    Budget.MaxBodies = 12;
    Budget.WildBodies = 11;
    Budget.ReservedLivestock = FMythicCreatureBodyBudget::ComputeLivestockReserve(Budget.MaxBodies, 0);
    TestTrue(TEXT("Wildlife may use the entire budget away from farms"), Budget.CanAdmit(false));
    TestEqual(TEXT("A single eligible livestock request reserves one body"),
        FMythicCreatureBodyBudget::ComputeLivestockReserve(Budget.MaxBodies, 1), 1);
    Budget.ReservedLivestock = FMythicCreatureBodyBudget::ComputeLivestockReserve(Budget.MaxBodies, 30);
    TestEqual(TEXT("Nearby livestock can reserve up to a third of the shared budget"), Budget.ReservedLivestock, 4);
    const int32 FarmReserve = FMythicCreatureBodyBudget::ComputeLivestockReserve(Budget.MaxBodies, 17, 5);
    TestEqual(TEXT("Five competing anchors can reserve one body per anchor"), FarmReserve, 5);
    TestEqual(TEXT("A busy anchor cannot take another anchor's slot"),
        FMythicCreatureBodyBudget::ComputeLivestockAnchorLimit(FarmReserve, 5), 1);
    TestEqual(TEXT("The reserve never increases the shared budget and leaves half available for wildlife in large farm areas"),
        FMythicCreatureBodyBudget::ComputeLivestockReserve(Budget.MaxBodies, 25, 12), 6);
    TestFalse(TEXT("Wildlife cannot take a vacant reserved slot"), Budget.CanAdmit(false));
    TestTrue(TEXT("Livestock can use the vacant reserved slot"), Budget.CanAdmit(true));

    Budget.WildBodies = 12;
    TestFalse(TEXT("A full budget blocks direct livestock admission"), Budget.CanAdmit(true));
    TestTrue(TEXT("A fully occupied wildlife budget can exchange for livestock"), Budget.CanExchangeWildForLivestock());
    --Budget.WildBodies;
    TestTrue(TEXT("After releasing one suitable wild body, there is exactly one free slot"), Budget.CanAdmit(true));
    ++Budget.LivestockBodies;
    TestFalse(TEXT("The shared hard cap still holds after exchange"), Budget.CanAdmit(true));

    Budget.WildBodies = 8;
    Budget.LivestockBodies = 4;
    TestFalse(TEXT("Satisfied livestock demand cannot displace more wildlife"), Budget.CanExchangeWildForLivestock());
    Budget.ReservedLivestock = 0;
    Budget.LivestockBodies = 0;
    TestTrue(TEXT("The reservation clears when local farm demand ends"), Budget.CanAdmit(false));
    return true;
}
#endif
