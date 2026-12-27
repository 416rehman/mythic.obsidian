#include "Tests/Combat/MythicNpcTestWorld.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicCombatComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassNavigationProcessors.h"
#include "MassProcessingContext.h"
#include "MassSimulationSubsystem.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseIdentity.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

FMythicNpcTestWorld::FMythicNpcTestWorld() : Game(NewObject<UGameInstance>(GEngine)) {}

FMythicNpcTestWorld::~FMythicNpcTestWorld() {
    for (const auto Entity : Entities) {
        if (Manager->IsEntityValid(Entity)) Manager->DestroyEntity(Entity);
    }
    if (World) DestroyOwnedAbilityTestWorld(Game.Get());
}

bool FMythicNpcTestWorld::Open(FAutomationTestBase &Test) {
    Game->InitializeStandalone();
    World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Test.TestTrue(TEXT("The authority owns a live Mass population"),
        Mass && Living && Living->IsSystemActive() && Living->GetPersistentNPCRegistry())) return false;
    Manager = &Mass->GetMutableEntityManager();
    return true;
}

FMassEntityHandle FMythicNpcTestWorld::Create(FGameplayTag Role, EMythicEntityIdentityProvenance Provenance, FMythicEntityId Existing) {
    const UScriptStruct *Composition[] = {
        FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(), FMythicNPCTag::StaticStruct()
    };
    TArray<FMassEntityHandle> Created;
    const auto Creation = Manager->BatchCreateEntities(Manager->CreateArchetype(MakeArrayView(Composition)), 1, Created);
    const auto Entity = Created[0];
    Entities.Add(Entity);
    auto &Identity = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    auto& Inputs = MythicTestIdentity::Edit(Identity);
    Inputs.KindTag = MythicNpcSpawner::GetKinds().RoleKind->Profile.KindTag;
    Inputs.RoleTag = Role;
    Inputs.NameSeed = GetTypeHash(Role);
    Inputs.EntityId = Existing.IsValid() ? Existing
        : Living->GetPersistentNPCRegistry()->AllocateEntityIdentity(Inputs.NameSeed, Provenance);
    return Entity;
}

void FMythicNpcTestWorld::Activate(FMassEntityHandle Entity, const FVector &Location) {
    if (!Manager->DoesEntityHaveElement<FMythicSignificanceFragment>(Entity)) {
        Manager->AddFragmentToEntity(Entity, FMythicSignificanceFragment::StaticStruct());
    }
    const MythicNpcSpawner::FAgentSite Site{Entity, Location};
    MythicNpcSpawner::ActivateAgents(*Manager, *Living, MakeArrayView(&Site, 1));
}

FMassEntityHandle FMythicNpcTestWorld::Place(FGameplayTag Role, EMythicEntityIdentityProvenance Provenance, const FVector &Location) {
    const auto Entity = Create(Role, Provenance);
    Activate(Entity, Location);
    return Entity;
}

bool FMythicNpcTestWorld::SpawnWearer(FAutomationTestBase &Test) {
    Player = MythicNpcPossessionTests::CreateWearer(Test, World);
    if (!Player) return false;
    Controller = Cast<AMythicPlayerController>(Player->GetOwner());
    if (!Controller) return false;
    Pawn = World->SpawnActor<AMythicCharacter_Player>();
    if (!Pawn) return false;
    Controller->Possess(Pawn);
    Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    auto *ASC = Player->GetCombatComponent();
    return Test.TestTrue(TEXT("The character owns the equipped player's abilities"),
        ASC && ASC->GetAvatarActor() == Pawn && Pawn->GetCombatComponent() == ASC);
}

bool FMythicNpcTestWorld::SpawnPlayer() {
    Player = World->SpawnActor<AMythicPlayerState>();
    Controller = World->SpawnActor<AMythicPlayerController>();
    Pawn = World->SpawnActor<AMythicCharacter_Player>();
    if (!Player || !Controller || !Pawn) return false;
    Controller->PlayerState = Player;
    Player->SetOwner(Controller);
    if (!Player->AuthoritySetPersistentEntityId(FMythicEntityId::FromAuthorityGuid(
            EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()))) return false;
    Controller->Possess(Pawn);
    return Pawn->GetController() == Controller;
}

FMassEntityHandle FMythicNpcTestWorld::PlaceWild(const TCHAR *Kind, const FVector &Location) {
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Kind = FGameplayTag::RequestGameplayTag(Kind);
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Location);
    FMythicNpcSpawn Spawn;
    if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, Spawn)) return {};
    const auto Created = MythicNpcSpawner::CreateNpcs(*Manager, MakeArrayView(&Spawn, 1));
    if (Created.Num() != 1) return {};
    const MythicNpcSpawner::FAgentSite Site{Created[0], Location};
    MythicNpcSpawner::ActivateAgents(*Manager, *Living, MakeArrayView(&Site, 1));
    Entities.Add(Created[0]);
    return Created[0];
}

void FMythicNpcTestWorld::IndexTargets() {
    auto *Grid = NewObject<UMassNavigationObstacleGridProcessor>(World);
    Grid->CallInitialize(World, Manager->AsShared());
    UE::Mass::FProcessingContext Frame(Manager->AsShared(), World->GetDeltaSeconds());
    UE::Mass::Executor::Run(*Grid, Frame);
    Manager->FlushCommands();
}

void FMythicNpcTestWorld::AdvanceTo(double Time) {
    World->GetSubsystem<UMythicClockSubsystem>()->Restore(Time);
    Living->MassCombat().Advance(*Manager, *World->GetSubsystem<UMythicCognitiveBrainSubsystem>(), Time);
}

void FMythicNpcTestWorld::FinishSightLines(UWorld &World) {
    for (int32 Frame = 0; Frame < 2; ++Frame) World.Tick(LEVELTICK_All, 0.f);
}

void FMythicNpcTestWorld::Step(double Seconds) {
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Cadence = GetDefault<UMythicClockSettings>()->SimulationCadence();
    const int32 Budget = FMath::Max(1, Cadence->BudgetFor(World->GetNetMode()));
    const int32 Frames = FMath::CeilToInt(Seconds / (Cadence->IntervalSeconds * Budget));
    Clock->Restore(Clock->GetWorldTime() + Seconds);
    for (int32 Index = 0; Index <= Frames; ++Index) {
        World->Tick(LEVELTICK_All, 0.f);
        if (Living->SimThread) Living->SimThread->FinishDispatchedWork();
    }
}

FMythicCondition FMythicNpcTestWorld::Read(FMassEntityHandle Entity) const {
    FMythicCondition Result;
    const auto &Identity = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    Living->ReadBodyCondition(Entity, Identity.GetEntityId(), Result);
    return Result;
}

const UMythicCorpses::FRecord *FMythicNpcTestWorld::FindCorpse(const FMythicEntityId &Subject) const {
    return Living->GetCorpses()->Find(Subject);
}

FMythicEntityId FMythicNpcTestWorld::LayBody(const FVector &Location) {
    return LayBody(Place(MythicTestIdentity::BanditRole(), EMythicEntityIdentityProvenance::Runtime, Location));
}

FMythicEntityId FMythicNpcTestWorld::LayBody(FMassEntityHandle Dying) {
    const auto &Identity = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Dying);
    FMythicCorpseIdentity Death;
    Death.SourceEntityId = Identity.GetEntityId();
    Death.SourceKind = Identity.GetKindTag();
    Death.RoleTag = Identity.GetRoleTag();
    FMythicFactionData Side;
    if (Living->GetFactionDatabase()->GetFaction(Identity.GetFaction(), Side)) Death.Faction = Side.FactionTag;
    Death.DeathIncidentId = FGuid::NewGuid();
    const bool bLaid = Living->GetCorpses()->Lay(Death, Dying, Manager->GetFragmentDataChecked<FTransformFragment>(Dying).GetTransform(), FVector::ZeroVector, {});
    Manager->DestroyEntity(Dying);
    return bLaid ? Death.SourceEntityId : FMythicEntityId();
}

void FMythicNpcTestWorld::ReloadBody(FMassEntityHandle Entity) {
    auto &Row = Manager->GetFragmentDataChecked<FMythicConditionFragment>(Entity);
    check(Row.StatusSpill == INDEX_NONE);
    FMythicCondition Saved;
    static_cast<FMythicConditionValues &>(Saved) = Row.Values;
    Saved.Subject = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    Row = {};
    Living->StoreBodyCondition(Entity, Row, MoveTemp(Saved));
}

const UMythicStatusEffectDefinition *FMythicNpcTestWorld::FindStatus(EMythicStatusMeter Meter) const {
    const auto *Registry = Game->GetSubsystem<UMythicStatusRegistry>();
    return Registry ? Registry->FindStatusByMeter(Meter) : nullptr;
}

bool RunNpcTest(FAutomationTestBase &Test, TFunction<bool(FAutomationTestBase &, FMythicNpcTestWorld &)> Exercise) {
    const auto Fixture = MakeShared<FMythicNpcTestWorld>();
    if (!Fixture->Open(Test)) return false;
    Fixture->World->BeginPlay();
    // The path processor retires every agent on this navigation-free map. A pause takes effect at frame end.
    Fixture->World->GetSubsystem<UMassSimulationSubsystem>()->PauseSimulation();
    Fixture->World->Tick(LEVELTICK_All, 0.f);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Fixture, Exercise = MoveTemp(Exercise), Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(Test, *Fixture->Game, [&] {
            Test.TestTrue(TEXT("Every step of the exercise ran"), Exercise(Test, *Fixture));
        });
    }));
    return true;
}
#endif
