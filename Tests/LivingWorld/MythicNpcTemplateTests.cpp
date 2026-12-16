#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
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
#include "MassNavigationSubsystem.h"
#include "MassNavigationFragments.h"
#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/ObjectReplicationBridgeConfig.h"
#endif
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcPassingTest, "Mythic.LivingWorld.Mass.Agents.Passing",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcPassingTest::RunTest(const FString&) {
    const FVector Walk(160., 0., 0.);
    const FVector Ahead(130., 0., 25.);
    using MythicPedFactory::SeparationOffset;
    const FVector Along(20., 0., 7.);
    TestTrue(TEXT("A small body yields more space and the pair resolves the full overlap"),
        (SeparationOffset(-Along, 75.f, 25.f, false) - SeparationOffset(Along, 75.f, 50.f, true)).Equals(FVector(55., 0., 0.)));
    TestTrue(TEXT("Coincident centers choose opposite directions"),
        FVector::Dist(SeparationOffset({}, 60.f, 30.f, true), SeparationOffset({}, 60.f, 30.f, false)) == 60.);
    TestTrue(TEXT("Clear bodies need no correction"), SeparationOffset(Ahead, 75.f, 25.f, true).IsZero());
    using MythicPedFactory::PassingOffset;
    const float Outbound = PassingOffset(Walk, Ahead, -Walk, 80.f, .5f);
    const float Inbound = PassingOffset(-Walk, -Ahead, Walk, 80.f, .5f);
    TestTrue(TEXT("Oncoming walkers each take their own right"), Outbound > 0 && Inbound > 0);
    TestTrue(TEXT("A stationary bystander to the right leaves the left route open"),
        PassingOffset(Walk, Ahead + FVector(0., 15., 0.), {}, 80.f, 1.f) < 0.f);
    TestTrue(TEXT("A smaller pair has space on the same paths"),
        PassingOffset(Walk, Ahead + FVector(0., 15., 0.), {}, 12.f, 1.f) == 0.f);
    TestTrue(TEXT("Separated lanes, matching speed and obstacles behind do not change direction"),
        PassingOffset(Walk, Ahead + FVector(0., 90., 0.), -Walk, 80.f, 1.f) == 0.f
        && PassingOffset(Walk, Ahead, Walk, 80.f, 1.f) == 0.f
        && PassingOffset(Walk, -Ahead, Walk * 2., 80.f, 1.f) == 0.f);

    FMythicNpcAgentFragment Agent;
    Agent.Pursue(Ahead, 35.f, false);
    TestTrue(TEXT("The first chase interrupts a walk"), Agent.bReplan);
    Agent.bReplan = false;
    Agent.Pursue(Ahead * 2., 35.f, false);
    TestTrue(TEXT("Chasing a moving target keeps its corridor during pathfinding"), !Agent.bReplan && Agent.bRefresh);
    Agent.Pursue(Ahead, 35.f, true);
    TestTrue(TEXT("Entering reach stops the chase"), Agent.bReplan && Agent.bHold);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcStrideTest, "Mythic.LivingWorld.Mass.Agents.Stride",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcStrideTest::RunTest(const FString&) {
    FMassMovementParameters Gait;
    FMythicNpcAgentFragment Agent;
    Agent.RunSpeed = 640.f;
    const auto Step = [&](FVector Previous, double Force) {
        return MythicPedFactory::IntegrateStride(Gait, Agent, Previous, FVector::ForwardVector * Force, .5f, MAX_flt);
    };
    TestEqual(TEXT("Optional minimums default to off"), Step(FVector::ZeroVector, 2.).Size(), 1.);
    Gait.MinSpeedAccelerating = 14.f;
    Gait.MinSpeed = 7.f;
    TestEqual(TEXT("Starting uses the acceleration threshold"), Step(FVector::ZeroVector, 2.).Size(), 14.);
    TestTrue(TEXT("A stop does not manufacture motion"), Step(FVector::ZeroVector, 0.).IsZero());
    TestTrue(TEXT("Deceleration stops below the braking threshold"), Step(FVector::ForwardVector * 14., -16.).IsZero());
    TestEqual(TEXT("A fast runner keeps its own pace"), Step(FVector::ZeroVector, 2000.).Size(), 640.);
    Agent.SpeedMultiplier = .025f;
    TestTrue(TEXT("A deep slow scales the start and stop thresholds"), Step(FVector::ZeroVector, 1.).Size() == .5
        && Step(FVector::ForwardVector * .5, -.8).IsZero());
    Agent.SpeedMultiplier = 0.f;
    TestTrue(TEXT("Immobilization overrides acceleration"), Step(FVector::ZeroVector, 2000.).IsZero());
    Agent.SpeedMultiplier = 1.25f;
    Agent.Floor.Contact = FVector(5., 10., 30.);
    Agent.Floor.Normal = FVector3f(-.6f, 0.f, .8f);
    TestTrue(TEXT("A cached plane rises in the direction of travel"), FMath::IsNearlyEqual(Agent.Floor.HeightAt(FVector(25., 10., 0.)), 45., .001));
    for (const double Direction : {1., -1.}) {
        auto Velocity = Step(FVector::ZeroVector, Direction * 2000.);
        for (int32 i = 0; i < 80; ++i) Velocity = Step(Velocity, 0.);
        TestTrue(TEXT("Repeated strides retain the modified gait along the surface in both directions"),
            FMath::IsNearlyEqual(Velocity.Size(), 800., .001) && FMath::IsNearlyEqual(Velocity.Z, 480. * Direction, .001));
    }
    return !HasAnyErrors();
}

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
#if UE_WITH_IRIS
    const FName BubbleClass(*AMythicNpcBubble::StaticClass()->GetPathName());
    const auto Compression = GetDefault<UObjectReplicationBridgeConfig>()->GetDeltaCompressionConfigs();
    TestTrue(TEXT("Iris sends deltas for crowded NPC bubbles"), Compression.ContainsByPredicate([BubbleClass](const auto& Entry) {
        return Entry.ClassName == BubbleClass && Entry.bEnableDeltaCompression;
    }));
#endif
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
    View.Frame.ContactRadius = 29;
    View.Frame.ContactHalfHeight = 54;
    View.Frame.AnchorHeight = 114;
    const auto Bounds = View.ContactAt(View.ReceivedAt + View.Interval / 2.);
    TestTrue(TEXT("The visible capsule follows the interpolated instance and its own vertical offset"),
        Bounds.IsValid() && Bounds.Radius == 29.f && Bounds.HalfHeight == 54.f
        && Bounds.Center.Equals(Mid.GetLocation() + FVector::UpVector * 60.));
    float Distance;
    FVector Contact, Normal;
    const FVector Start = Bounds.Center - 100. * FVector::ForwardVector;
    TestTrue(TEXT("An agent intercepts the ray before a resource behind it"),
        FMythicCombatCapsule::IntersectRay(Start, FVector::ForwardVector, 100.f, Bounds, 0.f, Distance, Contact, Normal));
    TestFalse(TEXT("A nearer obstacle wins over the agent"),
        FMythicCombatCapsule::IntersectRay(Start, FVector::ForwardVector, 70.f, Bounds, 0.f, Distance, Contact, Normal));
    TestTrue(TEXT("Late packets never run past the last authority sample"),
        View.Sample(View.ReceivedAt + View.Interval * 2.).Equals(View.Frame.Pose()));
    View.Frame.Instance.EmbodimentGeneration = 12;
    View.Frame.MotionSequence = MAX_uint32 - 1;
    auto Next = View.Frame.Motion;
    Next.Location.X += 88.;
    TestFalse(TEXT("A former incarnation cannot move the current row"), View.ApplyMotion(11, 1, Next, 1.5));
    TestTrue(TEXT("A missed packet and sequence wrap are harmless"), View.ApplyMotion(12, 1, Next, 1.5));
    TestTrue(TEXT("Fast strides finish smoothing within one contact radius of travel"),
        View.Interval <= Settings.ModularPresentation.StridePredictionSeconds * View.Frame.ContactRadius / 88. + UE_SMALL_NUMBER);
    TestFalse(TEXT("Stale motion cannot rewind a current stop"), View.ApplyMotion(12, MAX_uint32, {}, 2.));
    TestFalse(TEXT("A repeated packet cannot restart smoothing"), View.ApplyMotion(12, 1, {}, 2.));
    TestTrue(TEXT("Late data leaves the latest pose intact"), View.Sample(3.).Equals(View.Frame.Pose()) && View.Frame.Motion == Next);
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
    const auto& Obstacles = World->GetSubsystemChecked<UMassNavigationSubsystem>()->GetObstacleGrid();
    const auto CountIndexed = [&]() {
        TArray<FMassNavigationObstacleItem> Found;
        Obstacles.QuerySmall(FBox::BuildAABB(Request.Location, FVector(1.)), Found);
        return Found.FilterByPredicate([&](const auto& Item) { return Patrol.Contains(Item.Entity); }).Num();
    };
    TestEqual(TEXT("Each new body is already hittable before the next navigation pass"), CountIndexed(), Count);
    for (int32 Index = 0; Index < Count; ++Index) {
        const auto Entity = Patrol[Index];
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        TestTrue(TEXT("Movement preserves identity and condition on the same handle"),
            Identity.GetEntityId() == Members[Index].Identity.GetEntityId()
            && Manager.DoesEntityHaveElement<FMythicConditionFragment>(Entity)
            && Manager.DoesEntityHaveElement<FMassSimulationVariableTickFragment>(Entity)
            && Manager.DoesEntityHaveElement<FMassNavigationObstacleGridCellLocationFragment>(Entity)
            && Manager.DoesEntityHaveElement<FMassLowLODTag>(Entity)
            && Manager.DoesEntityHaveElement<FMassInNavigationObstacleGridTag>(Entity)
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
    Manager.SwapTagsForEntity(Patrol[0], FMassLowLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
    const FVector LastStep = Request.Location + FVector::ForwardVector;
    Manager.GetFragmentDataChecked<FTransformFragment>(Patrol[0]).GetMutableTransform().SetLocation(LastStep);
    MythicPedFactory::ReleaseAgents(Manager, Patrol);
    TestEqual(TEXT("Releasing the patrol removes every obstacle"), CountIndexed(), 0);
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
