#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Processors/MythicHusbandryProcessor.h"
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationProcessors.h"
#include "MassNavigationFragments.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "Settings/MythicCombatSettings.h"
#include "MassEntityView.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "World/Death/MythicCorpse.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "GameFramework/Character.h"
#include "Mass/Processors/TravelerRouteProcessor.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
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
#include "Components/StaticMeshComponent.h"
#include "MassCommonFragments.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/Sites/MythicWorldSites.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"

struct FMythicDesignerSpawnerTestAccess {
    static void Evaluate(AMythicDesignerSpawner& Spawner) { Spawner.TickEvaluate(); }
};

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

    static AMythicPlayerController* Observer(UWorld& World, const FVector& At, const FVector& Facing) {
        auto* Viewer = World.SpawnActor<AMythicPlayerController>(World.GetAuthGameMode()->PlayerControllerClass);
        auto* Pawn = World.SpawnActor<ACharacter>(At, (Facing - At).Rotation());
        if (!Viewer || !Pawn) return nullptr;
        Viewer->Possess(Pawn);
        Viewer->SetControlRotation((Facing - Pawn->GetPawnViewLocation()).Rotation());
        Viewer->SetViewTarget(Pawn);
        if (Viewer->PlayerCameraManager) Viewer->PlayerCameraManager->UpdateCamera(0.f);
        return Viewer;
    }

    ~FResidentViewWorld() { DestroyOwnedAbilityTestWorld(Game.Get()); }
};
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
        Inputs.KindTag = MythicNpcSpawner::GetKinds().RoleKind->Profile.KindTag;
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
    const auto* Grid = Living->GetTerritoryGrid();
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Entity, Grid->CellToWorld(Cell())}});
    Advance(Arrival + 2.);
    const auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
    TestTrue(TEXT("A nearby agent walks home without skipping a cell"),
        Agent && Agent->bTravel && Agent->Destination == Grid->CellToWorld(Resident.HomeCell) && Cell() == Resident.WorkCell);
    MythicNpcSpawner::ReleaseAgents(Manager, {Entity});
    Advance(Arrival + 3.);
    auto& Dormant = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    bool bAtAnchor;
    const float Radius = Grid->GetCellSize();
    const FVector Site = Dormant.NextAdmissionPoint(*Grid, Radius, bAtAnchor);
    TestTrue(TEXT("Reentry preserves the last grounded position"), bAtAnchor && Site == Dormant.SpawnOverridePos);
    const double Resumed = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entity).TravelArrivalTime;
    TestTrue(TEXT("Movement restarts from the last reached cell"), Resumed > Arrival + 3.);
    Advance(Resumed + .01);
    TestTrue(TEXT("Actual Mass processing moved the same resident home"), Cell() == Resident.HomeCell);
    TestTrue(TEXT("The authority registry agrees immediately"), Registry->FindResident(Id)->LastCell == Cell());
    auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    TestTrue(TEXT("Crossing a cell discards the old floor without making a new arrival"),
        Identity.bHasEnteredWorld && !Identity.bHasSpawnOverride && Identity.GetEntityId() == Id);
    const FVector First = Identity.NextAdmissionPoint(*Grid, Radius, bAtAnchor);
    const FVector Retry = Identity.NextAdmissionPoint(*Grid, Radius, bAtAnchor);
    TestTrue(TEXT("A rejected site can be retried elsewhere in the scheduled cell"), !bAtAnchor && First != Retry
        && Grid->WorldToCell(First) == Cell() && Grid->WorldToCell(Retry) == Cell() && Identity.GetNameSeed() == 19);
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

static bool CheckDesignerResident(FAutomationTestBase& Test, UGameInstance& Game) {
    {
        TArray<uint8> StaleBytes;
        FMemoryWriter Writer(StaleBytes);
        int32 Version = UMythicDesignerSpawnerRegistry::SaveVersion - 1, Count = 0;
        Writer << Version << Count;
        FMemoryReader Reader(StaleBytes);
        NewObject<UMythicDesignerSpawnerRegistry>()->Serialize(Reader);
        Test.TestTrue(TEXT("A designer spawner save of another version is refused"), Reader.IsError());
    }
    auto* World = Game.GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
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
    Test.TestTrue(TEXT("The source keeps its authored capsule centre"), Spawner->GetActorTransform().Equals(Spawn));
    FMythicDesignerSpawnerTestAccess::Evaluate(*Spawner);
    if (!Test.TestEqual(TEXT("The source created one resident"), Spawner->GetLiveCount(), 1)) return false;
    const auto First = Registry->Find(Key)->Alive[0];
    const auto Id = First.EntityId;
    auto* Records = Living->GetPersistentNPCRegistry();
    const auto* Resident = Records->FindResident(Id);
    const auto* Record = Records->FindIdentityRecord(Id);
    const auto Cell = Living->GetTerritoryGrid()->WorldToCell(Spawn.GetLocation());
    FMythicPlacementParams Placement;
    Living->GetRoleKind()->Body.SetDimensions(Placement);
    const FVector Lift = FVector::UpVector * (Placement.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance);
    const FVector Feet = Spawn.GetLocation() - Lift;
    Test.TestTrue(TEXT("The designer's resident has a real schedule, a faction and a role"),
        Resident && Record && Record->Provenance == EMythicEntityIdentityProvenance::DesignerSpawner
        && Resident->RoleTag == Spawner->ResidentRole && Resident->Faction.IsValid() && Resident->HomeCell == Cell
        && Manager.GetFragmentDataChecked<FMythicScheduleFragment>(First.Entity).HomeCell == Cell
        && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(First.Entity).GetEntityId() == Id
        && Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(First.Entity)
        && First.Placement.GetLocation().Equals(Feet, 1.));
    {
        const auto& Grid = *Living->GetTerritoryGrid();
        auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(First.Entity);
        const auto Original = Identity.Cell;
        Identity.Cell = Grid.WorldToCell(Feet + FVector::ForwardVector * Grid.GetCellSize());
        UMythicDesignerSpawnerRegistry::FCheckpoint Away;
        if (!Test.TestTrue(TEXT("The inactive resident moved outside its starting cell"),
                Identity.Cell != Original && Registry->CaptureCheckpoint(Away))) return false;
        const auto& Saved = Away.BySpawner.FindChecked(Key).Alive[0];
        Test.TestEqual(TEXT("The save follows the current cell"), Saved.Placement.GetLocation(), Grid.CellToWorld(Identity.Cell));
        Identity.Cell = Original;
    }
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{First.Entity, Feet}});
    MythicMassCombat::FEventTarget Subject;
    if (!Test.TestTrue(TEXT("The designer's resident can be hit"),
        Living->MassCombat().Describe(Manager, {First.Entity, Id}, Subject))) return false;
    Test.TestTrue(TEXT("The resident carries its kind's testimony capability"), Subject.Tags.HasTag(TAG_NPC_WITNESS));
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Test.TestTrue(TEXT("The resident is shown without an NPC pawn"),
        Views->Find(First.Entity) && MythicTestIdentity::CountNpcPawns(*World) == 0)) return false;
    const auto PreviousInstance = Views->Find(First.Entity)->Frame.Instance;
    Test.TestTrue(TEXT("A public presentation resolves the active Mass entity"), Views->Resolve(PreviousInstance) == First.Entity);
    FMythicCondition Wound;
    if (!Test.TestTrue(TEXT("A hit wounds the resident"),
        MythicMassHit::NpcHitsNpc(*Living, First.Entity, First.Entity, 1.f).Lost > 0.f)) return false;
    Manager.GetFragmentDataChecked<FMythicConditionFragment>(First.Entity).Values.Needs.Hydration.Value /= 2.f;
    if (!Living->ReadBodyCondition(First.Entity, Id, Wound)) return false;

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
    Test.TestEqual(TEXT("The outdoor spawn search would reject the resident's new indoor location"),
        MythicPlacement::CheckSpawn(World, Placement, Moved + Lift), EMythicSpawnPlacementResult::Protected);

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!Test.TestFalse(TEXT("The full world save succeeded"), Writer.IsError())) return false;
    FMemoryReader Reader(Bytes);
    Living->LoadLivingWorld(Reader);
    if (!Test.TestTrue(TEXT("The timeline change removed the old row and its public instance"),
        !Reader.IsError() && !Manager.IsEntityValid(First.Entity) && !Views->Find(First.Entity)
        && !Views->Resolve(PreviousInstance).IsSet() && !FMythicEntityPresentationView(World, PreviousInstance).IsValid())) return false;
    FMythicDesignerSpawnerTestAccess::Evaluate(*Spawner);
    if (!Test.TestEqual(TEXT("The max-once spawner restored one resident"), Spawner->GetLiveCount(), 1)) return false;
    const auto Second = Registry->Find(Key)->Alive[0];
    if (!Test.TestTrue(TEXT("An existing indoor resident keeps the same identity, location and spawn count"),
        Registry->Find(Key)->SpawnsEver == 1 && Second.EntityId == Id && Manager.IsEntityValid(Second.Entity)
        && Second.Placement.GetLocation().Equals(Moved, 1.) && Records->FindResident(Id))) return false;

    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Second.Entity, Second.Placement.GetLocation()}});
    FMythicCondition Restored;
    if (!Living->ReadBodyCondition(Second.Entity, Id, Restored)) return false;
    Test.TestEqual(TEXT("The wound survived"), Restored.Health.Value, Wound.Health.Value, UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("Hydration survived"), Restored.Needs.Hydration.Value, Wound.Needs.Hydration.Value, UE_KINDA_SMALL_NUMBER);
    Spawner->Destroy();
    Test.TestTrue(TEXT("Unloading the source leaves the resident in the world"), Manager.IsEntityActive(Second.Entity)
        && Registry->Owns(Id) && Living->TryRetireEntityIdentity(Id) == EMythicEntityRetirementResult::RetainedByDurableReference);
    Test.TestTrue(TEXT("The restored resident can be killed"),
        MythicMassHit::NpcHitsNpc(*Living, Second.Entity, Second.Entity, Restored.MaxHealth * 100.f).bKilled);
    Manager.FlushCommands();
    const auto* State = Registry->Find(Key);
    Test.TestTrue(TEXT("Combat closes the final life even while the source is unloaded"),
        !Registry->Owns(Id) && Records->IsPermaDead(Id) && State && State->Alive.IsEmpty() && State->bPermaDead && State->SpawnsEver == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDesignerRestoreTest, "Mythic.LivingWorld.DesignerSpawner.RestoreLivingIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDesignerRestoreTest::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, [](FAutomationTestBase& Test, UGameInstance& Game) {
        Test.TestTrue(TEXT("Every step with the resident ran"), CheckDesignerResident(Test, Game));
    }));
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
    TArray<FMythicNpcSpawn> Population;
    TArray<MythicNpcSpawner::FAgentSite> Sites;
    for (const auto& Entry : Living->GetKindDefinitions()) {
        const auto& Row = Entry->Profile;
        if (Row.Habitat == EMythicNpcHabitat::Scheduled) continue;
        FMythicNpcSpawnRequest Request;
        Request.Purpose = EMythicNpcPurpose::Ecology;
        Request.Kind = Row.KindTag;
        Request.Location = FVector(500. * Living->GetKindRelations().Find(Row.KindTag).GetIndex(), 0., 0.);
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
        if (Row.Habitat == EMythicNpcHabitat::Domestic) Request.LivestockRadius = UMythicPopulationSettings::Get().PenRadius;
        if (!TestTrue(Row.KindTag.ToString(), MythicNpcSpawner::PrepareSpawn(*Living, Request, Population.AddDefaulted_GetRef()))) return false;
        Sites.Add({{}, Request.Location});
    }
    const auto Entities = MythicNpcSpawner::CreateNpcs(Manager, Population);
    if (!TestTrue(TEXT("Every ecology profile produced a record"), !Entities.IsEmpty() && Entities.Num() == Sites.Num())) return false;
    for (int32 i = 0; i < Sites.Num(); ++i) Sites[i].Entity = Entities[i];
    MythicNpcSpawner::ActivateAgents(Manager, *Living, Sites);
    TestEqual(TEXT("The population has no NPC pawns"), MythicTestIdentity::CountNpcPawns(*World), 0);
    for (int32 i = 0; i < Entities.Num(); ++i) {
        const auto Entity = Entities[i];
        const auto* View = Views->Find(Entity);
        const auto& Record = Population[i];
        TestTrue(Record.Identity.GetKindTag().ToString() + TEXT(" publishes its appearance before any fight"),
            View && View->Frame.Instance.IsValid() && View->Frame.KindId == Record.Habitat.KindId
            && !View->Frame.PublicIdentity.IsNone() && !View->Frame.Motion.bHasSlot);
        const auto* Kind = Living->FindKind(Record.Habitat.KindId);
        TestTrue(TEXT("The published page matches the kind"), View && Kind && View->BestiaryPage == Kind->Body.Bestiary);
    }

    const auto* First = Views->Find(Entities[0]);
    if (!First) return false;
    const auto Instance = First->Frame.Instance;
    const FMythicEntityPresentationView Subject(World, Instance);
    const auto Key = Subject.GetBestiaryPage();
    if (!TestTrue(TEXT("The server can resolve a page from the public frame"), Key.IsValid())) return false;
    const auto Center = Subject.GetInteractionWorldLocation();
    const auto Offset = FVector::RightVector * 180.;
    for (const bool bFacing : {false, true}) {
        auto* Viewer = FResidentViewWorld::Observer(*World, Center - Offset, bFacing ? Center : Center - Offset * 2.);
        auto* Player = Viewer ? Viewer->GetPlayerState<AMythicPlayerState>() : nullptr;
        auto* Codex = Player ? Player->GetCodexComponent() : nullptr;
        if (!TestNotNull(TEXT("Private discovery ledger"), Codex)) return false;
        const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Fixture.Game.Get()));
        Notices->Bind(Viewer);
        FVector ViewLocation;
        FRotator ViewRotation;
        Viewer->GetPlayerViewPoint(ViewLocation, ViewRotation);
        const auto FacingDot = FVector::DotProduct(ViewRotation.Vector(), (Center - ViewLocation).GetSafeNormal());
        TestTrue(TEXT("The authoritative camera faces the intended direction"), bFacing ? FacingDot > 0. : FacingDot < 0.);
        Viewer->ServerRequestContextActionOfferRefresh(Instance);
        TestEqual(FString::Printf(TEXT("Sighted only while looking at the NPC (facing %d, dot %.3f)"), bFacing, FacingDot),
            Codex->GetBestiaryTier(Key), bFacing ? EMythicCodexTier::Sighted : EMythicCodexTier::Unknown);
        TestEqual(TEXT("A sighting adds no kills"), Codex->GetKillCount(Key), 0);
        if (Codex->GetBestiaryTier(Key) == EMythicCodexTier::Sighted) Codex->ServerRegisterEncounter(Key);
        if (!World->IsNetMode(NM_DedicatedServer)) {
            TestEqual(TEXT("A first sighting reaches only its viewer once"), Notices->NoticeCount, bFacing ? 1 : 0);
            if (bFacing) TestTrue(TEXT("The HUD identifies the page"), Notices->LastNotice.Kind == EMythicNoticeKind::Progression
                && Notices->LastNotice.StackKey == Key.GetTagName() && !Notices->LastNotice.Text.IsEmpty());
        }
        Viewer->ServerRequestContextActionOfferRefresh({});
        Viewer->GetPawn()->Destroy();
        Viewer->Destroy();
    }
    MythicNpcSpawner::ReleaseAgents(Manager, Entities);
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
    auto* Sites = Living->GetSites();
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
    const auto* First = Views->Find(Sites->FindView(Site));
    if (!TestTrue(TEXT("A gate is stationary and has neither an NPC brain nor an actor"), First && First->Frame.IsSite()
        && !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Sites->FindView(Site))
        && !Manager.DoesEntityHaveElement<FMythicIdentityFragment>(Sites->FindView(Site)))) return false;
    const auto Initial = First->Frame.Instance;
    const FMythicEntityPresentationView GateView(World, Initial);
    TestTrue(TEXT("The gate has a public label and no health or owner exposure"), GateView.GetPublicIdentitySnapshot().IsActive()
        && !GateView.GetPublicVitalitySnapshot().bValid && !GateView.GetOwner()
        && UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Initial) == Stock);
    const auto Center = Stock->FindPen(Site)->Center();
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Pen;
    Request.Kind = Kind->Profile.KindTag;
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
    const auto& Animal = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Sheep);
    TestTrue(TEXT("An owned sheep has a distinct pasture and provenance"),
        Animal.bPlayerOwned && Animal.LivestockRadius == Policy.PenRadius
        && Identities->FindIdentityRecord(Id)->Provenance == EMythicEntityIdentityProvenance::Domestic);
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Sheep, Center}});
    const auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Sheep);
    TestTrue(TEXT("The sheep shares normal navigation and presentation without a pawn"),
        Agent.Anchor.Equals(Center) && Agent.RoamRadius <= Policy.PenRadius && Views->Find(Sheep) && MythicTestIdentity::CountNpcPawns(*World) == 0);
    const FVector Moved = Center + FVector::RightVector * Policy.PenRadius * .5;
    Manager.GetFragmentDataChecked<FTransformFragment>(Sheep).GetMutableTransform().SetLocation(Moved);
    Sites->Update(Manager, {});
    TestTrue(TEXT("Leaving retires views and grants while the herd survives"), !Views->Resolve(Initial).IsSet()
        && !Sites->FindView(Site).IsSet() && !UMythicEntityActionGrantComponent::ResolveSubjectOwner(World, Initial)
        && Stock->Find(Id) == Sheep);
    const FVector Near[] = {Center, Center};
    Sites->Update(Manager, Near);
    const auto Visible = Sites->FindView(Site);
    if (!TestTrue(TEXT("Nearby viewers share one replacement"), Visible.IsSet() && Views->Find(Visible)
        && Views->Find(Visible)->Frame.Instance != Initial)) return false;
    Sites->Update(Manager, Near);
    TestTrue(TEXT("A stationary viewer does not churn the gate"), Visible == Sites->FindView(Site));

    UMythicDomesticPopulation::FCheckpoint Broken;
    if (!Stock->CaptureCheckpoint(Broken)) return false;
    Broken.Sites[0].Owner = Id;
    TestTrue(TEXT("A malformed keeper cannot replace a live site"), !Stock->Prepare(Broken, *Identities, Now)
        && Sites->FindView(Site) == Visible && Manager.IsEntityActive(Sheep));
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
    TestTrue(TEXT("Sleep earns only fed time and never exceeds storage"), Elapsed.Total() == Kind->Husbandry.MaxStoredUnitsPerHead
        && !UMythicHusbandryProcessor::Accrue(Elapsed, Kind->Husbandry, Feed.FedUntilTime + 2., Breeding));
    Sites->Update(Manager, Near);
    TestTrue(TEXT("Both sites become available after the restore"), Sites->FindView(Site).IsSet() && Sites->FindView(Empty).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSameKindContactTest, "Mythic.LivingWorld.Mass.Combat.SameKindContact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSameKindContactTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FResidentViewWorld>();
    auto* World = Fixture->Start();
    if (!World) return false;
    World->BeginPlay();
    const auto CheckContacts = [this, World] {
        auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        FMythicNpcSpawnRequest Request;
        Request.Purpose = EMythicNpcPurpose::Ecology;
        Request.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Goat.Mountain"));
        Request.Location = FVector(-4976., -52289., -16400.);
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
        FMythicNpcSpawn Pair[2];
        for (auto& Member : Pair) {
            if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, Member)) return false;
        }
        const auto Herd = MythicNpcSpawner::CreateNpcs(Manager, Pair);
        if (Herd.Num() != 2) return false;
        MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Herd[0], Request.Location}, {Herd[1], Request.Location + FVector(150., 50., 40.)}});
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
            return TestTrue(TEXT("A goat can receive the contact on its own identity"),
                Living->MassCombat().CanReceive(Manager, {Entity, Expected}));
        };
        if (!CheckContact(Herd[0], First) || !CheckContact(Herd[1], Second)) return false;
        TestFalse(TEXT("A stale identity cannot receive the other goat's hit"), Living->MassCombat().CanReceive(Manager, {Herd[1], First}));
        Manager.GetFragmentDataChecked<FTransformFragment>(Herd[1]).GetMutableTransform().AddToTranslation(FVector(-550., 100., -190.));
        UpdateGrid();
        if (!CheckContact(Herd[1], Second)) return false;

        const auto& A = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Herd[0]);
        const auto& B = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Herd[1]);
        const float Own = A.TopSpeed();
        const float Other = B.TopSpeed();
        const float Longest = GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds;
        const auto* Slow = World->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>()->FindStatusByMeter(EMythicStatusMeter::Slow);
        if (!TestTrue(TEXT("One goat is slowed"), Slow
            && MythicMassHit::NpcGivesNpcStatus(*Living, Herd[0], Herd[0], Slow->StatusType, Longest))) return false;
        TestTrue(TEXT("Only the slowed goat changes stride"), A.TopSpeed() < Own && B.TopSpeed() == Other);
        auto* Clock = World->GetSubsystem<UMythicClockSubsystem>();
        const double Later = Clock->GetWorldTime() + Longest;
        Clock->Restore(Later);
        Living->RefreshAgentMovement(Herd[0], Manager.GetFragmentDataChecked<FMythicConditionFragment>(Herd[0]), Later);
        TestEqual(TEXT("The goat recovers its stride"), A.TopSpeed(), Own, .01f);

        FMythicCondition Wound;
        if (!Living->ReadBodyCondition(Herd[0], First, Wound)) return false;
        Wound.WrittenAt = UMythicClockSubsystem::Now(*World) - 4.;
        Wound.Health = {.45f * Wound.MaxHealth, .05f * Wound.MaxHealth};
        Wound.Recovery.Changes = {{2., 0.f, 0.f}};
        auto& Row = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Herd[0]);
        // The goat already has a list of upcoming hunger changes.
        Living->FreeBodyStatusSpill(Herd[0], Row.StatusSpill);
        Row.StatusSpill = INDEX_NONE;
        Living->StoreBodyCondition(Herd[0], Row, MoveTemp(Wound));
        auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        Views->SetVitality(Herd[0], .45f);
        TStrongObjectPtr<UMythicNpcFightProcessor> Decision(NewObject<UMythicNpcFightProcessor>(World));
        Decision->CallInitialize(World, Manager.AsShared());
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
        UE::Mass::Executor::Run(*Decision, Context);
        const auto* Recovered = Views->Find(Herd[0]);
        TestTrue(TEXT("The bubble shows recovery stopping after two seconds"),
            Recovered && FMath::Abs(Recovered->Frame.Vitality / 255.f - .55f) < 1.f / 255.f);

        UpdateGrid();
        return CheckContact(Herd[0], First) && CheckContact(Herd[1], Second)
            && TestEqual(TEXT("Neither goat has a pawn"), MythicTestIdentity::CountNpcPawns(*World), 0);
    };
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, CheckContacts, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            TestTrue(TEXT("Both goats can be hit after changing terrain"), CheckContacts());
        });
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHarvestBatches, "Mythic.Hunting.HarvestBatches",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHarvestBatches::RunTest(const FString&) {
    FResidentViewWorld Fixture;
    auto* World = Fixture.Start();
    if (!World) return false;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const UMythicNpcKindDefinition* Kind = nullptr;
    for (const auto& Entry : Living->GetKindDefinitions()) {
        if (Entry->Profile.Habitat == EMythicNpcHabitat::Wild && !Entry->Profile.HarvestYields.IsEmpty()) {
            Kind = Entry.Get();
            break;
        }
    }
    if (!TestNotNull(TEXT("The shipped catalog has quarry"), Kind)) return false;
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Kind = Kind->Profile.KindTag;
    Request.Location = FVector(35000., 42000., 15000.);
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
    FMythicNpcSpawn Row;
    if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, Row)) return false;
    const auto Group = MythicNpcSpawner::CreateNpcs(Manager, {Row});
    if (Group.Num() != 1) return false;
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Group[0], Request.Location}});
    FMythicCorpseIdentity Identity;
    Identity.SourceEntityId = Row.Identity.GetEntityId();
    Identity.SourceKind = Request.Kind;
    Identity.DeathIncidentId = FGuid::NewGuid();
    auto* Body = World->SpawnActor<AMythicCorpse>();
    if (!Body) return false;
    Body->ServerInitializeFromDeath(Identity, 1, FTransform(Request.Location));
    if (!TestTrue(TEXT("The Mass body supplies a harvestable corpse"),
        Body->ServerCaptureBody(Group[0], *Kind, false, FVector::ZeroVector, {}))) return false;
    auto* Inventory = Body->GetContainerInventory();
    if (!Inventory->GetNumSlots()) Inventory->InitializeSlots();
    const int32 Slots = Inventory->CountEmptyPickupSlots(Inventory->GetNumSlots());
    auto Yield = Kind->Profile.HarvestYields[0];
    const int32 Stack = Yield.Item->StackSizeMax;
    if (!TestTrue(TEXT("Real item and container can stack"), Slots > 0 && Stack > 0)) return false;
    Yield.Quantity = Slots * Stack + 1;
    Yield.LevelsPerUnit = 0;
    Body->ServerInitializeHarvest({Yield});
    auto* Hunter = FResidentViewWorld::Observer(*World, Request.Location - FVector::ForwardVector * 150., Request.Location);
    if (!Hunter) return false;
    FMythicInteractionData Prompt;
    if (!TestTrue(TEXT("The player gets a Skin action"), IMythicInteractable::Execute_GetInteractionData(Body, Hunter->GetPawn(), Prompt))) return false;
    if (!Inventory->TryResetSlots()) return false;
    IMythicInteractable::Execute_OnPrimaryInteract(Body, Hunter->GetPawn());
    TestTrue(TEXT("A failed first batch leaves the body unclaimed"), !Body->IsSkinned() && !Body->Server_IsOpener(Hunter));
    Inventory->InitializeSlots();
    IMythicInteractable::Execute_OnPrimaryInteract(Body, Hunter->GetPawn());
    if (!TestTrue(TEXT("Skin opens the first batch"), Body->IsSkinned() && Body->HasSearchableLoot() && Body->Server_IsOpener(Hunter))) return false;
    TOptional<EMythicYieldQuality> Grade;
    TSet<FGuid> Items;
    for (const int32 Expected : {Yield.Quantity - 1, 1}) {
        int32 Units = 0;
        for (int32 i = 0; i < Inventory->GetNumSlots(); ++i) {
            auto* Item = Inventory->GetItem(i);
            if (!Item) continue;
            const auto Quality = UYieldQualityFragment::GetTierOfInstance(Item);
            if (!Grade.IsSet()) Grade = Quality;
            TestTrue(TEXT("The refill has fresh stacks of the original grade"), !Items.Contains(Item->GetItemInstanceGuid())
                && Grade.GetValue() == Quality && Item->GetItemDefinition() == Yield.Item);
            Items.Add(Item->GetItemInstanceGuid());
            Units += Item->GetStacks();
            Inventory->ServerRemoveItem(Item, Item->GetStacks());
        }
        TestEqual(TEXT("The batch pays its precise balance"), Units, Expected);
        Body->ServerRefreshLoot();
    }
    IMythicInteractable::Execute_OnPrimaryInteract(Body, Hunter->GetPawn());
    TestTrue(TEXT("A second skin cannot duplicate the last stack"), !Body->HasSearchableLoot()
        && !IMythicInteractable::Execute_GetInteractionData(Body, Hunter->GetPawn(), Prompt));
    return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMythicPenPredationTest, "Mythic.LivingWorld.Husbandry.Predation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

void FMythicPenPredationTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const {
    Names = Commands = {TEXT("Wild"), TEXT("Pen")};
}

static bool StartPredation(FAutomationTestBase& Test, const TSharedPtr<FResidentViewWorld>& Fixture, bool bWild) {
    auto* World = Fixture->Game->GetWorld();
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto* Stock = Living->GetDomesticPopulation();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    FMythicNpcSpawnRequest Request;
    Request.Seed = 817;
    FVector Center(35000., 42000., 15000.);
    FMythicEntityId Site;
    FMassEntityHandle Prey;
    if (bWild) {
        Request.Purpose = EMythicNpcPurpose::Ecology;
        Request.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Goat.Plains"));
        Request.Location = Center;
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Center);
        FMythicNpcSpawn Goat;
        if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, Goat)) return false;
        const auto Herd = MythicNpcSpawner::CreateNpcs(Manager, {Goat}, EMythicNpcParts::Debug);
        if (Herd.Num() != 1) return false;
        Prey = Herd[0];
    } else {
        const auto Keeper = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
        const FTransform Gate(Center);
        Site = Stock->Deploy(Keeper, Gate);
        if (!Site.IsValid()) return false;
        Center = Stock->FindPen(Site)->Center();
        Request.Purpose = EMythicNpcPurpose::Pen;
        Request.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Sheep"));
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
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Seed = 118;
    Request.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Wolf"));
    Request.LivestockRadius = 0.f;
    FMythicNpcSpawn NpcRow;
    if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, NpcRow)) return false;
    // The seeded projection keeps body size and temperament stable across test worlds.
    const auto Pack = MythicNpcSpawner::CreateNpcs(Manager, {NpcRow}, EMythicNpcParts::Debug);
    if (Pack.Num() != 1) return false;
    const auto Wolf = Pack[0];
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Prey, Center}, {Wolf, Center - FVector::ForwardVector * 85.}});
    const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Prey).GetEntityId();
    const auto Hunter = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Wolf).GetEntityId();
    float Hunger = 0.f;
    float Thirst = 0.f;
    if (!Test.TestTrue(TEXT("Prey has metabolism before combat"), Living->ReadNpcNeeds(Prey, Id, Hunger, Thirst))) return false;
    const auto& HunterFight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Wolf);
    if (!Test.TestTrue(TEXT("The hunter has combat pressure before its first hit"), HunterFight.StartingPressure > 0.f)) return false;
    const auto Needs = FMythicMetabolism::Initial(Hunter, true);
    if (!Test.TestTrue(TEXT("The hunter consumes nourishment"), Needs.Nourishment.PerSecond < 0.f)) return false;
    const auto Born = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Wolf).Values.WrittenAt;
    const double HungryAt = Born + (Needs.Nourishment.Value - .01f * Needs.MaxNourishment) / -Needs.Nourishment.PerSecond;
    Clock->Restore(FMath::Max(Clock->GetWorldTime(), HungryAt));
    if (!Test.TestTrue(TEXT("The wolf is hungry on Mass"), Living->ReadNpcNeeds(Wolf, Hunter, Hunger, Thirst) && Hunger > .95f)) return false;
    const FMythicStrikeTarget Target{Prey, Id};
    auto& Combat = Living->MassCombat();
    TStrongObjectPtr<UMythicNpcFightProcessor> Processor(NewObject<UMythicNpcFightProcessor>(World));
    Processor->CallInitialize(World, Manager.AsShared());
    const auto Decide = [Processor, &Manager] {
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
        UE::Mass::Executor::Run(*Processor, Context);
    };
    if (bWild) {
        auto& Route = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Wolf);
        const auto& Habitat = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Wolf);
        const float Territory = Living->GetTerritoryGrid()->GetCellSize() * Habitat.TerritorialRadius;
        const double Range = FMath::Max(Territory, Route.RoamRadius) + HunterFight.Pursuit;
        const FVector Start = Route.Anchor;
        Route.Anchor -= FVector::ForwardVector * (Range + HunterFight.Awareness);
        Decide();
        Test.TestFalse(TEXT("A hunter beyond its range leaves unprovoked prey alone"), Route.bEngaged || Combat.IsStriking(Wolf, Hunter, Target));
        Route.TravelTo(Center + FVector::ForwardVector * HunterFight.Pursuit);
        Test.TestTrue(TEXT("A traveller can hunt along the route"), Route.WithinPursuitRange(Start, Territory, HunterFight.Pursuit));
        Test.TestFalse(TEXT("Travel cannot extend pursuit across the map"),
            Route.WithinPursuitRange(Start + FVector::RightVector * (Range + HunterFight.Awareness), Territory, HunterFight.Pursuit));
        Clock->Restore(Clock->GetWorldTime() + HunterFight.NaturalWindup);
        const auto& Escape = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Prey);
        Manager.GetFragmentDataChecked<FMassVelocityFragment>(Prey).Value = FVector::ForwardVector * Escape.TopSpeed();
    }
    Decide();
    if (!Test.TestTrue(TEXT("The hungry wolf begins its swing on Mass"),
        Combat.IsStriking(Wolf, Hunter, Target))) {
        Test.AddError(FString::Printf(TEXT("Hunter reaction %d, reach %.1f, hunger %.2f, temperament %.2f"),
            int32(HunterFight.Reaction), HunterFight.Reach, Hunger, HunterFight.Temperament));
        return false;
    }

    if (bWild) {
        const auto& Escape = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Prey);
        const auto& Reaction = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Prey);
        Test.TestTrue(TEXT("Wild predation needs no pen"), Living->GetSites()->IsEmpty());
        Test.TestTrue(TEXT("The prey can move"), Escape.RoamRadius > 0.f);
        Test.TestTrue(TEXT("The prey can perceive its surroundings"), Reaction.SightIndex != INDEX_NONE);
        Test.TestTrue(*FString::Printf(TEXT("The prey flees the approaching predator (reaction %d, route %s, roam %.1f)"),
            int(Reaction.Reaction), *Escape.CombatGoal.ToString(), Escape.RoamRadius),
            Escape.bEscaping && Escape.CombatGoal.X > Center.X);
        const auto& Pursuit = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Wolf);
        const FVector Committed = Pursuit.CombatGoal;
        Test.TestTrue(TEXT("The hunter carries its stride into the windup"), !Pursuit.bHold && Committed.X > Center.X);
        Manager.GetFragmentDataChecked<FMassVelocityFragment>(Prey).Value = FVector::RightVector * Escape.TopSpeed();
        Clock->Restore(Clock->GetWorldTime() + HunterFight.NaturalWindup * .5);
        Decide();
        Test.TestTrue(TEXT("A sidestep cannot redirect a committed strike"), Combat.IsStriking(Wolf, Hunter, Target)
            && !Pursuit.bHold && Pursuit.CombatGoal == Committed);
    } else {
        Test.TestTrue(TEXT("The hunter plants its feet at stationary prey"),
            Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Wolf).bHold);
    }
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Fixture, World, Living, Clock, Stock, Site, Wolf, Prey, bWild,
        Hunter, Id, Decide, Hunger, &Manager, Until = Clock->GetWorldTime() + 64.] {
        Clock->Restore(Clock->GetWorldTime() + .25);
        Decide();
        Manager.FlushCommands();
        const bool bKilled = Living->GetPersistentNPCRegistry()->IsPermaDead(Id)
            || (Manager.IsEntityActive(Prey) && Manager.DoesEntityHaveElement<FMythicDeadTag>(Prey));
        FMythicCondition Wound;
        const bool bHit = bKilled || (Living->ReadBodyCondition(Prey, Id, Wound) && Wound.StrikesTaken > 0 && Wound.Health.Value < Wound.MaxHealth);
        if ((bWild ? !bHit : !Stock->Members(Site).IsEmpty()) && Clock->GetWorldTime() < Until) return false;
        Test.TestTrue(TEXT("The wolf damaged its prey"), bHit);
        Test.TestEqual(TEXT("Predation needs no NPC pawn"), MythicTestIdentity::CountNpcPawns(*World), 0);
        const auto& Row = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Wolf);
        const auto Vitals = Living->ReadBodyVitals(Wolf, Row, Clock->GetWorldTime());
        Test.TestTrue(TEXT("The same hunter has combat pressure after the hit"),
            Row.Values.Subject == Hunter && Vitals.EffectivePressure > 0.f);
        float Remaining, Water;
        if (!Test.TestTrue(TEXT("The hunter keeps its metabolism"), Living->ReadNpcNeeds(Wolf, Hunter, Remaining, Water))) return true;
        Test.AddInfo(FString::Printf(TEXT("Mass predation %s, prey %.2f/%.2f, killed %d, hunger %.3f to %.3f"),
            bWild ? TEXT("wild") : TEXT("pen"), Wound.Health.Value, Wound.MaxHealth, bKilled, Hunger, Remaining));
        if (!bWild) {
            Test.TestTrue(TEXT("Predation retires the identity and frees its space"), Stock->Members(Site).IsEmpty()
                && !Stock->Find(Id).IsSet() && Living->GetPersistentNPCRegistry()->IsPermaDead(Id));
            Test.TestTrue(TEXT("The kill feeds the wolf"), Remaining < Hunger);
        }
        return true;
    }));
    return true;
}

bool FMythicPenPredationTest::RunTest(const FString& Parameters) {
    auto Fixture = MakeShared<FResidentViewWorld>();
    auto* World = Fixture->Start();
    if (!World) return false;
    World->BeginPlay();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, bWild = Parameters == TEXT("Wild"), Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            TestTrue(TEXT("The hunter commits a Mass attack"), StartPredation(*this, Fixture, bWild));
        });
    }));
    return true;
}

static bool CheckPracticeTarget(FAutomationTestBase& Test, UGameInstance& Game) {
    auto* World = Game.GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Registry = Living->GetDesignerSpawnerRegistry();
    auto* Records = Living->GetPersistentNPCRegistry();
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    FMythicPlacementParams Placement;
    Living->GetRoleKind()->Body.SetDimensions(Placement);
    const FTransform Spawn(FVector(35000., 42000., 15000.));
    const FName PracticeKey(TEXT("PracticeTest"));
    auto* Post = World->SpawnActorDeferred<AMythicDesignerSpawner>(AMythicDesignerSpawner::StaticClass(), Spawn);
    Post->DesignerId = PracticeKey;
    Post->Assignment = MythicTestIdentity::TrainingAssignment();
    Post->AuthoredWorldIdentityGuid = FGuid::NewGuid();
    Post->FinishSpawning(Spawn);
    FMythicDesignerSpawnerTestAccess::Evaluate(*Post);
    if (!Test.TestEqual(TEXT("An exact catalog placement supplies its own role"), Post->GetLiveCount(), 1)) return false;
    const auto Practice = Registry->Find(PracticeKey)->Alive[0];
    const auto* Target = Records->FindResident(Practice.EntityId);
    const auto* Spawned = Records->FindIdentityRecord(Practice.EntityId);
    Test.TestTrue(TEXT("The training target keeps its assignment without an employer or inventory"),
        Target && !Target->Faction.IsValid() && Target->Possessions.IsEmpty() && Practice.bStationary
        && Spawned && Spawned->Origin.Assignment == Post->Assignment
        && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Practice.Entity).GetAssignment() == Post->Assignment);
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Practice.Entity, Practice.Placement.GetLocation()}});
    const auto* Shown = Views->Find(Practice.Entity);
    if (!Test.TestTrue(TEXT("A mounted post needs no outfit or skeletal draw"), Shown && Shown->Frame.IsStationary()
        && Shown->Frame.Outfit.Parts.IsEmpty() && Shown->Frame.Cover().IsValid())) return false;
    const auto Instance = Shown->Frame.Instance;
    const FMythicEntityPresentationView Projection(World, Instance);
    Test.TestTrue(TEXT("A posted target publishes only its public cover and a head anchor"),
        Projection.IsValid() && !Projection.GetOwner() && Projection.GetPublicIdentitySnapshot().IsActive()
        && Projection.GetPublicIdentitySnapshot().PublicKindTag == MythicEntityPresentationTags::EntityKindConstruct
        && Projection.GetPresentationAnchorWorldLocation().Z > Practice.Placement.GetLocation().Z);
    Test.TestFalse(TEXT("Reading a practice post teaches no living kind"), Projection.GetBestiaryPage().IsValid());
    auto* Viewer = FResidentViewWorld::Observer(*World, Spawn.GetLocation() - FVector::ForwardVector * Placement.CapsuleHalfHeight * 2.,
        Projection.GetInteractionWorldLocation());
    if (!Viewer) return false;
    auto* Player = Viewer->GetPlayerState<AMythicPlayerState>();
    auto* Grants = Player ? Player->GetEntityActionGrantComponent() : nullptr;
    if (!Test.TestNotNull(TEXT("The viewer owns an action ledger"), Grants)) return false;
    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(&Game));
    Notices->Bind(Viewer);
    Viewer->ServerRequestContextActionOfferRefresh(Instance);
    TArray<FMythicReplicatedContextActionGrant> Actions;
    Grants->GatherCurrentActionGrantsForSubject(Instance, Actions);
    if (!Test.TestTrue(TEXT("A nearby player can read the post"),
        Actions.Num() == 1 && Actions[0].ActionTag == FGameplayTag::RequestGameplayTag(TEXT("Context.Action.NPC.Read")))) return false;
    const auto& Action = Actions[0];
    Viewer->ServerExecuteContextAction(Instance, Action.ActionTag, Action.OfferRevision);
    FMythicReplicatedContextActionGrant Current;
    Test.TestFalse(TEXT("Reading consumes the exact grant"), Grants->FindActionGrant(Instance, Action.ActionTag, Current)
        && Current.OfferRevision == Action.OfferRevision);
    if (!World->IsNetMode(NM_DedicatedServer)) {
        Test.TestEqual(TEXT("The instructions reach the owner"), Notices->NoticeCount, 1);
        Test.TestTrue(TEXT("The owner sees the instructions"), Notices->LastNotice.Kind == EMythicNoticeKind::Dialogue
            && !Notices->LastNotice.Text.IsEmpty());
    }
    Viewer->ServerExecuteContextAction(Instance, Action.ActionTag, Action.OfferRevision);
    if (!World->IsNetMode(NM_DedicatedServer)) {
        Test.TestTrue(TEXT("Replaying the same grant is rejected"), Notices->NoticeCount == 2 && Notices->LastNotice.Kind == EMythicNoticeKind::Warning);
    }
    Viewer->ServerRequestContextActionOfferRefresh({});
    MythicMassCombat::FEventTarget Body;
    if (!Test.TestTrue(TEXT("A practice post can be hit"),
        Living->MassCombat().Describe(Manager, {Practice.Entity, Practice.EntityId}, Body))) return false;
    Test.TestTrue(TEXT("A practice post has no page, hunting credit or testimony"), !Body.Tags.HasTag(CODEX_BESTIARY_ROOT)
        && !Body.Tags.HasTag(TAG_NPC_HUNTABLE) && !Body.Tags.HasTag(TAG_NPC_WITNESS));
    FMythicCondition Life;
    Test.TestTrue(TEXT("Damage is visible before depletion"),
        MythicMassHit::NpcHitsNpc(*Living, Practice.Entity, Practice.Entity, 1.f).Lost > 0.f
        && Living->ReadBodyCondition(Practice.Entity, Practice.EntityId, Life)
        && Life.Health.Value > 0.f && Life.Health.Value < Life.MaxHealth);
    // One point of damage is less than one step of the published health fraction.
    MythicMassHit::NpcHitsNpc(*Living, Practice.Entity, Practice.Entity, Life.MaxHealth / 2.f);
    const auto Wounded = FMythicEntityPresentationView(World, Instance).GetPublicVitalitySnapshot();
    Test.TestTrue(TEXT("The published health belongs to the same instance"), Wounded.IsCurrentFor(Instance));
    Test.TestTrue(TEXT("Injury publishes fractional vitality"), Wounded.HealthFractionQuantized > 0 && Wounded.HealthFractionQuantized < MAX_uint8);
    for (int32 Attempt = 0; Attempt < 2; ++Attempt) {
        const bool bKilled = MythicMassHit::NpcHitsNpc(*Living, Practice.Entity, Practice.Entity, Life.MaxHealth * 100.f).bKilled;
        Manager.FlushCommands();
        if (!Test.TestTrue(TEXT("A depleted target stays alive and refills"), !bKilled
            && Living->ReadBodyCondition(Practice.Entity, Practice.EntityId, Life)
            && Registry->Owns(Practice.EntityId) && !Records->IsPermaDead(Practice.EntityId)
            && Manager.IsEntityActive(Practice.Entity) && Life.Health.Value == Life.MaxHealth
            && Registry->Find(PracticeKey)->SpawnsEver == 1
            && FMythicEntityPresentationView(World, Instance).GetPublicHealthFraction() == 1.f)) return false;
    }
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!Test.TestFalse(TEXT("The target's identity and health can be saved"), Writer.IsError())) return false;
    FMemoryReader Reader(Bytes);
    Living->LoadLivingWorld(Reader);
    const auto* State = Registry->Find(PracticeKey);
    if (!Test.TestTrue(TEXT("The target returns once"), !Reader.IsError() && State && State->Alive.Num() == 1
        && State->SpawnsEver == 1 && State->Alive[0].EntityId == Practice.EntityId)) return false;
    const auto& Restored = State->Alive[0];
    const auto* Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Restored.Entity);
    if (!Test.TestTrue(TEXT("The restored Mass identity keeps the exact post"), Identity && Identity->GetAssignment() == Post->Assignment
        && Restored.bStationary)) return false;
    MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Restored.Entity, Restored.Placement.GetLocation()}});
    if (!Test.TestTrue(TEXT("The restored post is still the practice target"),
        Living->MassCombat().Describe(Manager, {Restored.Entity, Practice.EntityId}, Body)
        && Body.Tags.HasTag(Post->Assignment))) return false;
    const bool bKilled = MythicMassHit::NpcHitsNpc(*Living, Restored.Entity, Restored.Entity, Life.MaxHealth * 100.f).bKilled;
    Manager.FlushCommands();
    Test.TestTrue(TEXT("Practice still refills after loading"), !bKilled && !Records->IsPermaDead(Practice.EntityId)
        && Living->ReadBodyCondition(Restored.Entity, Practice.EntityId, Life) && Life.Health.Value == Life.MaxHealth);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPracticeTargetTest, "Mythic.LivingWorld.DesignerSpawner.PracticeTarget",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPracticeTargetTest::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, [](FAutomationTestBase& Test, UGameInstance& Game) {
        Test.TestTrue(TEXT("Every step with the practice post ran"), CheckPracticeTarget(Test, Game));
    }));
    return true;
}
#endif
