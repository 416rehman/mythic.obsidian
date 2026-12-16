#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Processors/MythicHusbandryProcessor.h"
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "MassLODFragments.h"
#include "MassNavigationProcessors.h"
#include "MassNavigationFragments.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "MassEntityView.h"
#include "GameFramework/Character.h"
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassSignals.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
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
#include "Settings/MythicClockSettings.h"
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
#include "Settings/MythicWorldSimulationSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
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
        Inputs.RoleTag = Resident.RoleTag;
        Inputs.KindTag = MythicPedFactory::GetKinds().RoleKind->Profile.SpeciesTag;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAmbientKindsTest, "Mythic.LivingWorld.Mass.Presentation.AmbientKinds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAmbientKindsTest::RunTest(const FString&) {
    FResidentViewWorld Fixture;
    auto* World = Fixture.Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    TArray<FMythicCreaturePedData> Population;
    TArray<MythicPedFactory::FAgentSite> Sites;
    for (const auto& Entry : Living->GetCreatureSpeciesRows()) {
        const auto& Row = *Entry.Value;
        FMythicPedSpawnRequest Request;
        Request.Purpose = EMythicPedPurpose::Ecology;
        Request.Species = Row.SpeciesTag;
        Request.Location = FVector(500. * Entry.Key, 0., 0.);
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
        if (Row.Habitat == EMythicCreatureHabitat::Domestic) Request.LivestockRadius = UMythicPopulationSettings::Get().PenRadius;
        if (!TestTrue(Row.SpeciesTag.ToString(), MythicPedFactory::PrepareSpawn(*Living, Request, Population.AddDefaulted_GetRef()))) return false;
        Sites.Add({{}, Request.Location});
    }
    const auto Entities = MythicPedFactory::CreateCreatureEntities(Manager, Population);
    if (!TestTrue(TEXT("Every ecology profile produced a record"), !Entities.IsEmpty() && Entities.Num() == Sites.Num())) return false;
    for (int32 i = 0; i < Sites.Num(); ++i) Sites[i].Entity = Entities[i];
    MythicPedFactory::ActivateAgents(Manager, *Living, Sites);
    for (int32 i = 0; i < Entities.Num(); ++i) {
        const auto Entity = Entities[i];
        const auto* View = Views->Find(Entity);
        const auto& Record = Population[i];
        TestTrue(Record.Identity.GetKindTag().ToString() + TEXT(" publishes its appearance before any fight"),
            View && View->Frame.Instance.IsValid() && View->Frame.KindIndex == Record.Creature.SpeciesId
            && !View->Frame.PublicIdentity.IsNone() && !View->Frame.Motion.bHasSlot
            && !Living->FindHusk(Entity) && !Living->FindEmbodiedActor(Entity));
    }
    MythicPedFactory::ReleaseAgents(Manager, Entities);
    for (const auto Entity : Entities) {
        TestTrue(TEXT("Leaving the active area withdraws the frame and keeps the record"), !Views->Find(Entity) && Manager.IsEntityActive(Entity));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPenRestoreTest, "Mythic.LivingWorld.Husbandry.GateAndHerd",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPenRestoreTest::RunTest(const FString&) {
    FResidentViewWorld Fixture;
    auto* World = Fixture.Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Stock = Living->GetDomesticPopulation();
    const auto* Identities = Living->GetPersistentNPCRegistry();
    const auto& Policy = UMythicPopulationSettings::Get();
    const auto* Kind = Living->FindKind(FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Sheep")));
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (!TestTrue(TEXT("A keeper can trade for sheep and shear graded fleece"), Kind && Kind->Husbandry.Produce
        && !Kind->Husbandry.StockItem.IsNull() && Kind->Husbandry.Farming && Policy.PenCapacity > 1)) return false;
    const auto Keeper = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    const auto Stranger = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    const FTransform Gate(FRotator(0., 90., 0.), FVector(35000., 42000., 15000.));
    TestFalse(TEXT("Anonymous construction is rejected"), Stock->Deploy({}, Gate).IsValid());
    const auto Site = Stock->Deploy(Keeper, Gate);
    const auto Empty = Stock->Deploy(Keeper, FTransform(Gate.GetLocation() + FVector::ForwardVector * Policy.PenRadius * 4.));
    if (!TestTrue(TEXT("Empty sites occupy land and count against their owner's allowance"),
        Site.IsValid() && Empty.IsValid() && Stock->CountSites(Keeper) == 2 && Stock->CountSites(Stranger) == 0
        && !Stock->Deploy(Stranger, Gate).IsValid())) return false;
    const auto* First = Views->Find(Stock->Presentation(Site));
    if (!TestTrue(TEXT("A gate is stationary and has neither an NPC brain nor an actor"), First && First->Frame.IsSite()
        && !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Stock->Presentation(Site))
        && !Manager.DoesEntityHaveElement<FMythicIdentityFragment>(Stock->Presentation(Site)))) return false;
    const auto Initial = First->Frame.Instance;
    const FMythicEntityPresentationView GateView(World, Initial);
    TestTrue(TEXT("The gate has a public label and no health or owner exposure"), GateView.GetPublicIdentitySnapshot().IsActive()
        && !GateView.GetPublicVitalitySnapshot().bValid && !GateView.GetOwner()
        && UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Initial) == Stock);
    const auto Center = Stock->FindPen(Site)->Center();
    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Pen;
    Request.Species = Kind->Profile.SpeciesTag;
    Request.Location = Center;
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Center);
    Request.LivestockRadius = Policy.PenRadius;
    UMythicDomesticPopulation::FEntry Admission;
    Admission.Pose = FTransform(Center);
    Admission.Home.Owner = Stranger;
    Admission.Home.Site = Site;
    Admission.Home.Center = Center;
    const int32 Before = Identities->GetIdentityCount();
    TestTrue(TEXT("No keeper substitution before the first admission"), !Stock->Add(Request, Admission).IsSet()
        && Before == Identities->GetIdentityCount());
    Admission.Home.Owner = Keeper;
    const double Now = UMythicClockSubsystem::Now(*World);
    auto& Production = Admission.Production;
    Production.LastSampleTime = Now;
    Production.FedUntilTime = Now + Kind->Husbandry.FeedSecondsPerUnit;
    Production.FeedTier = EMythicYieldQuality::Fine;
    Production.Genome.Yield = .75f;
    Production.Genome.Quality = .25f;
    Production.CarryoverSeconds = Kind->Husbandry.ProduceIntervalSeconds * .25f;
    Production.Stored[1] = 1;
    const auto Sheep = Stock->Add(Request, Admission);
    if (!TestTrue(TEXT("One stock addition creates one permanent NPC"), Sheep.IsSet() && Stock->Members(Site).Num() == 1
        && Identities->GetIdentityCount() == Before + 1)) return false;
    const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Sheep).GetEntityId();
    const auto& Animal = Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Sheep);
    TestTrue(TEXT("An owned sheep has a distinct pasture and provenance"),
        Animal.bPlayerOwned && Animal.LivestockRadius == Policy.PenRadius
        && Identities->FindIdentityRecord(Id)->Provenance == EMythicEntityIdentityProvenance::Domestic);
    MythicPedFactory::ActivateAgents(Manager, *Living, {{Sheep, Center}});
    const auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Sheep);
    TestTrue(TEXT("The sheep shares normal navigation and presentation without a pawn"),
        Agent.Anchor.Equals(Center) && Agent.RoamRadius <= Policy.PenRadius && Views->Find(Sheep) && !Living->FindEmbodiedActor(Sheep));
    const FVector Moved = Center + FVector::RightVector * Policy.PenRadius * .5;
    Manager.GetFragmentDataChecked<FTransformFragment>(Sheep).GetMutableTransform().SetLocation(Moved);
    Stock->UpdateSites(Manager, {});
    TestTrue(TEXT("Leaving retires views and grants while the herd survives"), !Views->Resolve(Initial).IsSet()
        && !Stock->Presentation(Site).IsSet() && !UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Initial)
        && Stock->Find(Id) == Sheep);
    const FVector Near[] = {Center, Center};
    Stock->UpdateSites(Manager, Near);
    const auto Visible = Stock->Presentation(Site);
    if (!TestTrue(TEXT("Nearby viewers share one replacement"), Visible.IsSet() && Views->Find(Visible)
        && Views->Find(Visible)->Frame.Instance != Initial)) return false;
    Stock->UpdateSites(Manager, Near);
    TestTrue(TEXT("A stationary viewer does not churn the gate"), Visible == Stock->Presentation(Site));

    UMythicDomesticPopulation::FCheckpoint Broken;
    if (!Stock->CaptureCheckpoint(Broken)) return false;
    Broken.Sites[0].Owner = Id;
    TestTrue(TEXT("A malformed keeper cannot replace a live site"), !Stock->Prepare(Broken, *Identities, Now)
        && Stock->Presentation(Site) == Visible && Manager.IsEntityActive(Sheep));
    Broken.Sites[0].Owner = Keeper;
    Broken.Rows[0].Production.Stored[1] = -1;
    TestFalse(TEXT("Negative produce is rejected before installation"), Stock->Prepare(Broken, *Identities, Now));
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!TestFalse(TEXT("Save occupied and empty sites together"), Writer.IsError())) return false;
    FMemoryReader Reader(Bytes);
    Living->LoadLivingWorld(Reader);
    const auto Restored = Stock->Find(Id);
    if (!TestTrue(TEXT("Both sites and one living identity return with fresh handles"), !Reader.IsError()
        && !Manager.IsEntityValid(Sheep) && !Manager.IsEntityValid(Visible) && !Views->Find(Visible)
        && Manager.IsEntityActive(Restored) && Stock->Members(Site).Num() == 1 && Stock->Members(Empty).IsEmpty()
        && Stock->CountSites(Keeper) == 2 && Stock->FindPen(Empty))) return false;
    const auto& Home = Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Restored);
    const auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Restored);
    const auto& Record = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Restored);
    TestTrue(TEXT("The moving sheep keeps its position and original anchor"), Home.Owner == Keeper && Home.Site == Site
        && Home.Center.Equals(Center) && Record.SpawnOverridePos.Equals(Moved) && Record.GetEntityId() == Id);
    TestTrue(TEXT("The checkpoint preserves the feed bank, accumulated time, grade and genome"),
        Feed.FedUntilTime == Production.FedUntilTime && Feed.LastSampleTime == Now && Feed.FeedTier == Production.FeedTier
        && Feed.Stored[1] == 1 && Feed.Total() == 1 && Feed.CarryoverSeconds == Production.CarryoverSeconds
        && Feed.Genome.Yield == Production.Genome.Yield && Feed.Genome.Quality == Production.Genome.Quality);
    auto Elapsed = Feed;
    const auto& Breeding = GetDefault<UMythicWorldSimulationSettings>()->Breeding;
    UMythicHusbandryProcessor::Accrue(Elapsed, Kind->Husbandry, Feed.FedUntilTime + 1., Breeding);
    TestTrue(TEXT("Sleep earns only fed time and never exceeds storage"), Elapsed.Total() == Kind->Husbandry.MaxStoredUnitsPerAnimal
        && !UMythicHusbandryProcessor::Accrue(Elapsed, Kind->Husbandry, Feed.FedUntilTime + 2., Breeding));
    Stock->UpdateSites(Manager, Near);
    TestTrue(TEXT("Both sites become available after the restore"), Stock->Presentation(Site).IsSet() && Stock->Presentation(Empty).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSameKindContactTest, "Mythic.LivingWorld.Mass.Combat.SameKindContact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSameKindContactTest::RunTest(const FString&) {
    FResidentViewWorld Fixture;
    auto* World = Fixture.Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Ecology;
    Request.Species = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Goat.Mountain"));
    Request.Location = FVector(-4976., -52289., -16400.);
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
    FMythicCreaturePedData Pair[2];
    for (auto& Member : Pair) {
        if (!MythicPedFactory::PrepareSpawn(*Living, Request, Member)) return false;
    }
    const auto Herd = MythicPedFactory::CreateCreatureEntities(Manager, Pair);
    if (Herd.Num() != 2) return false;
    MythicPedFactory::ActivateAgents(Manager, *Living, {{Herd[0], Request.Location}, {Herd[1], Request.Location + FVector(150., 50., 40.)}});
    for (auto Entity : Herd) Manager.SwapTagsForEntity(Entity, FMassLowLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
    TStrongObjectPtr<UMassNavigationObstacleGridProcessor> Grid(NewObject<UMassNavigationObstacleGridProcessor>(World));
    Grid->CallInitialize(World, Manager.AsShared());
    const auto UpdateGrid = [&] {
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .033f);
        UE::Mass::Executor::Run(*Grid, Context);
        Manager.FlushCommands();
    };
    UpdateGrid();
    const auto& First = Pair[0].Identity.GetEntityId();
    const auto& Second = Pair[1].Identity.GetEntityId();
    auto* Warm = Living->ClaimHit(Herd[0], First);
    if (!TestTrue(TEXT("One warm and one cold individual"), Warm && !Living->FindHusk(Herd[1]))) return false;
    Living->HuskFrame = GFrameCounter;
    Living->HuskCycles = FPlatformTime::Cycles64() / 2;
    FMythicCombatQueryFilter Filter;
    Filter.bIncludeActors = false;
    Filter.bFilterByHarm = true;
    TArray<FMythicCombatQueryHit> Contacts;
    const auto CheckContact = [&](FMassEntityHandle Entity, const FMythicEntityId& Expected) {
        const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
        const auto& Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
        const FVector Center = Pose.GetLocation() + FVector::UpVector * Shape.CenterHeightOffset;
        FMythicCombatQueryResolver::QuerySphere(*World, Center, Shape.Radius, Filter, Contacts);
        auto* Contact = Contacts.FindByPredicate([Entity](const auto& Hit) { return Hit.MassEntity == Entity; });
        if (!TestTrue(TEXT("The identity is in the combat grid"), Contact && Contact->EntityId == Expected)) return false;
        auto* Body = Cast<AMythicNpcHusk>(Contact->ClaimTarget(*World));
        return TestTrue(TEXT("Contact still resolves after the background deadline"), Body && Body->GetEntityId() == Expected
            && Contact->ToHitResult().GetActor() == Body && !Living->FindEmbodiedActor(Entity));
    };
    if (!CheckContact(Herd[0], First) || !CheckContact(Herd[1], Second)) return false;
    TestTrue(TEXT("A stale identity cannot reuse a lease"), !Living->ClaimHit(Herd[1], First));
    Manager.GetFragmentDataChecked<FTransformFragment>(Herd[1]).GetMutableTransform().AddToTranslation(FVector(-550., 100., -190.));
    UpdateGrid();
    if (!CheckContact(Herd[1], Second)) return false;

    const auto Attribute = UMythicAttributeSet_Utility::GetMovementSpeedMultiplierAttribute();
    const auto& A = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Herd[0]);
    const auto& B = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Herd[1]);
    const float Own = A.TopSpeed();
    const float Other = B.TopSpeed();
    for (const float Scale : {1.35f, .025f, 0.f, 1.f}) {
        Warm->Abilities().SetNumericAttributeBase(Attribute, Scale);
        TestTrue(TEXT("Only the modified individual changes stride"), FMath::IsNearlyEqual(A.TopSpeed(), Own * Scale, .01f)
            && B.TopSpeed() == Other);
    }

    FMythicCondition Wound;
    if (!Wound.Capture(Warm->Abilities()) || !Living->ReleaseHusk(Herd[0], true)) return false;
    Wound.WrittenAt = UMythicClockSubsystem::Now(*World) - 4.;
    Wound.Health = {.45f * Wound.MaxHealth, .05f * Wound.MaxHealth};
    Wound.Recovery.Changes = {{2., 0.f, 0.f}};
    auto& Row = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Herd[0]);
    Living->StoreBodyCondition(Herd[0], Row, MoveTemp(Wound));
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    Views->SetVitality(Herd[0], .45f);
    TStrongObjectPtr<UMythicNpcFightProcessor> Decision(NewObject<UMythicNpcFightProcessor>(World));
    Decision->CallInitialize(World, Manager.AsShared());
    UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
    UE::Mass::Executor::Run(*Decision, Context);
    const auto* Recovered = Views->Find(Herd[0]);
    TestTrue(TEXT("The bubble shows recovery stopping after two seconds without leasing GAS"),
        Recovered && !Living->FindHusk(Herd[0]) && FMath::Abs(Recovered->Frame.Vitality / 255.f - .55f) < 1.f / 255.f);

    const auto* Cadence = GetDefault<UMythicClockSettings>()->HuskCadence();
    if (!Cadence || !Living->ReleaseHusk(Herd[1], true)) return false;
    const double Now = UMythicClockSubsystem::Now(*World);
    const double Due = Now + Cadence->IntervalSeconds;
    if (!Living->RequestHusk(Herd[0], First, EMythicHuskDemand::Approach, {}, 0., Due)
        || !Living->RequestHusk(Herd[1], Second, EMythicHuskDemand::Strike, {}, 1., Due)) return false;
    Living->ServiceHusks(Manager, Now);
    TestTrue(TEXT("A ready strike goes before preparation when the budget is spent"),
        Living->FindHusk(Herd[1]) && Living->HasHuskDemand(Herd[0]) && !Living->FindHusk(Herd[0]));
    if (!Living->RequestHusk(Herd[0], First, EMythicHuskDemand::Approach, {}, 0., Due + Cadence->IntervalSeconds)) return false;
    Living->ServiceHusks(Manager, Due);
    TestNotNull(TEXT("Renewal keeps the original deadline"), Living->FindHusk(Herd[0]));
    return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMythicPenPredationTest, "Mythic.LivingWorld.Husbandry.Predation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

void FMythicPenPredationTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const {
    Names = Commands = {TEXT("Wild"), TEXT("Pen")};
}

bool FMythicPenPredationTest::RunTest(const FString& Parameters) {
    auto Fixture = MakeShared<FResidentViewWorld>();
    auto* World = Fixture->Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto* Stock = Living->GetDomesticPopulation();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const bool bWild = Parameters == TEXT("Wild");
    FMythicPedSpawnRequest Request;
    Request.Seed = 817;
    FVector Center(35000., 42000., 15000.);
    FMythicEntityId Site;
    FMassEntityHandle Prey;
    if (bWild) {
        Request.Purpose = EMythicPedPurpose::Ecology;
        Request.Species = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Goat.Plains"));
        Request.Location = Center;
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Center);
        FMythicCreaturePedData Goat;
        if (!MythicPedFactory::PrepareSpawn(*Living, Request, Goat)) return false;
        const auto Herd = MythicPedFactory::CreateCreatureEntities(Manager, {Goat}, EMythicPedProjection::Debug);
        if (Herd.Num() != 1) return false;
        Prey = Herd[0];
    } else {
        const auto Keeper = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
        const FTransform Gate(Center);
        Site = Stock->Deploy(Keeper, Gate);
        if (!Site.IsValid()) return false;
        Center = Stock->FindPen(Site)->Center();
        Request.Purpose = EMythicPedPurpose::Pen;
        Request.Species = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Sheep"));
        Request.Location = Center;
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Center);
        Request.LivestockRadius = UMythicPopulationSettings::Get().PenRadius;
        UMythicDomesticPopulation::FEntry Admission;
        Admission.Pose = FTransform(Center);
        Admission.Home.Owner = Keeper;
        Admission.Home.Site = Site;
        Admission.Home.Center = Center;
        Admission.Production.LastSampleTime = Clock->GetWorldTime();
        Prey = Stock->Add(Request, Admission);
    }
    if (!Prey.IsSet()) return false;
    Request.Purpose = EMythicPedPurpose::Ecology;
    Request.Seed = 118;
    Request.Species = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Wolf"));
    Request.LivestockRadius = 0.f;
    FMythicCreaturePedData Ped;
    if (!MythicPedFactory::PrepareSpawn(*Living, Request, Ped)) return false;
    // The seeded projection keeps body size and temperament stable across test worlds.
    const auto Pack = MythicPedFactory::CreateCreatureEntities(Manager, {Ped}, EMythicPedProjection::Debug);
    if (Pack.Num() != 1) return false;
    const auto Wolf = Pack[0];
    MythicPedFactory::ActivateAgents(Manager, *Living, {{Prey, Center}, {Wolf, Center - FVector::ForwardVector * 85.}});
    const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Prey).GetEntityId();
    const auto Hunter = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Wolf).GetEntityId();
    float Hunger = 0.f;
    float Thirst = 0.f;
    if (!TestTrue(TEXT("Prey has metabolism without a GAS lease"), !Living->FindHusk(Prey)
        && Living->ReadNpcNeeds(Prey, Id, Hunger, Thirst))) return false;
    auto* Host = Living->ClaimHit(Wolf, Hunter);
    if (!Host) return false;
    FMythicCondition Meals;
    if (!Meals.Capture(Host->Abilities())) return false;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& HunterFight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Wolf);
    const auto Measured = MythicEncounter::ReadCondition(*Host, Living, Tuning.Utility.CapabilityExponent, Tuning);
    FMythicConditionFragment RecordedRow;
    RecordedRow.Values = Meals;
    const auto Recorded = MythicEncounter::MakeCondition(Living->ReadBodyVitals(Wolf, RecordedRow, Meals.WrittenAt),
        Tuning.Utility.CapabilityExponent, Tuning);
    TestTrue(TEXT("A natural attack projects pressure before its first GAS lease and while leased"),
        HunterFight.StartingPressure > 0.f && Measured.Strength > 0.f);
    TestTrue(TEXT("The same hunter keeps its measured capability when it returns to Mass"),
        FMath::IsNearlyEqual(Measured.Strength, Recorded.Strength, UE_KINDA_SMALL_NUMBER));
    Meals.Needs.Nourishment.Value = Meals.Needs.MaxNourishment * .01f;
    if (!Meals.Restore(Host->Abilities()) || !Living->ReadNpcNeeds(Wolf, Hunter, Hunger, Thirst) || Hunger < .95f) return false;
    TStrongObjectPtr<UMythicNpcFightProcessor> Processor(NewObject<UMythicNpcFightProcessor>(World));
    Processor->CallInitialize(World, Manager.AsShared());
    // The simulation thread must be able to accept the clock steps between swings.
    const auto Decide = [Processor, &Manager] {
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
        UE::Mass::Executor::Run(*Processor, Context);
    };
    Decide();
    if (!TestTrue(TEXT("Hunger selects the living prey without borrowing its GAS host at windup"),
        Host->HasStrikeSlot(Id) && !Living->FindHusk(Prey))) {
        AddError(FString::Printf(TEXT("Hunter reaction %d, reach %.1f, hunger %.2f, temperament %.2f, prey leased %d"),
            int32(HunterFight.Reaction), HunterFight.Reach, Hunger, HunterFight.Temperament, Living->FindHusk(Prey) != nullptr));
        return false;
    }

    if (bWild) {
        const auto& Escape = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Prey);
        const auto& Reaction = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Prey);
        TestFalse(TEXT("Wild predation needs no pen"), Stock->HasSites());
        TestTrue(TEXT("The prey can move"), Escape.RoamRadius > 0.f);
        TestTrue(TEXT("The prey can perceive its surroundings"), Reaction.SightIndex != INDEX_NONE);
        TestTrue(*FString::Printf(TEXT("The prey flees the approaching predator (reaction %d, route %s, roam %.1f)"),
            int(Reaction.Reaction), *Escape.CombatGoal.ToString(), Escape.RoamRadius),
            Escape.bEscaping && Escape.CombatGoal.X > Center.X);
    }
    // The last hit can release the victim's host before the next frame.
    auto Damage = MakeShared<float>(0.f);
    const auto Receipt = Host->Abilities().GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED)
        .AddLambda([Damage, Id](const FGameplayEventData* Hit) {
            const auto* Victim = Hit ? Cast<AMythicNpcHusk>(Hit->Target.Get()) : nullptr;
            if (Victim && Victim->GetEntityId() == Id) *Damage += Hit->EventMagnitude;
        });
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, World, Living, Clock, Stock, Site, Wolf, Prey, bWild,
        Host, Id, Decide, Receipt, Damage, &Manager, Until = Clock->GetWorldTime() + 64.] {
        Clock->Restore(Clock->GetWorldTime() + .25);
        FWorldDelegates::OnWorldPreActorTick.Broadcast(World, LEVELTICK_All, 0.f);
        Manager.FlushCommands();
        if ((bWild ? *Damage <= 0.f : !Stock->Members(Site).IsEmpty()) && Clock->GetWorldTime() < Until) {
            Decide();
            return false;
        }
        Host->Abilities().GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).Remove(Receipt);
        if (const auto* Victim = Living->FindHusk(Prey)) {
            AddInfo(FString::Printf(TEXT("Wolf level %d, prey level %d, health %.1f of %.1f, damage %.1f"),
                Host->GetCombatLevel(), Victim->GetCombatLevel(), Victim->Health().GetHealth(),
                Victim->Health().GetMaxHealth(), *Damage));
        }
        TestTrue(TEXT("The wolf delivered damage to the admitted prey"), *Damage > 0.f);
        TestTrue(TEXT("Predation needs no NPC pawn"), !Living->FindEmbodiedActor(Wolf) && !Living->FindEmbodiedActor(Prey));
        if (!bWild) {
            TestTrue(TEXT("Predation retires the identity and frees its space"), Stock->Members(Site).IsEmpty()
                && !Stock->Find(Id).IsSet() && Living->GetPersistentNPCRegistry()->IsPermaDead(Id));
        }
        return true;
    }));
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
    if (!TestTrue(TEXT("A mounted post needs no outfit or skeletal draw"), Shown && Shown->Frame.IsStationary()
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
    FMythicReplicatedContextActionGrant Current;
    TestFalse(TEXT("Reading consumes the exact grant"), Grants->FindActionGrant(Instance, Action.ActionTag, Current)
        && Current.OfferRevision == Action.OfferRevision);
    if (!World->IsNetMode(NM_DedicatedServer)) {
        TestEqual(TEXT("The instructions reach the owner"), Notices->NoticeCount, 1);
        TestTrue(TEXT("The owner sees the instructions"), Notices->LastNotice.Kind == EMythicNoticeKind::Dialogue
            && !Notices->LastNotice.Text.IsEmpty());
    }
    Viewer->ServerExecuteContextAction(Instance, Action.ActionTag, Action.OfferRevision);
    if (!World->IsNetMode(NM_DedicatedServer)) {
        TestTrue(TEXT("Replaying the same grant is rejected"), Notices->NoticeCount == 2 && Notices->LastNotice.Kind == EMythicNoticeKind::Warning);
    }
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
