#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "MassEntityView.h"
#include "GameFramework/Character.h"
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Camera/PlayerCameraManager.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Components/SceneComponent.h"
#include "Components/BoxComponent.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Components/StaticMeshComponent.h"
#include "MassCommonFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AbilitySystemComponent.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"

namespace {
struct FResidentViewWorld {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};

    UWorld* Start() {
        Game->InitializeStandalone();
        auto* World = Game->GetWorld();
        if (!World || !World->SetGameMode(FURL())) return nullptr;
        World->InitializeActorsForPlay(FURL());
        return World;
    }

    ~FResidentViewWorld() { DestroyOwnedAbilityTestWorld(Game.Get()); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyReleaseReturnTest, "Mythic.LivingWorld.Significance.PendingBodyRelease.ReturningObserver",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodyReleaseReturnTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FResidentViewWorld>();
    auto* Game = Fixture->Game.Get();
    Game->InitializeStandalone();
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Living || !Living->IsSystemActive() || !Mass) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(),
        FMythicSignificanceFragment::StaticStruct(),
        FMythicBodyReleaseFragment::StaticStruct(), FMythicActorDespawnRequestTag::StaticStruct(), FMythicCognitiveTag::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
    const auto Id = Living->GetPersistentNPCRegistry()->AllocateEntityIdentity(47, EMythicEntityIdentityProvenance::Runtime);
    MythicTestIdentity::Edit(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity)).EntityId = Id;
    Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity).Tier = EMythicSignificanceTier::Tier2_Cognitive;
    Manager.GetFragmentDataChecked<FMythicBodyReleaseFragment>(Entity).NextObserverCheck = World->GetTimeSeconds() + 60.;
    auto* Body = Living->AcquireEmbodiedActor(Entity, MythicPedFactory::GetKinds().LoadRoleBody(),
                                             FVector(1000,0,1000), FRotator::ZeroRotator);
    auto* PC = World->SpawnActor<APlayerController>();
    auto* Player = World->SpawnActor<ACharacter>(FVector(2500,0,1000), FRotator::ZeroRotator);
    if (!Body || !PC || !Player) return false;
    PC->Possess(Player);
    if (!TestTrue(TEXT("The authority observer possesses the returning pawn"), PC->GetPawn()==Player && World->GetNumPlayerControllers()>0)) return false;
    if (!TestTrue(TEXT("The returning NPC has a live body"), Living->ActivateEmbodiedActor(Entity, Body))) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Living, Mass, Entity, Id, Body, Frame = GFrameCounter] {
        if (GFrameCounter == Frame) return false;
        auto* TestWorld = Fixture->Game->GetWorld();
        auto& Entities = Mass->GetMutableEntityManager();
        auto* Processor = NewObject<UMythicActorSpawnProcessor>(TestWorld);
        Processor->CallInitialize(TestWorld, Entities.AsShared());
        {
            UE::Mass::FProcessingContext Context(Entities.AsShared(), .03f);
            UE::Mass::Executor::Run(*Processor, Context);
        }
        Entities.FlushCommands();
        TestFalse(TEXT("Returning viewer cancels the tagged release before the sight deadline"), FMassEntityView(Entities, Entity).HasTag<FMythicActorDespawnRequestTag>());
        TestNull(TEXT("The old retry no longer belongs to this body"), Entities.GetFragmentDataPtr<FMythicBodyReleaseFragment>(Entity));
        TestTrue(TEXT("Same live identity and actor survive"), Living->FindEmbodiedActor(Entity) == Body
            && Entities.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == Id);
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicResidentTraversalTest, "Mythic.LivingWorld.Schedule.DormantResidentTraversal",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicResidentTraversalTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("Authoritative schedule world is active"), Living && Living->IsSystemActive() && Mass)) {
        return false;
    }
    auto* Registry = Living->GetPersistentNPCRegistry();
    const auto Id = Registry->AllocateEntityIdentity(19, EMythicEntityIdentityProvenance::SettlementPopulation);
    FMythicResidentRecord Resident;
    Resident.Faction.Index = 0;
    Resident.RoleTag = MythicTestIdentity::GuardRole();
    Resident.HomeCell = FMythicCellCoord(3, 3);
    Resident.WorkCell = Resident.LastCell = FMythicCellCoord(4, 4);
    if (!TestTrue(TEXT("Registered durable resident"), Registry->AddResident(Id, Resident))) {
        return false;
    }
    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicScheduleFragment::StaticStruct(),
        FMythicSignificanceFragment::StaticStruct(), FMythicNPCTag::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
    {
        auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        auto& Inputs = MythicTestIdentity::Edit(Identity);
        Inputs.EntityId = Id;
        Inputs.NameSeed = 19;
        Inputs.Faction = Resident.Faction;
        Identity.Cell = Resident.WorkCell;
        Identity.bHasSpawnOverride = true;
        auto& Schedule = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity);
        Schedule.HomeCell = Resident.HomeCell;
        Schedule.WorkCell = Resident.WorkCell;
    }
    auto* Processor = NewObject<UMythicScheduleTransitionProcessor>(World);
    Processor->CallInitialize(World, Manager.AsShared());
    auto Advance = [&](double Now) {
        World->TimeSeconds = Now;
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
        UE::Mass::Executor::Run(*Processor, Context);
    };
    auto Cell = [&] { return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).Cell; };
    Advance(1.);
    const double Arrival = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity).TravelArrivalTime;
    if (!TestTrue(TEXT("An off-body resident schedules a distance-based walk"), Arrival > 1.)) {
        return false;
    }
    Advance(Arrival - .01);
    TestTrue(TEXT("The resident cannot arrive before their travel time"), Cell() == Resident.WorkCell);
    Manager.AddTagToEntity(Entity, FMythicActorSpawnRequestTag::StaticStruct());
    Advance(Arrival + 1.);
    TestTrue(TEXT("A pending body owns the handoff cell"), Cell() == Resident.WorkCell);
    const auto* Grid = Living->GetTerritoryGrid();
    MythicPedFactory::ActivateAgents(Manager, *Living, {{Entity, Grid->CellToWorld(Cell())}});
    Advance(Arrival + 2.);
    const auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
    TestTrue(TEXT("An agent waiting for a body walks home without skipping a cell"),
        Agent && Agent->bTravel && Agent->Destination == Grid->CellToWorld(Resident.HomeCell) && Cell() == Resident.WorkCell);
    MythicPedFactory::ReleaseAgents(Manager, {Entity});
    Manager.RemoveTagFromEntity(Entity, FMythicActorSpawnRequestTag::StaticStruct());
    Advance(Arrival + 3.);
    const double Resumed = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity).TravelArrivalTime;
    TestTrue(TEXT("Movement restarts from the held cell"), Resumed > Arrival + 3.);
    Advance(Resumed + .01);
    TestTrue(TEXT("Actual Mass processing moved the same resident home"), Cell() == Resident.HomeCell);
    TestTrue(TEXT("The authority registry agrees immediately"), Registry->FindResident(Id)->LastCell == Cell());
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    TestTrue(TEXT("Prior placement was discarded, identity stayed stable"), !Identity.bHasSpawnOverride && Identity.GetEntityId() == Id);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Registry->Serialize(Writer);
    FMemoryReader Reader(Bytes);
    auto* Loaded = NewObject<UMythicPersistentNPCRegistry>();
    Loaded->Serialize(Reader);
    const auto* Saved = Loaded->FindResident(Id);
    TestTrue(TEXT("A save keeps the actual cell and both authored anchors"),
        !Reader.IsError() && Saved && Saved->LastCell == Resident.HomeCell && Saved->HomeCell == Resident.HomeCell && Saved->WorkCell == Resident.WorkCell);
    Manager.DestroyEntity(Entity);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHumanoidViewLeaseTest, "Mythic.LivingWorld.Replication.HumanoidViewLease",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHumanoidViewLeaseTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    auto* Registry = UWorld::GetSubsystem<UMythicEntityPresentationRegistry>(World);
    if (!Registry) return false;
    auto CreateView = [&]() {
        auto* Owner = World->SpawnActor<APlayerController>();
        auto* View = NewObject<UMythicMassHumanoidView>(Owner);
        Owner->AddInstanceComponent(View);
        View->RegisterComponent();
        return View;
    };
    auto* Viewer = CreateView();
    auto* Other = CreateView();
    FMythicMassHumanoidSample Sample;
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    Sample.Instance = Registry->AllocateAuthorityInstance(Id);
    Sample.Outfit.Incarnation = FGuid::NewGuid();
    Sample.Outfit.Revision = 1;
    Sample.MotionEpoch = 19;
    Sample.bEmbodied = true;
    const TArray<const FMythicMassHumanoidSample*> Selected{&Sample};
    Viewer->SetVisible(Selected, {});
    TestTrue(TEXT("Publishing a row does not suppress its actor"), !Viewer->IsConfirmed(Sample.Instance));
    const auto First = FMythicMassHumanoidAck::FromSample(Sample);
    Other->ServerSubmitRendered_Implementation({First});
    TestTrue(TEXT("Another connection cannot confirm a row it never received"), !Other->IsConfirmed(Sample.Instance));
    Viewer->ServerSubmitRendered_Implementation({First});
    TestTrue(TEXT("The recipient confirmed its complete current look and motion epoch"), Viewer->IsConfirmed(Sample.Instance));
    World->TimeSeconds += 3.;
    Viewer->ServerRenewRendered_Implementation();
    World->TimeSeconds += 3.;
    TestTrue(TEXT("An ordered heartbeat renews a current rendered set"), Viewer->IsConfirmed(Sample.Instance));
    Sample.LastBraceServerTime = 3.25f;
    Viewer->SetVisible(Selected, {});
    TestTrue(TEXT("A landing reaches the existing owner row without invalidating its outfit and motion lease"),
        Viewer->GetVisible().Num() == 1 && Viewer->GetVisible()[0].LastBraceServerTime == Sample.LastBraceServerTime
        && Viewer->IsConfirmed(Sample.Instance));
    ++Sample.Outfit.Revision;
    Viewer->SetVisible(Selected, {});
    Viewer->ServerSubmitRendered_Implementation({First});
    TestTrue(TEXT("Changing the outfit revokes the prior lease"), !Viewer->IsConfirmed(Sample.Instance));
    auto Second = FMythicMassHumanoidAck::FromSample(Sample);
    Second.OutfitIncarnation = FGuid::NewGuid();
    Viewer->ServerSubmitRendered_Implementation({Second});
    TestTrue(TEXT("The same revision in a different outfit incarnation is stale"), !Viewer->IsConfirmed(Sample.Instance));
    Second = FMythicMassHumanoidAck::FromSample(Sample);
    Viewer->ServerSubmitRendered_Implementation({Second});
    ++Sample.MotionEpoch;
    Viewer->SetVisible(Selected, {});
    Viewer->ServerSubmitRendered_Implementation({Second});
    TestTrue(TEXT("Teleporting requires proof for the new motion epoch"), !Viewer->IsConfirmed(Sample.Instance));
    const auto Current = FMythicMassHumanoidAck::FromSample(Sample);
    Viewer->ServerSubmitRendered_Implementation({Current});
    Viewer->SetVisible(Selected, {Sample.Instance});
    TestTrue(TEXT("The acknowledged row stays visible while the near body returns"),
        Viewer->GetVisible().Num() == 1 && Viewer->GetVisible()[0].bNeedsBody && Viewer->IsConfirmed(Sample.Instance));
    Viewer->ServerSubmitRendered_Implementation({});
    TestTrue(TEXT("Client renderer removal revokes its lease immediately"), !Viewer->IsConfirmed(Sample.Instance));
    Viewer->ServerSubmitRendered_Implementation({Current});
    World->TimeSeconds += 5.;
    TestTrue(TEXT("A lost client heartbeat expires"), !Viewer->IsConfirmed(Sample.Instance));
    Viewer->ServerRenewRendered_Implementation();
    TestFalse(TEXT("A heartbeat cannot revive an expired set"), Viewer->IsConfirmed(Sample.Instance));
    Viewer->ServerSubmitRendered_Implementation({Current});
    TestTrue(TEXT("Fresh proof restores the viewer after expiration"), Viewer->IsConfirmed(Sample.Instance));
    Sample.bEmbodied = false;
    Viewer->SetVisible(Selected, {Sample.Instance});
    Viewer->ServerSubmitRendered_Implementation({Current});
    TestFalse(TEXT("A moving-body acknowledgement cannot confirm the retained ground pose"), Viewer->IsConfirmed(Sample.Instance));
    const auto Resting = FMythicMassHumanoidAck::FromSample(Sample);
    Viewer->ServerSubmitRendered_Implementation({Resting});
    const auto Replacement = Registry->AllocateAuthorityInstance(Id);
    Viewer->LinkReplacement(Sample.Instance, Replacement);
    TestTrue(TEXT("An already confirmed viewer receives its exact pending replacement before the new channel"),
        Viewer->GetVisible()[0].ReplacementInstance == Replacement && Viewer->PendingMappings.Contains(Replacement));
    TestFalse(TEXT("A delayed alias cannot admit an unrelated second native visual"), Viewer->HasAcknowledgedReplacement(Sample.Instance, Replacement));
    const auto Linked = FMythicMassHumanoidAck::FromSample(Viewer->GetVisible()[0]);
    Viewer->ServerSubmitRendered_Implementation({Linked});
    TestTrue(TEXT("Confirming the alias releases the replacement channel and keeps the old native draw"),
        !Viewer->PendingMappings.Contains(Replacement) && Viewer->IsConfirmed(Sample.Instance));
    TestTrue(TEXT("Only the acknowledged public generation can take over the predecessor's tracks"), Viewer->HasAcknowledgedReplacement(Sample.Instance, Replacement));
    Viewer->SetVisible({}, {});
    Viewer->ServerSubmitRendered_Implementation({Current});
    TestTrue(TEXT("Revoked interest cannot be restored by stale network acknowledgments"),
        Viewer->GetVisible().IsEmpty() && !Viewer->IsConfirmed(Sample.Instance));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRetainedHumanoidTest, "Mythic.LivingWorld.Replication.NearRetainedHumanoid",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRetainedHumanoidTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FResidentViewWorld>();
    auto* Game = Fixture->Game.Get();
    Game->InitializeStandalone();
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Interest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto* Public = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!Interest || !Mass || !Public || !Living || !Living->IsSystemActive()) return false;
    auto* Registry = Living->GetPersistentNPCRegistry();
    auto& Manager = Mass->GetMutableEntityManager();
    const auto Id = Registry->AllocateEntityIdentity(285, EMythicEntityIdentityProvenance::SettlementPopulation);
    const FMythicCellCoord Cell(1, 3);
    const FVector Center(18000, 8000, 740);
    const UScriptStruct* Types[] = {FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Types)));
    auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    MythicTestIdentity::Edit(Identity).EntityId = Id;
    Identity.Cell = Cell;
    auto* Base = World->SpawnActor<AActor>();
    auto* Floor = NewObject<UBoxComponent>(Base);
    Base->SetRootComponent(Floor);
    Floor->SetMobility(EComponentMobility::Static);
    Floor->RegisterComponent();
    auto& Entry = Interest->Retained.Add(Entity);
    Entry.Identity = Id;
    Entry.Cell = Cell;
    Entry.BodyTransform = FTransform(Center);
    Entry.Floor = Floor;
    Entry.FloorTransform = Floor->GetComponentTransform();
    auto& Sample = Entry.Sample;
    Sample.Instance = Public->AllocateAuthorityInstance(Id);
    Sample.Outfit.Incarnation = FGuid::NewGuid();
    Sample.Outfit.Revision = 1;
    Sample.Outfit.Frame = TEXT("TestFrame");
    Sample.Outfit.Parts.AddDefaulted();
    Sample.MotionEpoch = 23;
    Sample.Location = Center - FVector(0,0,90);
    auto SpawnViewer = [&](float Distance) {
        auto* PC = World->SpawnActor<APlayerController>();
        auto* View = NewObject<UMythicMassHumanoidView>(PC);
        PC->AddInstanceComponent(View);
        View->RegisterComponent();
        PC->Possess(World->SpawnActor<ACharacter>(Center + FVector(Distance,0,0), FRotator::ZeroRotator));
        return PC;
    };
    auto* Entering = SpawnViewer(640.f);
    auto* Returning = SpawnViewer(6000.f);
    auto* NearView = Entering->FindComponentByClass<UMythicMassHumanoidView>();
    auto* FarView = Returning->FindComponentByClass<UMythicMassHumanoidView>();
    const auto Ack = FMythicMassHumanoidAck::FromSample(Sample);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Interest, Living, Mass, Registry, Entity, Id, Cell,
        Floor, Entering, Returning, NearView, FarView, Center, Ack, Frame = GFrameCounter, bReturning = false]() mutable {
        if (GFrameCounter == Frame) return false;
        Interest->Refresh();
        if (!bReturning) {
            if (!TestTrue(TEXT("A new close observer gets a grounded row while awaiting a body"),
                NearView->GetVisible().Num() == 1 && NearView->GetVisible()[0].bNeedsBody && FarView->GetVisible().Num() == 1)) return true;
            FarView->ServerSubmitRendered_Implementation({Ack});
            Returning->GetPawn()->SetActorLocation(Center + FVector(750,0,0));
            Frame = GFrameCounter;
            bReturning = true;
            return false;
        }
        auto* TestWorld = Fixture->Game->GetWorld();
        auto& Entities = Mass->GetMutableEntityManager();
        auto Proven = [&](APlayerController* Viewer, const FVector& Position, const AMythicNPCCharacter* Body = nullptr) {
            return Interest->IsRestingRepresentationConfirmed(Entity, Id, Cell, Position, *Viewer, Body);
        };
        TestTrue(TEXT("Returning eyes retain their existing close row and current proof"), Proven(Returning, Center) && FarView->GetVisible().Num() == 1 && FarView->GetVisible()[0].bNeedsBody);
        TestEqual(TEXT("Two observers request one returning individual across views"), Interest->GetNearReturningCount(), 1);
        TestFalse(TEXT("Another viewer's ACK cannot waive a new observer's placement check"), Proven(Entering, Center));
        NearView->ServerSubmitRendered_Implementation({Ack});
        TestTrue(TEXT("A complete new close draw can confirm the identical grounded location"), Proven(Entering, Center));
        TestFalse(TEXT("The same outfit cannot authorize a different capsule placement"), Proven(Entering, Center + FVector(5,0,0)));
        auto* Prepared = Living->AcquireEmbodiedActor(Entity, MythicPedFactory::GetKinds().LoadRoleBody(), Center, FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("A prepared body exists"), Prepared)) return true;
        auto* Appearance = Prepared->FindComponentByClass<UMythicAppearanceRenderer>();
        if (!TestNotNull(TEXT("The body has its appearance renderer"), Appearance)) return true;
        TestFalse(TEXT("A prepared body without the retained outfit cannot waive concealment"), Proven(Entering, Center, Prepared));
        if (!TestTrue(TEXT("The prepared body can return to the pool"), Living->ReleaseEmbodiedActor(Entity, Prepared))) return true;
        auto& CurrentIdentity = Entities.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        CurrentIdentity.Cell = FMythicCellCoord(2, 3);
        TestFalse(TEXT("Canonical movement invalidates a draw before the interest timer runs"), Proven(Entering, Center));
        CurrentIdentity.Cell = Cell;
        Floor->SetMobility(EComponentMobility::Movable);
        TestFalse(TEXT("A former static base cannot confirm current ground"), Proven(Entering, Center));
        Floor->SetMobility(EComponentMobility::Static);
        if (!TestTrue(TEXT("The authority records and publishes the retained person's death"),
                Registry->RegisterDeath(Id, {}, {}, Cell, UMythicClockSubsystem::Now(*TestWorld)) && MythicMass::MarkDead(*TestWorld, Entity, Id))) return true;
        TestFalse(TEXT("A permanent death invalidates a grounded ACK immediately"), Proven(Entering, Center));
        TestTrue(TEXT("Died withdraws both rows before either view refreshes"), NearView->GetVisible().IsEmpty() && FarView->GetVisible().IsEmpty());
        Interest->Refresh();
        TestEqual(TEXT("No capacity stays reserved for a deceased resident"), Interest->GetNearReturningCount(), 0);
        Entities.DestroyEntity(Entity);
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTravelerArrivalTest, "Mythic.LivingWorld.Travel.DurableArrival",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTravelerArrivalTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    auto* Registry = Living->GetPersistentNPCRegistry();
    const UScriptStruct* Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicScheduleFragment::StaticStruct(),
        FMythicTravelerFragment::StaticStruct(), FMythicSignificanceFragment::StaticStruct(), FMythicTravelerTag::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
    auto& Source = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto Id = Registry->AllocateEntityIdentity(19, EMythicEntityIdentityProvenance::RouteTraveler);
    auto& Inputs = MythicTestIdentity::Edit(Source);
    Inputs.NameSeed = 19;
    Inputs.EntityId = Id;
    Inputs.RoleTag = MythicTestIdentity::GuardRole();
    Inputs.Faction.Index = 0;
    Inputs.VisualArchetype = 3;
    Inputs.DemographicFlags = 2;
    const FMythicCellCoord Destination(4, 7);
    Source.Cell = Destination;
    Manager.GetFragmentDataChecked<FMythicTravelerFragment>(Entity).DestinationCell = Destination;
    Registry->MarkRetainedByLearnedDossier(Id);
    auto* Processor = NewObject<UMythicTravelerRouteProcessor>(World);
    Processor->CallInitialize(World, Manager.AsShared());
    {
        UE::Mass::FProcessingContext Context(Manager.AsShared(), 1000.f);
        UE::Mass::Executor::Run(*Processor, Context);
    }
    Manager.FlushCommands();
    TestTrue(TEXT("A durable arrival keeps its Mass identity and releases route ownership"), Manager.IsEntityValid(Entity)
        && !Manager.GetFragmentDataPtr<FMythicTravelerFragment>(Entity) && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == Id);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Registry->Serialize(Writer);
    FMemoryReader Reader(Bytes);
    auto* Loaded = NewObject<UMythicPersistentNPCRegistry>();
    Loaded->Serialize(Reader);
    const auto* Row = Loaded->FindResident(Id);
    const auto* Identity = Loaded->FindIdentityRecord(Id);
    TestTrue(TEXT("The destination roster can project the same known traveler after a reload"),
        Row && Identity && !Reader.IsError() && Row->LastCell == Destination && Row->WorkCell == Destination && Row->HomeCell == Destination
        && Row->RoleTag == MythicTestIdentity::GuardRole() && Row->VisualArchetype == 3 && Row->DemographicFlags == 2
        && Identity->Provenance == EMythicEntityIdentityProvenance::RouteTraveler && Identity->NameSeed == 19
        && Loaded->IsRetainedByLearnedDossier(Id) && Loaded->FindResidentsAtHome(Destination).Contains(Id));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDesignerRestoreTest, "Mythic.LivingWorld.DesignerSpawner.RestoreLivingIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDesignerRestoreTest::RunTest(const FString&) {
    {
        TArray<uint8> StaleBytes;
        FMemoryWriter Writer(StaleBytes);
        int32 Version = UMythicDesignerSpawnerRegistry::SaveVersion - 1, Count = 0;
        Writer << Version << Count;
        FMemoryReader Reader(StaleBytes);
        NewObject<UMythicDesignerSpawnerRegistry>()->Serialize(Reader);
        TestTrue(TEXT("A designer spawner save of another version is refused"), Reader.IsError());
    }
    FResidentViewWorld Fixture;
    auto* World = Fixture.Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Registry = Living->GetDesignerSpawnerRegistry();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const FName Key(TEXT("RestoreTest"));
    const FTransform Spawn(FVector(35000., 42000., 15000.));
    auto* Spawner = World->SpawnActorDeferred<AMythicDesignerSpawner>(AMythicDesignerSpawner::StaticClass(), Spawn);
    Spawner->DesignerId = Key;
    Spawner->ResidentRole = MythicTestIdentity::CivilianRole();
    Spawner->Faction = FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"));
    Spawner->FinishSpawning(Spawn);
    TestTrue(TEXT("The source keeps its authored capsule centre"), Spawner->GetActorTransform().Equals(Spawn));
    Spawner->TickEvaluate();
    if (!TestEqual(TEXT("The source created one resident"), Spawner->GetLiveCount(), 1)) return false;
    const auto First = Registry->Find(Key)->Alive[0];
    const auto Id = First.EntityId;
    auto* Records = Living->GetPersistentNPCRegistry();
    const auto* Resident = Records->FindResident(Id);
    const auto* Record = Records->FindIdentityRecord(Id);
    const auto Cell = Living->GetTerritoryGrid()->WorldToCell(Spawn.GetLocation());
    FMythicPlacementParams Placement;
    MythicPlacement::SetCapsuleDimensions(Living->GetRoleBodyClass(), Placement);
    const FVector Lift = FVector::UpVector * (Placement.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance);
    const FVector Feet = Spawn.GetLocation() - Lift;
    TestTrue(TEXT("The designer's resident has a real schedule, a faction and a role"),
        Resident && Record && Record->Provenance == EMythicEntityIdentityProvenance::DesignerSpawner
        && Resident->RoleTag == Spawner->ResidentRole && Resident->Faction.IsValid() && Resident->HomeCell == Cell
        && Manager.GetFragmentDataChecked<FMythicScheduleFragment>(First.Entity).HomeCell == Cell
        && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(First.Entity).GetEntityId() == Id
        && Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(First.Entity)
        && First.Placement.GetLocation().Equals(Feet, 1.));
    MythicPedFactory::ActivateAgents(Manager, *Living, {{First.Entity, Feet}});
    auto* Host = Living->ClaimHit(First.Entity, Id);
    if (!TestNotNull(TEXT("A real hit leases GAS to the designer's resident"), Host)) return false;
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    TestTrue(TEXT("Combat and presentation share the resident without an NPC pawn"),
        Host->GetMassSource() == First.Entity && Host->GetEntityId() == Id && Views->Find(First.Entity)
        && !Living->FindEmbodiedActor(First.Entity));
    if (!Views->Find(First.Entity)) return false;
    const auto PreviousInstance = Views->Find(First.Entity)->Frame.Instance;
    TestTrue(TEXT("A public presentation resolves the active Mass entity"), Views->Resolve(PreviousInstance) == First.Entity);
    FMythicCondition Wound;
    if (!Wound.Capture(Host->Abilities())) return false;
    Wound.Health.Value /= 2.f;
    Wound.Needs.Hydration.Value /= 2.f;
    if (!Wound.Restore(Host->Abilities())) return false;

    const FVector Moved = Feet + FVector(320., -144., 0.);
    Manager.GetFragmentDataChecked<FTransformFragment>(First.Entity).GetMutableTransform().SetLocation(Moved);
    auto* Building = World->SpawnActor<AActor>();
    auto* Roof = NewObject<UStaticMeshComponent>(Building);
    Building->SetRootComponent(Roof);
    Roof->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Roof->SetWorldLocation(Moved + Lift + FVector::UpVector * 400.);
    Roof->SetWorldScale3D(FVector(6., 6., .2));
    Roof->SetCollisionProfileName(TEXT("BlockAll"));
    Roof->RegisterComponent();
    Spawner->bUseExactPlacedTransform = false;
    TestEqual(TEXT("The outdoor spawn search would reject the resident's new indoor location"),
        MythicPlacement::CheckSpawn(World, Placement, Moved + Lift), EMythicSpawnPlacementResult::Protected);

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!TestFalse(TEXT("The full world save succeeded"), Writer.IsError())) return false;
    FMemoryReader Reader(Bytes);
    Living->LoadLivingWorld(Reader);
    if (!TestTrue(TEXT("The timeline change removed the old row and its public instance"),
        !Reader.IsError() && !Manager.IsEntityValid(First.Entity) && !Views->Find(First.Entity)
        && !Views->Resolve(PreviousInstance).IsSet() && !FMythicEntityPresentationView(World, PreviousInstance).IsValid())) return false;
    Spawner->TickEvaluate();
    if (!TestEqual(TEXT("The max-once spawner restored one resident"), Spawner->GetLiveCount(), 1)) return false;
    const auto Second = Registry->Find(Key)->Alive[0];
    if (!TestTrue(TEXT("An existing indoor resident keeps the same identity, location and spawn count"),
        Registry->Find(Key)->SpawnsEver == 1 && Second.EntityId == Id && Manager.IsEntityValid(Second.Entity)
        && Second.Placement.GetLocation().Equals(Moved, 1.) && Records->FindResident(Id))) return false;

    MythicPedFactory::ActivateAgents(Manager, *Living, {{Second.Entity, Second.Placement.GetLocation()}});
    auto* Rebound = Living->ClaimHit(Second.Entity, Id);
    if (!TestNotNull(TEXT("The restored resident accepts a hit"), Rebound)) return false;
    FMythicCondition Restored;
    if (!Restored.Capture(Rebound->Abilities())) return false;
    TestEqual(TEXT("The wound survived"), Restored.Health.Value, Wound.Health.Value, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("Hydration survived"), Restored.Needs.Hydration.Value, Wound.Needs.Hydration.Value, UE_KINDA_SMALL_NUMBER);
    Spawner->Destroy();
    TestTrue(TEXT("Unloading the source leaves the resident in the world"), Manager.IsEntityActive(Second.Entity)
        && Registry->Owns(Id) && Living->TryRetireEntityIdentity(Id) == EMythicEntityRetirementResult::RetainedByDurableReference);
    FGameplayEventData Death;
    Death.EventTag = GAS_EVENT_DEATH;
    Death.Target = Rebound;
    Rebound->Abilities().HandleGameplayEvent(Death.EventTag, &Death);
    Manager.FlushCommands();
    const auto* State = Registry->Find(Key);
    TestTrue(TEXT("Combat closes the final life even while the source is unloaded"),
        !Registry->Owns(Id) && Records->IsPermaDead(Id) && State && State->Alive.IsEmpty() && State->bPermaDead && State->SpawnsEver == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPracticeTargetTest, "Mythic.LivingWorld.DesignerSpawner.PracticeTarget",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPracticeTargetTest::RunTest(const FString&) {
    FResidentViewWorld Fixture;
    auto* World = Fixture.Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Registry = Living->GetDesignerSpawnerRegistry();
    auto* Records = Living->GetPersistentNPCRegistry();
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    FMythicPlacementParams Placement;
    MythicPlacement::SetCapsuleDimensions(Living->GetRoleBodyClass(), Placement);
    const FTransform Spawn(FVector(35000., 42000., 15000.));
    const FName PracticeKey(TEXT("PracticeTest"));
    auto* Post = World->SpawnActorDeferred<AMythicDesignerSpawner>(AMythicDesignerSpawner::StaticClass(), Spawn);
    Post->DesignerId = PracticeKey;
    Post->NamedType = MythicTestIdentity::TrainingTargetType();
    Post->AuthoredWorldIdentityGuid = FGuid::NewGuid();
    Post->FinishSpawning(Spawn);
    Post->TickEvaluate();
    if (!TestEqual(TEXT("An exact catalog placement supplies its own role"), Post->GetLiveCount(), 1)) return false;
    const auto Practice = Registry->Find(PracticeKey)->Alive[0];
    const auto* Target = Records->FindResident(Practice.EntityId);
    TestTrue(TEXT("The training target has no employer or inventory"), Target && !Target->Faction.IsValid()
        && Target->Possessions.IsEmpty() && Practice.bStationary && Practice.NamedType == Post->NamedType);
    MythicPedFactory::ActivateAgents(Manager, *Living, {{Practice.Entity, Practice.Placement.GetLocation()}});
    const auto* Shown = Views->Find(Practice.Entity);
    if (!TestTrue(TEXT("A mounted post needs no outfit or skeletal draw"), Shown && Shown->Frame.bStationaryMesh
        && Shown->Frame.Outfit.Parts.IsEmpty() && Shown->Frame.Cover().IsValid())) return false;
    const auto Instance = Shown->Frame.Instance;
    const FMythicEntityPresentationView Projection(World, Instance);
    TestTrue(TEXT("A posted target publishes only its public cover and a head anchor"),
        Projection.IsValid() && !Projection.GetOwner() && Projection.GetPublicIdentitySnapshot().IsActive()
        && Projection.GetPublicIdentitySnapshot().PublicKindTag == MythicEntityPresentationTags::EntityKindConstruct
        && Projection.GetPresentationAnchorWorldLocation().Z > Practice.Placement.GetLocation().Z);
    auto* Viewer = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    auto* Pawn = World->SpawnActor<ACharacter>(Spawn.GetLocation() - FVector::ForwardVector * Placement.CapsuleHalfHeight * 2.,
        FRotator::ZeroRotator);
    if (!Viewer || !Pawn) return false;
    Viewer->Possess(Pawn);
    Viewer->SetControlRotation((Projection.GetPresentationAnchorWorldLocation() - Pawn->GetPawnViewLocation()).Rotation());
    Viewer->SetViewTarget(Pawn);
    if (Viewer->PlayerCameraManager) Viewer->PlayerCameraManager->UpdateCamera(0.f);
    auto* Player = Viewer->GetPlayerState<AMythicPlayerState>();
    auto* Grants = Player ? Player->GetEntityActionGrantComponent() : nullptr;
    if (!TestNotNull(TEXT("The viewer owns an action ledger"), Grants)) return false;
    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Fixture.Game.Get()));
    Notices->Bind(Viewer);
    Viewer->ServerRequestContextActionOfferRefresh(Instance);
    TArray<FMythicReplicatedContextActionGrant> Actions;
    Grants->GatherCurrentActionGrantsForSubject(Instance, Actions);
    if (!TestTrue(TEXT("A nearby player can read the post without borrowing a combat body"),
        Actions.Num() == 1 && Actions[0].ActionTag == FGameplayTag::RequestGameplayTag(TEXT("Context.Action.NPC.Read"))
        && !Living->FindHusk(Practice.Entity))) return false;
    const auto& Action = Actions[0];
    Viewer->ServerExecuteContextAction(Instance, Action.ActionTag, Action.OfferRevision);
    if (!TestTrue(TEXT("The instructions reach the owner"), Notices->NoticeCount == 1
        && Notices->LastNotice.Kind == EMythicNoticeKind::Dialogue && !Notices->LastNotice.Text.IsEmpty())) return false;
    Viewer->ServerExecuteContextAction(Instance, Action.ActionTag, Action.OfferRevision);
    TestTrue(TEXT("Replaying the same grant is rejected"), Notices->NoticeCount == 2 && Notices->LastNotice.Kind == EMythicNoticeKind::Warning);
    Viewer->ServerRequestContextActionOfferRefresh({});
    auto* Body = Living->ClaimHit(Practice.Entity, Practice.EntityId);
    if (!TestNotNull(TEXT("Practice uses the same combat pool"), Body)) return false;
    auto* Life = UMythicLifeComponent::FindHealthComponent(Body);
    if (!TestTrue(TEXT("Practice is a property of the active lease"), Life && Life->IsPracticeTarget() && Life->GetMaxHealth() > 0.f)) return false;
    UMythicDamageApplication::ApplyWorldBoundary(*Body, Life->GetMaxHealth() * .5f);
    TestTrue(TEXT("Damage is visible before depletion"), Life->GetHealth() > 0.f && Life->GetHealth() < Life->GetMaxHealth());
    const auto Wounded = FMythicEntityPresentationView(World, Instance).GetPublicVitalitySnapshot();
    TestTrue(TEXT("Injury publishes fractional vitality tied to the same instance"), Wounded.IsCurrentFor(Instance)
        && Wounded.HealthFractionQuantized > 0 && Wounded.HealthFractionQuantized < MAX_uint8);
    for (int32 Attempt = 0; Attempt < 2; ++Attempt) {
        UMythicDamageApplication::ApplyWorldBoundary(*Body, Life->GetMaxHealth());
        Manager.FlushCommands();
        if (!TestTrue(TEXT("A depleted target stays alive on the same lease and refills"),
            Registry->Owns(Practice.EntityId) && !Records->IsPermaDead(Practice.EntityId)
            && Manager.IsEntityActive(Practice.Entity) && !Life->IsDead() && Life->GetHealth() == Life->GetMaxHealth()
            && Registry->Find(PracticeKey)->SpawnsEver == 1
            && FMythicEntityPresentationView(World, Instance).GetPublicHealthFraction() == 1.f)) return false;
    }
    return true;
}
#endif
