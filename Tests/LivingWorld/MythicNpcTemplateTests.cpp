#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassReplicationTrait.h"
#include "MassSimulationLOD.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAgentReplicationTest, "Mythic.Replication.NpcBubble.TemplateAndMotion",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAgentReplicationTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto* Asset = Settings.Agents.Template.LoadSynchronous();
    const auto* Trait = Asset ? Cast<UMassReplicationTrait>(Asset->FindTrait(UMassReplicationTrait::StaticClass())) : nullptr;
    if (!TestNotNull(TEXT("Movement template has stock Mass replication"), Trait)) return false;
    const auto& Params = Trait->Params;
    TestTrue(TEXT("One public stream serves every NPC"), Params.BubbleInfoClass == AMythicNpcBubble::StaticClass()
        && Params.ReplicatorClass == UMythicNpcReplicator::StaticClass());
    TestTrue(TEXT("A viewer can receive the entire close fight"), Params.LODMaxCountPerViewer[EMassLOD::High] >= Settings.EmbodimentPool.HusksPerPlayer
        && Settings.MaxSpeciesInstancesPerView >= Settings.EmbodimentPool.HusksPerPlayer
        && Settings.MaxModularInstancesPerView >= Settings.EmbodimentPool.HusksPerPlayer);
    for (int32 Level = EMassLOD::High; Level < EMassLOD::Off; ++Level) {
        TestTrue(TEXT("Detail falls with distance"), Params.LODDistance[Level + 1] > Params.LODDistance[Level]
            && Params.UpdateInterval[Level] > 0.f && Params.UpdateInterval[Level + 1] >= Params.UpdateInterval[Level]);
    }

    FMythicNpcView View;
    View.ReceivedAt = 1.;
    View.Interval = Params.UpdateInterval[EMassLOD::High];
    View.Previous = FTransform(FRotator(0., 179., 0.));
    View.Frame.Motion.Yaw = FRotator::CompressAxisToShort(-179.);
    View.Frame.Motion.Location = FVector(100., 200., 300.);
    const auto Mid = View.Sample(View.ReceivedAt + View.Interval / 2.);
    TestTrue(TEXT("Motion follows the shorter arc across the yaw seam"), Mid.GetRotation().GetForwardVector().X < -.99
        && Mid.GetLocation().Equals(View.Frame.Motion.Location * .5));
    TestTrue(TEXT("Late packets never run past the last authority sample"),
        View.Sample(View.ReceivedAt + View.Interval * 2.).Equals(View.Frame.Pose()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDeferredPatrolTest, "Mythic.LivingWorld.PopulationCensus.DeferredPatrol",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDeferredPatrolTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto* Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>();
    if (!TestTrue(TEXT("Authority population is ready"), Living && Living->IsSystemActive() && Mass && Census)) return false;

    const auto* Grid = Living->GetTerritoryGrid();
    const auto* Factions = Living->GetFactionDatabase();
    const auto* Registry = Living->GetPersistentNPCRegistry();
    if (!TestTrue(TEXT("Authority identity and territory"), Grid && Factions && Registry)) return false;
    FMythicPedSpawnRequest Request;
    // An observer that runs before the initializer would count both members in the default cell.
    Request.Cell = FMythicCellCoord(Grid->GetWidth() / 2, Grid->GetHeight() / 2);
    Request.Location = Grid->CellToWorld(Request.Cell);
    const auto& Catalog = Living->GetRoleCatalog();
    FMythicFactionId Other;
    Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Data) {
        if (Data.Status != EMythicFactionStatus::Active) return;
        if (!Request.SourceFaction.IsValid() && Data.bHasCivilianPopulation && Data.FactionTag != Catalog.EnemyFaction) {
            Request.SourceFaction = Id;
        } else {
            Other = Id;
        }
    });
    if (!TestTrue(TEXT("Two living factions and a non-default cell"), Request.SourceFaction.IsValid() && Other.IsValid()
        && Request.Cell != FMythicCellCoord{})) return false;

    using ESpawn = EMythicPedPurpose;
    using EPhase = EMythicSchedulePhase;
    using EOrigin = EMythicEntityIdentityProvenance;
    const auto& Settings = UMythicPopulationSettings::Get();
    const struct {
        ESpawn Purpose;
        FGameplayTag Role;
        EPhase Phase;
        EOrigin Origin;
    } Cases[] = {
        {ESpawn::Patrol, Settings.Patrol.SoldierRoleTag, EPhase::Idle, EOrigin::TerritoryPatrol},
        {ESpawn::Passerby, Settings.Patrol.TravelerRoleTag, EPhase::Travel, EOrigin::TerritoryTraveler},
        {ESpawn::Group, Settings.Traveler.PatrolRoleTag, EPhase::Social, EOrigin::DynamicGroup},
        {ESpawn::Traveler, Settings.Traveler.CaravanRoleTag, EPhase::Work, EOrigin::RouteTraveler}
    };
    FMythicHumanoidPedData Members[2];
    for (const auto& Case : Cases) {
        Request.Purpose = Case.Purpose;
        Request.Role = Case.Role;
        const bool bFromTown = Case.Purpose == ESpawn::Group || Case.Purpose == ESpawn::Traveler;
        Request.SettlementEconomy.Reset();
        if (bFromTown) Request.SettlementEconomy = EMythicSettlementEconomy::Generic;
        MythicPedFactory::FRoleBatch Roles;
        FMythicHumanoidPedData Member;
        const int32 Records = Registry->GetIdentityCount();
        auto Invalid = Request;
        Invalid.SourceFaction = {};
        TestFalse(TEXT("A purpose needs a living source faction"), MythicPedFactory::Resolve(*Living, Invalid, Roles));
        Invalid = Request;
        Invalid.Role = FGameplayTag{};
        TestFalse(TEXT("A purpose needs an explicit role"), MythicPedFactory::Resolve(*Living, Invalid, Roles));
        Invalid.Role = Catalog.EnemyFaction;
        TestFalse(TEXT("A faction tag cannot stand in for a role"), MythicPedFactory::Resolve(*Living, Invalid, Roles));
        Invalid = Request;
        if (bFromTown) Invalid.SettlementEconomy.Reset();
        else Invalid.SettlementEconomy = EMythicSettlementEconomy::Generic;
        TestFalse(TEXT("Reject the wrong settlement context"), MythicPedFactory::Resolve(*Living, Invalid, Roles));
        if (!TestTrue(*FString::Printf(TEXT("Resolve %s"), *Case.Role.ToString()), MythicPedFactory::Resolve(*Living, Request, Roles))) return false;
        Invalid = Request;
        Invalid.SourceFaction = Other;
        TestFalse(TEXT("A different faction cannot reuse the batch"), MythicPedFactory::PrepareSpawn(*Living, Invalid, Roles, Member));
        Invalid.SourceFaction = {};
        TestFalse(TEXT("Dropping the source cannot reuse the batch"), MythicPedFactory::PrepareSpawn(*Living, Invalid, Roles, Member));
        TestEqual(TEXT("Rejected requests leave no identities"), Registry->GetIdentityCount(), Records);
        if (!TestTrue(TEXT("Issue the resolved identity"), MythicPedFactory::PrepareSpawn(*Living, Request, Roles, Member))) return false;
        const auto* Record = Registry->FindIdentityRecord(Member.Identity.GetEntityId());
        TestTrue(TEXT("Source role and faction survive"), Member.Identity.GetRoleTag() == Case.Role && Member.Identity.GetFaction() == Request.SourceFaction);
        TestTrue(TEXT("Purpose selects the starting phase and registry origin"), Member.Schedule.Phase == Case.Phase
            && Record && Record->Provenance == Case.Origin);
        if (Case.Purpose == ESpawn::Patrol) {
            Members[0] = Member;
            if (!TestTrue(TEXT("Issue a second patrol identity"), MythicPedFactory::PrepareSpawn(*Living, Request, Roles, Members[1]))) return false;
        }
    }

    auto& Manager = Mass->GetMutableEntityManager();
    Manager.FlushCommands();
    const auto Empty = MythicPedFactory::CreateEntities(Manager, EMythicNpcTemplate::Patrol, 0,
        [this](TConstArrayView<FMassEntityHandle>) { AddError(TEXT("An empty batch ran its initializer")); });
    TestTrue(TEXT("Empty request creates no handles"), Empty.IsEmpty());

    constexpr int32 Count = UE_ARRAY_COUNT(Members);
    const int32 Before = Census->GetNpcCountAtCell(Request.Cell);
    const int32 Tracked = Census->GetTrackedEntityCount();
    TArray<FMassEntityHandle> Patrol;
    Manager.Defer().PushCommand<FMassDeferredCreateCommand>([&](FMassEntityManager& Entities) {
        Patrol = MythicPedFactory::CreateEntities(Entities, EMythicNpcTemplate::Patrol, Count,
            [&](TConstArrayView<FMassEntityHandle> Handles) {
                if (!TestEqual(TEXT("Initialize the whole patrol together"), Handles.Num(), Count)) return;
                for (int32 Index = 0; Index < Count; ++Index) {
                    Members[Index].Initialize(Entities, Handles[Index]);
                }
                TestEqual(TEXT("The batch stays private during initialization"), Census->GetTrackedEntityCount(), Tracked);
            });
    });
    Manager.FlushCommands();
    if (!TestEqual(TEXT("Every member spawned"), Patrol.Num(), Count)
        || !TestTrue(TEXT("Distinct Mass handles"), Patrol[0] != Patrol[1])) return false;
    for (int32 Index = 0; Index < Count; ++Index) {
        TestTrue(TEXT("Patrol member has the soldier tag"), Manager.DoesEntityHaveElement<FMythicSoldierTag>(Patrol[Index]));
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Patrol[Index]);
        TestTrue(TEXT("Returned handles preserve input order"), Identity.GetEntityId() == Members[Index].Identity.GetEntityId());
    }
    TestEqual(TEXT("Census counts the initialized cell"), Census->GetNpcCountAtCell(Request.Cell), Before + Count);
    TArray<MythicPedFactory::FAgentSite> Sites;
    for (auto Entity : Patrol) Sites.Add({Entity, Request.Location});
    const auto Archetype = Manager.GetArchetypeForEntity(Patrol[0]);
    const auto* AgentAsset = UMythicPopulationSettings::Get().Agents.Template.Get();
    if (!TestTrue(TEXT("Agent composition is loaded with the spawn catalog"), AgentAsset
        && MythicPedFactory::SupportsAgents(AgentAsset->GetOrCreateEntityTemplate(*World)))) return false;
    MythicPedFactory::ActivateAgents(Manager, *Living, Sites);
    for (int32 Index = 0; Index < Count; ++Index) {
        const auto Entity = Patrol[Index];
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        TestTrue(TEXT("Movement preserves identity and condition on the same handle"),
            Identity.GetEntityId() == Members[Index].Identity.GetEntityId()
            && Manager.DoesEntityHaveElement<FMythicConditionFragment>(Entity)
            && Manager.DoesEntityHaveElement<FMassSimulationVariableTickFragment>(Entity)
            && Manager.DoesEntityHaveElement<FMassNavigationObstacleGridCellLocationFragment>(Entity)
            && Manager.DoesEntityHaveElement<FMassOffLODTag>(Entity)
            && Manager.DoesEntityHaveElement<FMassVelocityFragment>(Entity));
        const auto* Transform = Manager.GetFragmentDataPtr<FTransformFragment>(Entity);
        const auto* Key = Manager.GetFragmentDataPtr<FMythicNpcAnimationFragment>(Entity);
        TestTrue(TEXT("The projected site and animation use this record"), Transform && Transform->GetTransform().GetLocation() == Request.Location
            && Key && Key->LocomotionSet == Identity.GetKindTag() && Key->Seed == Identity.GetNameSeed());
    }
    TestEqual(TEXT("Promotion leaves census counts alone"), Census->GetTrackedEntityCount(), Tracked + Count);
    FMassEntityQuery Ticking(Manager.AsShared());
    Ticking.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly);
    Ticking.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    int32 WithTick = 0;
    FMassExecutionContext TickContext(Manager);
    Ticking.ForEachEntityChunk(TickContext, [&](FMassExecutionContext& Chunk) {
        if (Chunk.GetChunkFragmentPtr<FMassSimulationVariableTickChunkFragment>()) WithTick += Chunk.GetNumEntities();
    });
    TestEqual(TEXT("Variable tick has storage on every promoted chunk"), WithTick, Count);
    Manager.SwapTagsForEntity(Patrol[0], FMassOffLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
    const FVector LastStep = Request.Location + FVector::ForwardVector;
    Manager.GetFragmentDataChecked<FTransformFragment>(Patrol[0]).GetMutableTransform().SetLocation(LastStep);
    MythicPedFactory::ReleaseAgents(Manager, Patrol);
    const auto& Released = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Patrol[0]);
    TestTrue(TEXT("A returning NPC resumes at the last step"), Released.bHasSpawnOverride && Released.SpawnOverridePos == LastStep);
    for (int32 Index = 0; Index < Count; ++Index) {
        const auto Entity = Patrol[Index];
        TestTrue(TEXT("Demotion removes the current LOD, obstacle and motion while preserving the patrol"),
            Manager.GetArchetypeForEntity(Entity) == Archetype
            && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == Members[Index].Identity.GetEntityId());
    }
    TestEqual(TEXT("Demotion leaves the patrol registered"), Census->GetNpcCountAtCell(Request.Cell), Before + Count);
    Manager.BatchDestroyEntities(Patrol);
    TestEqual(TEXT("Retirement restores the cell count"), Census->GetNpcCountAtCell(Request.Cell), Before);
    TestEqual(TEXT("Retirement removes all patrol handles"), Census->GetTrackedEntityCount(), Tracked);
    return true;
}

#endif
