#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "MassEntitySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Settings/MythicReplicationSettings.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include <limits>
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ScopeExit.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Mass/Processors/MythicHabitatProcessor.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

namespace {
constexpr int32 AttackersPerViewer = 60;

struct FViewerWorld {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    TArray<APlayerController*> Viewers;
    TArray<FMassEntityHandle> Agents;
    double Deadline = 0.;
    bool Start(FAutomationTestBase& Test, int32 Count, double Separation);
    const uint64 Created = GFrameCounter;

    ~FViewerWorld() { DestroyOwnedAbilityTestWorld(Game.Get()); }
};
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckMassViewers, TSharedPtr<FViewerWorld>, Fixture, FAutomationTestBase*, Test);

bool FCheckMassViewers::Update() {
    // Mass gathers player controllers at most once per frame and initializes before these players log in.
    if (Fixture->Created == GFrameCounter) return false;
    UWorld* World = Fixture->Game->GetWorld();
    const auto& Viewers = Fixture->Viewers;
    const auto& Projection = FMythicMassViewers::Read(*World);
    const uint64 Captures = Projection.CaptureCount();
    const auto* LOD = World->GetSubsystem<UMassLODSubsystem>();
    if (!Test->TestNotNull(TEXT("stock viewer subsystem"), LOD)) return true;
    for (auto* Controller : Viewers) {
        const auto* Viewer = Projection.Find(*Controller);
        if (!Test->TestNotNull(TEXT("the player is in the viewer set"), Viewer)) return true;
        Test->TestTrue(TEXT("each controller has its own live stock handle"),
            LOD->IsValidViewer(Viewer->Handle) && Viewer->Pawn.Get() == Controller->GetPawn()
            && LOD->GetPlayerControllerFromViewerHandle(Viewer->Handle) == Controller);
    }
    Test->TestTrue(TEXT("preparation follows each pawn"), Projection.NumPlayers() == Viewers.Num()
        && Projection.NearestSquared(Viewers[0]->GetPawn()->GetActorLocation(), 0.) == 0.);
    const auto& Policy = UMythicPopulationSettings::Get();
    const auto Shared = FMythicAdmissionLimits::Resolve(NM_DedicatedServer, Projection);
    Test->TestEqual(TEXT("Every viewer gets promotion work"), Shared.Promotions, Policy.PromotionsPerPlayer * Projection.NumPlayers());
    Test->TestEqual(TEXT("Every viewer gets demotion work"), Shared.Demotions, Policy.DemotionsPerPlayer * Projection.NumPlayers());
    Test->TestTrue(TEXT("Overlapping views retain independent decision budgets"), Shared.Minds > Policy.MindsPerPlayer);
    const auto& Config = UMythicReplicationSettings::Get();
    Test->TestTrue(TEXT("the active projection has an authored cone"),
        Config.MinimumViewHalfAngle > 0.f && Config.MaximumViewHalfAngle >= Config.MinimumViewHalfAngle
        && Config.MaximumViewHalfAngle < FMath::RadiansToDegrees(UE_DOUBLE_HALF_PI)
        && Config.MinimumViewAspect > 0.f && Config.MaximumViewAspect >= Config.MinimumViewAspect
        && FMath::IsFinite(Config.MaximumViewAspect));
    const FVector Site(1500., 150., 240.);
    constexpr float CapsuleRadius = 40.f;
    constexpr float CapsuleHalfHeight = 96.f;
    Test->TestTrue(TEXT("the candidate is in front of the two cameras"),
        MythicPlacement::IsObserved(World, Site, CapsuleRadius, CapsuleHalfHeight));
    Test->TestTrue(TEXT("the previous draw protects its location until every observer has it"),
        MythicPlacement::IsObserved(World, Site, CapsuleRadius, CapsuleHalfHeight, nullptr,
            [&](const APlayerController& PC) { return &PC == Viewers[0]; }));
    Test->TestFalse(TEXT("both confirmed draws permit an exact appearance-preserving swap"),
        MythicPlacement::IsObserved(World, Site, CapsuleRadius, CapsuleHalfHeight, nullptr, [](const APlayerController&) { return true; }));
    Test->TestTrue(TEXT("an acknowledged draw still respects physical clearance"),
        MythicPlacement::IsObserved(World, Viewers[0]->GetPawn()->GetActorLocation(), CapsuleRadius, CapsuleHalfHeight, nullptr,
            [](const APlayerController&) { return true; }));
    for (const auto* Controller : Viewers) {
        const auto* Row = Projection.Find(*Controller);
        Test->TestTrue(TEXT("Body searches include every viewer"), Projection.NearestPawn(Row->Location, 0.) == Controller->GetPawn());
        double NearestEye = TNumericLimits<double>::Max();
        for (const auto* Other : Viewers) {
            if (Other->IsLocalController()) NearestEye = FMath::Min(NearestEye, FVector::DistSquared(Row->Eye, Projection.Find(*Other)->Eye));
        }
        Test->TestEqual(TEXT("Only local eyes can see client effects"), Projection.LocalEyeDistanceSquared(Row->Eye), NearestEye);
    }
    Test->TestNull(TEXT("A close horizontal projection cannot reach another floor"),
        Projection.NearestPawn(Viewers[0]->GetPawn()->GetActorLocation() + FVector::UpVector * CapsuleHalfHeight, CapsuleRadius));
    auto& Living = *World->GetSubsystemChecked<UMythicLivingWorldSubsystem>();
    auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto* Grid = Living.GetTerritoryGrid();
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Wolf"));
    Request.Cell = Grid->WorldToCell(Site);
    FMythicNpcSpawn Hunter;
    if (!Test->TestTrue(TEXT("An ambient hunter has an identity"), MythicNpcSpawner::PrepareSpawn(Living, Request, Hunter))) return true;
    const auto Hunters = MythicNpcSpawner::CreateNpcs(Manager, {Hunter});
    if (!Test->TestEqual(TEXT("One waiting hunter"), Hunters.Num(), 1)) return true;
    const auto Entity = Hunters[0];
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto* Kind = Living.FindKind(Identity.GetKindTag());
    if (!Test->TestNotNull(TEXT("The body supplies its detection distance"), Kind)) return true;
    const double Patrol = Policy.Agents.RoamCells * Grid->GetCellSize();
    const double Notice = Kind->Body.AwarenessRange();
    const auto Accepts = [&](double Range) {
        const auto Feet = Viewers[0]->GetPawn()->GetActorLocation() + FVector::ForwardVector * Range;
        return MythicNpcSpawner::CanIntroduce(Manager, Living, Entity, Identity, Feet);
    };
    Test->TestFalse(TEXT("A hunter cannot appear within its detection range behind a player"), Accepts(-Notice));
    Test->TestFalse(TEXT("One ordinary patrol cannot bring the new hunter into immediate sight"), Accepts(-Notice - Patrol));
    Test->TestFalse(TEXT("A far site in a player's view is still unavailable"), Accepts(Notice + Patrol + Grid->GetCellSize()));
    Test->TestTrue(TEXT("The same identity can enter from an unseen approach"), Accepts(-Notice - Patrol - Grid->GetCellSize()));
    Test->TestFalse(TEXT("Checking a waiting record leaves it inactive"), Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity));

    MythicNpcSpawner::ActivateAgents(Manager, Living, {{Entity, Site}});
    MythicNpcSpawner::ReleaseAgents(Manager, {Entity});
    const auto& Returning = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    Test->TestTrue(TEXT("A returning hunter can resume on open ground in sight of both viewers"),
        MythicNpcSpawner::CanIntroduce(Manager, Living, Entity, Returning, Site));

    Test->TestTrue(TEXT("all consumers borrow the same frame of stock viewers"), Captures > 0
        && FMythicMassViewers::Read(*World).CaptureCount() == Captures);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicViewerOneWalkTest, "Mythic.Replication.ViewerSet.OneWalk",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicViewerOneWalkTest::RunTest(const FString&) {
    TSharedPtr<FViewerWorld> Fixture = MakeShared<FViewerWorld>();
    if (!Fixture->Start(*this, 2, 300.)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FCheckMassViewers(Fixture, this));
    return true;
}

bool FViewerWorld::Start(FAutomationTestBase& Test, int32 Count, double Separation) {
    Game->InitializeStandalone();
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Mode = World->GetAuthGameMode();
    if (!Test.TestTrue(TEXT("The game mode supplies the player Blueprint"),
        Mode && Mode->DefaultPawnClass && Mode->DefaultPawnClass->IsChildOf(AMythicCharacter_Player::StaticClass()))) return false;
    Viewers.SetNumZeroed(Count);
    for (int32 Index = 0; Index < Viewers.Num(); ++Index) {
        auto* State = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("Player state"), State)) return false;
        InitializeAbilityTestPlayer(State, false);
        auto* Pawn = InitializeAbilityTestAvatar(State, Mode->DefaultPawnClass.Get());
        auto* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
        if (!Test.TestTrue(TEXT("The observer possesses the actual pawn"), PC && PC->GetPawn() == Pawn)) return false;
        Pawn->SetActorLocation(FVector(0., Index * Separation, 200.), false, nullptr, ETeleportType::TeleportPhysics);
        PC->SetViewTarget(Pawn);
        PC->SetControlRotation(FRotator::ZeroRotator);
        Viewers[Index] = PC;
    }
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckSharedHomes, TSharedPtr<FViewerWorld>, Fixture, FAutomationTestBase*, Test);

bool FCheckSharedHomes::Update() {
    if (Fixture->Created == GFrameCounter) return false;
    auto* World = Fixture->Game->GetWorld();
    auto& Living = *World->GetSubsystemChecked<UMythicLivingWorldSubsystem>();
    const auto& Census = *World->GetSubsystemChecked<UMythicPopulationCensusSubsystem>();
    const auto& Registry = *Living.GetPersistentNPCRegistry();
    const auto& Grid = *Living.GetTerritoryGrid();
    const auto& Viewers = FMythicMassViewers::Read(*World);
    const auto* First = Viewers.Find(*Fixture->Viewers[0]);
    const auto* Second = Viewers.Find(*Fixture->Viewers[1]);
    if (!Test->TestTrue(TEXT("Two players share one location"), First && Second && First->bTracksBody && Second->bTracksBody
        && First->Location == Second->Location)) return true;

    TArray<FMythicHabitatSlot> Expected;
    for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
        for (int32 X = 0; X < Grid.GetWidth(); ++X) {
            const FMythicCellCoord Cell(X, Y);
            if (FVector::DistSquaredXY(Grid.CellToWorld(Cell), First->Location) > FMath::Square(First->PreparationDistance)
                || Living.IsSettlementCell(Cell)) continue;
            for (const auto* Kind : Living.FindWildCreatureSpecies(Grid.GetBiomeAtCell(Cell))) {
                const auto Home = FMythicHomeDraw::ForCell(*Kind, Cell, Grid.GetBiomeWorldSeed(), 0.f);
                if (!Home.bAvailable) continue;
                for (int32 Member = 0; Member < Home.Size; ++Member) {
                    Expected.Add({FVector::ZeroVector, Cell, Kind->SpeciesTag, static_cast<uint8>(Member)});
                }
            }
        }
    }
    if (!Test->TestTrue(TEXT("This habitat spans several passes"), Expected.Num() > 1)) return true;

    auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Run = [&](int32 Passes) {
        auto* Processor = NewObject<UMythicHabitatProcessor>(World);
        Processor->CallInitialize(World, Manager.AsShared());
        for (int32 Index = 0; Index < Passes; ++Index) {
            {
                UE::Mass::FProcessingContext Context(Manager.AsShared(), World->GetDeltaSeconds());
                UE::Mass::Executor::Run(*Processor, Context);
            }
            Manager.FlushCommands();
        }
    };
    const int32 Before = Registry.GetIdentityCount();
    const int32 Tracked = Census.GetTrackedEntityCount();
    {
        TGuardValue<int32> Single(GetMutableDefault<UMythicPopulationSettings>()->Ecology.HabitatWorkPerFrame, 1);
        Run(Expected.Num() + 1);
    }
    Test->TestEqual(TEXT("Two viewers draw one roster"), Registry.GetIdentityCount() - Before, Expected.Num());
    Test->TestEqual(TEXT("One live projection per occupant"), Census.GetTrackedEntityCount() - Tracked, Expected.Num());
    TSet<FMythicEntityId> Ids;
    uint16 Pack = 0;
    for (const auto& Slot : Expected) {
        const auto* Member = Registry.FindHabitatMember(Slot);
        const auto* Live = Member ? Census.FindLivePack(Member->Id) : nullptr;
        if (!Test->TestTrue(TEXT("Every member reached Mass once"), Live && !Ids.Contains(Member->Id))) return true;
        Ids.Add(Member->Id);
        if (!Slot.Member) Pack = *Live;
        else if (!Test->TestTrue(TEXT("A group split over frames retains one pack"), Pack && Pack == *Live)) return true;
    }
    Run(Expected.Num() + 1);
    Test->TestEqual(TEXT("Revisiting creates no new identities"), Registry.GetIdentityCount() - Before, Expected.Num());
    Test->TestEqual(TEXT("Revisiting creates no extra bodies"), Census.GetTrackedEntityCount() - Tracked, Expected.Num());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSharedHomesTest, "Mythic.Population.Admission.SharedHabitat",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSharedHomesTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FViewerWorld>();
    if (!Fixture->Start(*this, 2, 0.)) return false;
    const auto* Grid = Fixture->Game->GetWorld()->GetSubsystemChecked<UMythicLivingWorldSubsystem>()->GetTerritoryGrid();
    const FVector Center = Grid->CellToWorld({Grid->GetWidth() / 2, Grid->GetHeight() / 2});
    for (const auto* Viewer : Fixture->Viewers) Viewer->GetPawn()->SetActorLocation(Center);
    ADD_LATENT_AUTOMATION_COMMAND(FCheckSharedHomes(Fixture, this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEmptyTownTest, "Mythic.Population.Admission.NoParkedPawns",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEmptyTownTest::RunTest(const FString&) {
    FViewerWorld Fixture;
    if (!Fixture.Start(*this, 0, 0.)) return false;
    auto* World = Fixture.Game->GetWorld();
    const auto& Living = *World->GetSubsystemChecked<UMythicLivingWorldSubsystem>();
    if (!TestTrue(TEXT("Startup completed without viewers"), Living.IsSystemActive())) return false;
    TestFalse(TEXT("Starting the simulation parks no pawns"), bool(TActorIterator<APawn>(World)));
    TestEqual(TEXT("No authority leases before demand"), Living.NumActiveHusks(), 0);
    TestEqual(TEXT("Only GAS hosts warm on the server"), Living.NumHusks() > 0,
        UMythicPopulationSettings::Get().EmbodimentPool.WarmHusksPerAttack > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHydrationProgressTest, "Mythic.Population.Admission.DetailedSimulation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHydrationProgressTest::RunTest(const FString&) {
    FViewerWorld Fixture;
    if (!Fixture.Start(*this, 0, 0.)) return false;
    auto* World = Fixture.Game->GetWorld();
    auto& Living = *World->GetSubsystemChecked<UMythicLivingWorldSubsystem>();
    auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto& Policy = UMythicPopulationSettings::Get();
    FMythicNpcSpawnRequest Request;
    Request.Role = MythicTestIdentity::GuardRole();
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(Request.Location);
    MythicNpcSpawner::FSpawnPlan Roles;
    if (!TestTrue(TEXT("Resolve the guard role"), MythicNpcSpawner::Resolve(Living, Request, Roles))) return false;
    TArray<FMythicNpcSpawn> Residents;
    Residents.SetNum(FMath::Max(Policy.MindsPerPlayer, Policy.DemotionsPerPlayer) + Policy.PromotionsPerPlayer);
    for (auto& Resident : Residents) {
        if (!TestTrue(TEXT("Prepare a resident identity"), MythicNpcSpawner::PrepareSpawn(Living, Request, Roles, Resident))) return false;
    }
    const auto Entities = MythicNpcSpawner::CreateNpcs(Manager, Residents);
    if (!TestEqual(TEXT("Resident batch created"), Entities.Num(), Residents.Num())) return false;
    for (const auto Entity : Entities) {
        auto& State = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
        State.Score = Policy.Significance.PromotionThreshold + Policy.Significance.SignificanceHysteresisMargin;
        State.bDirty = false;
    }
    const auto NewProcessor = [&] {
        auto* Processor = NewObject<UMythicSignificanceProcessor>(World);
        Processor->CallInitialize(World, Manager.AsShared());
        return Processor;
    };
    const auto Step = [&](UMythicSignificanceProcessor& Processor) {
        {
            UE::Mass::FProcessingContext Context(Manager.AsShared(), World->GetDeltaSeconds());
            UE::Mass::Executor::Run(Processor, Context);
        }
        Manager.FlushCommands();
    };
    auto* Promote = NewProcessor();
    int32 Active = 0;
    for (int32 Pass = 0; Pass < Entities.Num() && Active < Entities.Num(); ++Pass) {
        Step(*Promote);
        int32 Count = 0;
        for (const auto Entity : Entities) {
            if (Manager.DoesEntityHaveElement<FMythicHydratedTag>(Entity)
                && Manager.GetFragmentDataPtr<FMythicPersonalityFragment>(Entity)
                && Manager.GetFragmentDataPtr<FMythicSocialFragment>(Entity)) ++Count;
        }
        if (!TestTrue(TEXT("Each pass respects the promotion budget"),
            Count - Active <= Policy.PromotionsPerPlayer)) return false;
        if (Count == Active) break;
        Active = Count;
    }
    if (!TestEqual(TEXT("A per-frame decision budget leaves no resident waiting forever"), Active, Residents.Num())) return false;

    // Holding the clock still proves a second census isn't needed to finish the queue.
    auto* Release = NewProcessor();
    FMassEntityHandle Witness;
    for (int32 Pass = 0; Pass < Entities.Num(); ++Pass) {
        Step(*Release);
        int32 Count = 0;
        for (const auto Entity : Entities) {
            if (!Manager.DoesEntityHaveElement<FMythicHydratedTag>(Entity)) continue;
            if (!Witness.IsSet()) {
                Witness = Entity;
                auto& State = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Witness);
                State.AddRelevantEvents(FMath::CeilToInt(Policy.Significance.EventCountFullScore));
            }
            ++Count;
        }
        if (!TestTrue(TEXT("Each frame respects the release budget"), Active - Count <= Policy.DemotionsPerPlayer)) return false;
        Active = Count;
        if (Active == 1) break;
    }
    Step(*Release);
    TestEqual(TEXT("All distant residents except the new witness returned to ambient simulation"), Active, 1);
    for (const auto Entity : Entities) {
        const bool bWitness = Entity == Witness;
        TestEqual(TEXT("A queued decision rechecks new events"), Manager.DoesEntityHaveElement<FMythicHydratedTag>(Entity), bWitness);
        TestEqual(TEXT("Social state follows the new tier"), Manager.DoesEntityHaveElement<FMythicSocialFragment>(Entity), bWitness);
        TestTrue(TEXT("The resident keeps its schedule"), Manager.DoesEntityHaveElement<FMythicScheduleFragment>(Entity));
    }
    TestFalse(TEXT("No pawn was needed"), bool(TActorIterator<APawn>(World)));
    TestEqual(TEXT("No ability host was needed"), Living.NumActiveHusks(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArrivalSightTest, "Mythic.World.PlayerArrival.MassSight",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArrivalSightTest::RunTest(const FString&) {
    FViewerWorld Fixture;
    const auto& Policy = UMythicIdentitySettings::Get().PlayerPlacement;
    if (!Fixture.Start(*this, 2, Policy.Join.Maximum)) return false;
    auto* World = Fixture.Game->GetWorld();
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    auto* Player = Fixture.Viewers[0]->GetPlayerState<AMythicPlayerState>();
    auto* Ally = Fixture.Viewers[1]->GetPawn().Get();
    FMythicNpcSpawnRequest Request;
    Request.Role = MythicTestIdentity::GuardRole();
    Request.Location = FVector::ForwardVector * Policy.Join.Maximum;
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
    MythicNpcSpawner::FSpawnPlan Roles;
    FMythicNpcSpawn Guard;
    if (!MythicNpcSpawner::Resolve(*Living, Request, Roles)
        || !MythicNpcSpawner::PrepareSpawn(*Living, Request, Roles, Guard)) return false;
    const auto Rows = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Guard, 1));
    if (!TestEqual(TEXT("One active guard"), Rows.Num(), 1)) return false;
    const auto Entity = Rows[0];
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Entity, Request.Location}});
    const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
    auto& Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity);
    if (!TestTrue(TEXT("The guard can engage without a lease"), Fight.Reach > 0.f && !Living->FindHusk(Entity))) return false;
    const auto Eye = Request.Location + FVector::UpVector * Shape.CenterHeightOffset;
    const auto Center = Eye + FVector::ForwardVector * Policy.Join.Minimum;
    double Proximity = 0.;
    const auto IsSafe = [&](TConstArrayView<APawn*> Party) {
        const FMythicNpcArrivalQuery Sight(*Player, Party, Center, Policy.Join.Maximum);
        return Sight.IsConcealed(Center, Proximity);
    };
    TestTrue(TEXT("A neutral guard allows the arrival"), IsSafe({}));
    const double Now = UMythicClockSubsystem::Now(*World);
    Fight.Remember(Ally->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId(), Now, true);
    TestTrue(TEXT("An order aimed elsewhere is not a threat to a solo visitor"), IsSafe({}));
    TestFalse(TEXT("The same order against a party member blocks the join"), IsSafe({Ally}));
    Fight.Remember(Player->GetPersistentEntityId(), Now, true);
    TestFalse(TEXT("An order against the returning player blocks the rise"), IsSafe({}));
    auto* Wall = World->SpawnActor<AActor>();
    auto* Barrier = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Barrier);
    Barrier->SetBoxExtent(FVector(Shape.Radius));
    Barrier->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Barrier->RegisterComponent();
    Wall->SetActorLocation((Center + Eye) * .5);
    TestTrue(TEXT("Solid cover allows the site but nearby danger still lowers its score"), IsSafe({}) && Proximity > 0.);
    Wall->Destroy();
    TestFalse(TEXT("Removing cover exposes the same site on retry"), IsSafe({}));
    TestFalse(TEXT("Scouting neither borrows nor requests a host"), Living->FindHusk(Entity) || Living->HasHuskDemand(Entity));
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckPlayerAdmission, TSharedPtr<FViewerWorld>, Fixture, FAutomationTestBase*, Test);

bool FCheckPlayerAdmission::Update() {
    if (Fixture->Created == GFrameCounter) return false;
    UWorld* World = Fixture->Game->GetWorld();
    const auto& Viewers = FMythicMassViewers::Read(*World);
    const auto& Policy = UMythicPopulationSettings::Get();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Test->TestTrue(TEXT("Real player views and shipped authority limits"),
        Policy.HasValidAdmission() && Mass && Viewers.NumPlayers() == Fixture->Viewers.Num())) return true;
    auto& Manager = Mass->GetMutableEntityManager();
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Brain = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const auto* Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Test->TestTrue(TEXT("A live authority owns the encounter"), Living && Living->IsSystemActive() && Brain && Cadence)) return true;
    const int32 Players = Viewers.NumPlayers();
    const auto& Slots = Brain->GetEngagements();
    const double Now = UMythicClockSubsystem::Now(*World);
    if (Fixture->Agents.IsEmpty()) {
        FMythicNpcSpawnRequest Request;
        for (const auto& [Id, Kind] : Living->GetCreatureSpeciesRows()) {
            if (Kind->Habitat != EMythicCreatureHabitat::Domestic && Living->GetKindRelations().Hunts(Living->GetKindRelations().FromSource(Id))) {
                Request.Kind = Kind->SpeciesTag;
                break;
            }
        }
        const auto& Rules = MythicEncounter::GetTuning().Utility;
        TArray<FMythicNpcSpawn> NpcRows;
        TArray<MythicNpcSpawner::FAgentSite> Sites;
        for (const auto* Controller : Fixture->Viewers) {
            const auto Center = Controller->GetPawn()->GetActorLocation();
            for (int32 Index = 0; Index < AttackersPerViewer; ++Index) {
                const double Angle = UE_DOUBLE_TWO_PI * Index / AttackersPerViewer;
                Request.Location = Center + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * Rules.MinimumAwarenessRange;
                Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
                Request.Seed = NpcRows.Num();
                if (!Test->TestTrue(TEXT("Shipped hunter"), MythicNpcSpawner::PrepareSpawn(*Living, Request, NpcRows.AddDefaulted_GetRef()))) return true;
                Sites.Add({{}, Request.Location});
            }
        }
        auto& Entities = Fixture->Agents;
        Entities = MythicNpcSpawner::CreateNpcs(Manager, NpcRows, EMythicNpcParts::Debug);
        if (!Test->TestEqual(TEXT("All hunters have real population records"), Entities.Num(), Sites.Num())) return true;
        for (int32 i = 0; i < Entities.Num(); ++i) Sites[i].Entity = Entities[i];
        MythicNpcSpawner::ActivateAgents(Manager, *Living, Sites);
        for (int32 i = 0; i < Entities.Num(); ++i) {
            const auto* Controller = Fixture->Viewers[i / AttackersPerViewer];
            const auto& Id = Controller->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId();
            auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entities[i]);
            if (!Test->TestTrue(TEXT("The agent can strike"), Fight && Fight->Reach > 0.f)) return true;
            // Stage each contender half a decision before contact, using its own stride and capsule.
            const auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entities[i]);
            const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entities[i]);
            const auto Center = Controller->GetPawn()->GetActorLocation();
            const auto Direction = (Sites[i].Position - Center).GetSafeNormal2D();
            const double Distance = Fight->Reach + Agent.TopSpeed() * Cadence->IntervalSeconds * 0.5;
            auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entities[i]);
            auto Frame = Pose.GetTransform();
            Frame.SetLocation(Center + Direction * Distance - FVector::UpVector * Shape.CenterHeightOffset);
            Pose.SetTransform(Frame);
            Fight->Remember(Id, Now, true);
        }
        auto* Processor = NewObject<UMythicNpcFightProcessor>(World);
        Processor->CallInitialize(World, Manager.AsShared());
        UE::Mass::FProcessingContext Context(Manager.AsShared(), Cadence->IntervalSeconds);
        UE::Mass::Executor::Run(*Processor, Context);
        Fixture->Deadline = FPlatformTime::Seconds() + Rules.OrderMemorySeconds;
    } else {
        Living->ServiceHusks(Manager, Now);
    }

    int32 Support = 0, Waiting = 0;
    TArray<int32> Active;
    Active.SetNumZeroed(Players);
    for (int32 i = 0; i < Fixture->Agents.Num(); ++i) {
        const int32 Player = i / AttackersPerViewer;
        const auto Entity = Fixture->Agents[i];
        const auto& Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
        const auto* Controller = Fixture->Viewers[Player];
        const auto& Target = Controller->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId();
        const bool bHolder = Slots.Holds(Id, Target);
        const auto* Body = Living->FindHusk(Entity);
        if (Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity).Opponent != Target || Living->FindEmbodiedActor(Entity)) {
            Test->AddError(TEXT("A fighter lost its player or acquired a pawn"));
            return true;
        }
        if (!Body) {
            if (bHolder) ++Waiting;
            continue;
        }
        if (!Test->TestTrue(TEXT("Each lease belongs to its living agent"), Body->GetEntityId() == Id && Body->GetMassSource() == Entity)) return true;
        ++Active[Player];
        if (!bHolder) ++Support;
    }
    if (!Test->TestEqual(TEXT("Supporters move without borrowing an ability system"), Support, 0)) return true;
    const auto& Pool = Policy.EmbodimentPool;
    const int32 Limit = Pool.HuskLimit(World->GetNetMode());
    const int32 MaxShare = FMath::Min(Pool.HusksPerPlayer, FMath::DivideAndRoundUp(Limit, Players));
    for (const int32 Count : Active) {
        if (!Test->TestTrue(TEXT("No viewer can borrow another player's places"), Count <= MaxShare)) return true;
    }
    if (Waiting && FPlatformTime::Seconds() < Fixture->Deadline) return false;
    Test->TestEqual(TEXT("Every approaching slot holder is ready within one order"), Waiting, 0);
    Test->TestTrue(TEXT("The host cap includes idle leases"), Living->NumHusks() <= Limit);
    for (const auto* Controller : Fixture->Viewers) {
        const auto& Target = Controller->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId();
        const auto Counts = Slots.Occupied(Target);
        const auto& Caps = UMythicDecisionSettings::Get().PlayerSlots;
        Test->TestTrue(TEXT("Each front and rear rank is occupied independently"),
            Counts.Melee == Caps.Melee && Counts.Flank == Caps.Flank && !Counts.Ranged);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHuskShareTest, "Mythic.Population.Admission.HuskShares",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHuskShareTest::RunTest(const FString&) {
    const auto& Pool = UMythicPopulationSettings::Get().EmbodimentPool;
    const int32 Max = Pool.HusksPerPlayer;
    for (const auto Mode : {NM_Standalone, NM_ListenServer, NM_DedicatedServer, NM_Client}) {
        for (int32 Small = 0; Small <= Max; ++Small) {
            int32 Demand[] = {Max + 1, Small, Max, 0};
            FMythicPopulationAdmission::ShareHusks(Mode, Demand);
            const int32 Available = FMath::Min(Pool.HuskLimit(Mode), Max * 2 + Small);
            const int32 Used = Demand[0] + Demand[1] + Demand[2] + Demand[3];
            if (Used != Available || Demand[3] != 0 || Demand[0] > Max || Demand[2] > Max
                || FMath::Abs(Demand[0] - Demand[2]) > 1 || Demand[1] > Small
                || (Demand[1] < Small && FMath::Abs(Demand[1] - Demand[0]) > 1)) {
                AddError(FString::Printf(TEXT("Unfair split at demand %d in mode %d"), Small, int32(Mode)));
                return false;
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPerPlayerAdmissionTest, "Mythic.Population.Admission.PerPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPerPlayerAdmissionTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FViewerWorld>();
    if (!Fixture->Start(*this, 4, UMythicPopulationSettings::Get().MaxPreparationDistance)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FCheckPlayerAdmission(Fixture, this));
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

    const auto Preparation = UMythicPopulationSettings::Get().Preparation();
    if (!TestTrue(TEXT("the shipped preparation policy is valid"), Preparation.IsValid())) {
        World->DestroyWorld(false);
        return false;
    }
    auto* Movement = Observer->GetCharacterMovement();
    TestEqual(TEXT("stationary observers prepare the minimum"), MythicPlacement::GetPreparationDistance(*Observer), Preparation.Minimum);
    if (Preparation.LookaheadSeconds > 0.f) {
        const double ToCap = (Preparation.Maximum - Preparation.Minimum) / Preparation.LookaheadSeconds;
        Movement->Velocity = FVector(ToCap * 0.5, 0., ToCap);
        TestEqual(TEXT("only horizontal movement contributes to the lead"),
            MythicPlacement::GetPreparationDistance(*Observer), FMath::Lerp(Preparation.Minimum, Preparation.Maximum, 0.5f));
        Movement->Velocity = FVector(ToCap, ToCap, 0.);
        TestEqual(TEXT("fast movement respects the authored ceiling"), MythicPlacement::GetPreparationDistance(*Observer), Preparation.Maximum);
    }
    auto Invalid = Preparation;
    Invalid.Maximum = Invalid.Minimum - 1.f;
    TestFalse(TEXT("inverted preparation bounds fail validation"), Invalid.IsValid());
    Invalid = Preparation;
    Invalid.LookaheadSeconds = std::numeric_limits<float>::quiet_NaN();
    TestFalse(TEXT("nonfinite anticipation fails validation"), Invalid.IsValid());
    auto Stationary = Preparation;
    Stationary.LookaheadSeconds = 0.f;
    TestEqual(TEXT("zero anticipation keeps the minimum"), Stationary.ForSpeed(Movement->Velocity.Size2D()), Preparation.Minimum);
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
        Fixed.NavExtent.Size2D() <= UMythicIdentitySettings::Get().FixedAnchorHorizontalTolerance
        && Fixed.NavExtent.Z == UMythicIdentitySettings::Get().GroundNavExtentZ);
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
    const auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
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
        UMythicHabitatProcessor::IsLivestockEligible(Anchor, *Wild));
    TestTrue(TEXT("An unrestricted livestock anchor accepts a domestic species"),
        UMythicHabitatProcessor::IsLivestockEligible(Anchor, Species));
    Anchor.Purpose = EMythicSpawnPointPurpose::Any;
    TestFalse(TEXT("General settlement anchors cannot populate livestock"),
        UMythicHabitatProcessor::IsLivestockEligible(Anchor, Species));
    Anchor.Purpose = EMythicSpawnPointPurpose::Livestock;
    Anchor.LivestockSpecies.AddTag(Domestic[1]->SpeciesTag);
    TestFalse(TEXT("A specific farm does not get an unrelated species"),
        UMythicHabitatProcessor::IsLivestockEligible(Anchor, Species));
    Anchor.LivestockSpecies.AddTag(Species.SpeciesTag);
    TestTrue(TEXT("A specific farm gets its authored species"),
        UMythicHabitatProcessor::IsLivestockEligible(Anchor, Species));
    Species.DomesticAnimalsPerAnchor = 0;
    TestFalse(TEXT("An authored zero herd size opts a species out of population"),
        UMythicHabitatProcessor::IsLivestockEligible(Anchor, Species));
    return true;
}
#endif
