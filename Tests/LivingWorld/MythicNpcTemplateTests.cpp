#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassExecutor.h"
#include "MassMovementFragments.h"
#include "MassNavigationSubsystem.h"
#include "MassNavigationFragments.h"
#include "MassProcessingContext.h"
#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/ObjectReplicationBridgeConfig.h"
#endif
#include "MassReplicationTrait.h"
#include "MassSimulationLOD.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcPassingTest, "Mythic.LivingWorld.Mass.Agents.Passing",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcPassingTest::RunTest(const FString&) {
    const FVector Walk(160., 0., 0.);
    const FVector Ahead(130., 0., 25.);
    using MythicNpcSpawner::SeparationOffset;
    const FVector Along(20., 0., 7.);
    TestTrue(TEXT("A small body yields more space and the pair resolves the full overlap"),
        (SeparationOffset(-Along, 75.f, 25.f, false) - SeparationOffset(Along, 75.f, 50.f, true)).Equals(FVector(55., 0., 0.)));
    TestTrue(TEXT("Coincident centers choose opposite directions"),
        FVector::Dist(SeparationOffset({}, 60.f, 30.f, true), SeparationOffset({}, 60.f, 30.f, false)) == 60.);
    TestTrue(TEXT("Clear bodies need no correction"), SeparationOffset(Ahead, 75.f, 25.f, true).IsZero());
    using MythicNpcSpawner::PassingOffset;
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
        return MythicNpcSpawner::IntegrateStride(Gait, Agent, Previous, FVector::ForwardVector * Force, .5f, MAX_flt);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassViewRangeTest, "Mythic.Arch.Population.MassViewRange",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassViewRangeTest::RunTest(const FString&) {
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto Site = Settings.NpcTemplates.FindRef(EMythicNpcTemplate::Site);
    for (const auto& Source : {Settings.Agents.Template, Site}) {
        const auto* Asset = Source.LoadSynchronous();
        const auto* Trait = Asset ? Cast<UMassReplicationTrait>(Asset->FindTrait(UMassReplicationTrait::StaticClass())) : nullptr;
        if (!TestNotNull(TEXT("The template supplies Mass replication"), Trait)) return false;
        TestEqual(*FString::Printf(TEXT("Crowd density cannot shorten %s visibility"), *Asset->GetName()),
            Trait->Params.LODMaxCountPerViewer[EMassLOD::Low], MAX_int32);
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
        View.Interval <= Settings.Presentation.MaxInterpolationSeconds * View.Frame.ContactRadius / 88. + UE_SMALL_NUMBER);
    TestFalse(TEXT("Stale motion cannot rewind a current stop"), View.ApplyMotion(12, MAX_uint32, {}, 2.));
    TestFalse(TEXT("A repeated packet cannot restart smoothing"), View.ApplyMotion(12, 1, {}, 2.));
    TestTrue(TEXT("Late data leaves the latest pose intact"), View.Sample(3.).Equals(View.Frame.Pose()) && View.Frame.Motion == Next);

    auto Snapshot = View.Frame;
    FMythicNpcPoseUpdate Urgent;
    Urgent.Generation = Snapshot.Instance.EmbodimentGeneration;
    Urgent.Motion = Next;
    Urgent.Motion.Location.Y += Snapshot.ContactRadius;
    const auto& Layers = Settings.LayersFor(Snapshot.Rig);
    FMythicMassRowEvent Landing{1, 3.f, Layers.Landing.LengthSeconds, EMythicMassRowEventKind::Landing, 0};
    if (!TestTrue(TEXT("A landing has an authored recovery"), Urgent.Events.Push(Landing, Layers.MaxEventsPerRow))) return false;
    const auto Burst = Snapshot.MotionSequence + 1;
    TestTrue(TEXT("A fast pose carries its reaction"), View.ApplyPose(Burst, Urgent, Landing.ServerTime)
        && View.Frame.Events == Urgent.Events && View.Frame.Motion == Urgent.Motion);
    --Snapshot.Vitality;
    TestFalse(TEXT("A delayed state delta cannot move the body backwards"), View.ApplySnapshot(Snapshot, 3.1));
    TestTrue(TEXT("Health arrives without canceling a newer reaction"), View.Frame.Vitality == Snapshot.Vitality
        && View.Frame.Events == Urgent.Events && View.Frame.Motion == Urgent.Motion);
    Snapshot.MotionSequence = Burst;
    Snapshot.Motion = Urgent.Motion;
    Snapshot.Events = Urgent.Events;
    View.ApplySnapshot(Snapshot, 3.2);
    TestEqual(TEXT("Both deliveries play one landing"), View.Frame.Events.Events.Num(), 1);
    ++Snapshot.MotionSequence;
    Snapshot.Events.Reset();
    View.ApplySnapshot(Snapshot, 3.3);
    TestTrue(TEXT("A newer snapshot retires the event even if the burst repeats"),
        !View.ApplyPose(Burst, Urgent, 3.4) && View.Frame.Events.Events.IsEmpty());
    ++Urgent.Generation;
    TestFalse(TEXT("A future body cannot lend this one its reaction"), View.ApplyPose(Burst + 2, Urgent, 3.5));
    ++Landing.Sequence;
    Landing.ServerTime = 3.6f;
    TestTrue(TEXT("A missing burst recovers through the row"), View.Frame.Events.Events.IsEmpty()
        && Snapshot.Events.Push(Landing, Layers.MaxEventsPerRow));
    ++Snapshot.MotionSequence;
    View.ApplySnapshot(Snapshot, 3.6);
    TestEqual(TEXT("The authoritative reaction arrived"), View.Frame.Events.LatestSequence(), Landing.Sequence);

    FMythicNpcPoseQueue Queue;
    TArray<FMythicNpcPoseUpdate> Packet;
    const FMassNetworkID Walker(1), Jumper(2);
    auto Stride = Snapshot;
    Stride.Events.Reset();
    const double Due = Landing.ServerTime + Params.UpdateInterval[EMassLOD::High];
    Queue.Update(Walker, Stride, Due, false);
    Queue.Update(Jumper, Snapshot, Landing.ServerTime, true);
    Stride.Motion.Location.X += Snapshot.ContactRadius;
    Queue.Update(Walker, Stride, Due + 1., false);
    const int32 Bytes = 2 * sizeof(FMythicNpcPoseUpdate) - sizeof(FMythicNpcFlightPath) + sizeof(FMythicMassRowEvent);
    Queue.TakePacket(Bytes, Packet);
    TestTrue(TEXT("The landing goes in the first packet"), Packet.Num() == 1 && Packet[0].NetId == Jumper
        && Packet[0].Events == Snapshot.Events);
    Queue.Update(Jumper, Snapshot, Due + .5, true);
    Queue.TakePacket(Bytes, Packet);
    TestTrue(TEXT("An updated stride keeps its turn and sends the latest position"), Packet.Num() == 1
        && Packet[0].NetId == Walker && Packet[0].Motion == Stride.Motion);
    Queue.Remove(Jumper);
    Queue.TakePacket(Bytes, Packet);
    TestTrue(TEXT("A departed NPC leaves no pending pose"), Packet.IsEmpty());
    Queue.Update(Walker, Snapshot, Due, true);
    ++Stride.Instance.EmbodimentGeneration;
    Queue.Update(Walker, Stride, Due, false);
    Queue.TakePacket(Bytes, Packet);
    TestTrue(TEXT("Replacing a body discards its reactions"), Packet.Num() == 1 && Packet[0].Events.Events.IsEmpty()
        && Packet[0].Generation == Stride.Instance.EmbodimentGeneration);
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
    FMythicNpcSpawnRequest Request;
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

    using ESpawn = EMythicNpcPurpose;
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
    FMythicNpcSpawn Members[2];
    for (const auto& Case : Cases) {
        Request.Purpose = Case.Purpose;
        Request.Role = Case.Role;
        const bool bFromTown = Case.Purpose == ESpawn::Group || Case.Purpose == ESpawn::Traveler;
        Request.SettlementEconomy.Reset();
        if (bFromTown) Request.SettlementEconomy = EMythicSettlementEconomy::Generic;
        MythicNpcSpawner::FSpawnPlan Roles;
        FMythicNpcSpawn Member;
        const int32 Records = Registry->GetIdentityCount();
        auto Invalid = Request;
        Invalid.SourceFaction = {};
        TestFalse(TEXT("A purpose needs a living source faction"), MythicNpcSpawner::Resolve(*Living, Invalid, Roles));
        Invalid = Request;
        Invalid.Role = FGameplayTag{};
        TestFalse(TEXT("A purpose needs an explicit role"), MythicNpcSpawner::Resolve(*Living, Invalid, Roles));
        Invalid.Role = Catalog.EnemyFaction;
        TestFalse(TEXT("A faction tag cannot stand in for a role"), MythicNpcSpawner::Resolve(*Living, Invalid, Roles));
        Invalid = Request;
        if (bFromTown) Invalid.SettlementEconomy.Reset();
        else Invalid.SettlementEconomy = EMythicSettlementEconomy::Generic;
        TestFalse(TEXT("Reject the wrong settlement context"), MythicNpcSpawner::Resolve(*Living, Invalid, Roles));
        if (!TestTrue(*FString::Printf(TEXT("Resolve %s"), *Case.Role.ToString()), MythicNpcSpawner::Resolve(*Living, Request, Roles))) return false;
        Invalid = Request;
        Invalid.SourceFaction = Other;
        TestFalse(TEXT("A different faction cannot reuse the batch"), MythicNpcSpawner::PrepareSpawn(*Living, Invalid, Roles, Member));
        Invalid.SourceFaction = {};
        TestFalse(TEXT("Dropping the source cannot reuse the batch"), MythicNpcSpawner::PrepareSpawn(*Living, Invalid, Roles, Member));
        TestEqual(TEXT("Rejected requests leave no identities"), Registry->GetIdentityCount(), Records);
        if (!TestTrue(TEXT("Issue the resolved identity"), MythicNpcSpawner::PrepareSpawn(*Living, Request, Roles, Member))) return false;
        const auto* Record = Registry->FindIdentityRecord(Member.Identity.GetEntityId());
        TestTrue(TEXT("Source role and faction survive"), Member.Identity.GetRoleTag() == Case.Role && Member.Identity.GetFaction() == Request.SourceFaction);
        TestTrue(TEXT("Purpose selects the starting phase and registry origin"), Member.Schedule.Phase == Case.Phase
            && Record && Record->Provenance == Case.Origin);
        if (Case.Purpose == ESpawn::Patrol) {
            Members[0] = Member;
            if (!TestTrue(TEXT("Issue a second patrol identity"), MythicNpcSpawner::PrepareSpawn(*Living, Request, Roles, Members[1]))) return false;
        }
    }

    auto& Manager = Mass->GetMutableEntityManager();
    Manager.FlushCommands();
    const auto Empty = MythicNpcSpawner::CreateEntities(Manager, EMythicNpcTemplate::Npc, 0,
        [this](TConstArrayView<FMassEntityHandle>) { AddError(TEXT("An empty batch ran its initializer")); }, EMythicNpcParts::Schedule | EMythicNpcParts::Patrol);
    TestTrue(TEXT("Empty request creates no handles"), Empty.IsEmpty());

    constexpr int32 Count = UE_ARRAY_COUNT(Members);
    const auto PatrolFaction = Members[0].Identity.GetFaction();
    const int32 Before = Census->PatrolAt(Request.Cell, PatrolFaction).Soldiers;
    const int32 OtherBefore = Census->PatrolAt(Request.Cell, Other).Soldiers;
    const int32 Tracked = Census->GetTrackedEntityCount();
    TArray<FMassEntityHandle> Patrol;
    Manager.Defer().PushCommand<FMassDeferredCreateCommand>([&](FMassEntityManager& Entities) {
        Patrol = MythicNpcSpawner::CreateEntities(Entities, EMythicNpcTemplate::Npc, Count,
            [&](TConstArrayView<FMassEntityHandle> Handles) {
                if (!TestEqual(TEXT("Initialize the whole patrol together"), Handles.Num(), Count)) return;
                for (int32 Index = 0; Index < Count; ++Index) {
                    Members[Index].Initialize(Entities, Handles[Index]);
                }
                TestEqual(TEXT("The batch stays private during initialization"), Census->GetTrackedEntityCount(), Tracked);
            }, EMythicNpcParts::Schedule | EMythicNpcParts::Patrol);
    });
    Manager.FlushCommands();
    if (!TestEqual(TEXT("Every member spawned"), Patrol.Num(), Count)
        || !TestTrue(TEXT("Distinct Mass handles"), Patrol[0] != Patrol[1])) return false;
    for (int32 Index = 0; Index < Count; ++Index) {
        TestTrue(TEXT("Patrol member has the soldier tag"), Manager.DoesEntityHaveElement<FMythicSoldierTag>(Patrol[Index]));
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Patrol[Index]);
        TestTrue(TEXT("Returned handles preserve input order"), Identity.GetEntityId() == Members[Index].Identity.GetEntityId());
    }
    TestEqual(TEXT("The patrol fills its own posts"), Census->PatrolAt(Request.Cell, PatrolFaction).Soldiers, Before + Count);
    TestEqual(TEXT("Unrelated troops do not staff another faction"), Census->PatrolAt(Request.Cell, Other).Soldiers, OtherBefore);
    TArray<MythicNpcSpawner::FAgentSite> Sites;
    for (auto Entity : Patrol) Sites.Add({Entity, Request.Location});
    const auto Archetype = Manager.GetArchetypeForEntity(Patrol[0]);
    const auto* AgentAsset = UMythicPopulationSettings::Get().Agents.Template.Get();
    if (!TestTrue(TEXT("Agent composition is loaded with the spawn catalog"), AgentAsset
        && MythicNpcSpawner::SupportsAgents(AgentAsset->GetOrCreateEntityTemplate(*World)))) return false;
    MythicNpcSpawner::ActivateAgents(Manager, *Living, Sites);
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
    constexpr float Step = 1.f / 6.f;
    for (const auto Entity : Patrol) Manager.GetFragmentDataChecked<FMassSimulationVariableTickFragment>(Entity).DeltaTime = Step;
    UMassProcessor* Movement[] = {NewObject<UMythicNpcSteeringProcessor>(World), NewObject<UMythicNpcGroundProcessor>(World)};
    for (auto* Processor : Movement) {
        Processor->CallInitialize(World, Manager.AsShared());
        UE::Mass::FProcessingContext Context(Manager.AsShared(), Step);
        UE::Mass::Executor::Run(*Processor, Context);
    }
    const auto Displacement = [&](FMassEntityHandle Entity) {
        return Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation() - Request.Location;
    };
    TestTrue(TEXT("Even on the slowest moving tier, patrol members admitted together separate on their first step"),
        FVector::DotProduct(Displacement(Patrol[0]), Displacement(Patrol[1])) < 0.);
    Manager.SwapTagsForEntity(Patrol[0], FMassLowLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
    const FVector LastStep = Request.Location + FVector::ForwardVector;
    Manager.GetFragmentDataChecked<FTransformFragment>(Patrol[0]).GetMutableTransform().SetLocation(LastStep);
    MythicNpcSpawner::ReleaseAgents(Manager, Patrol);
    TestEqual(TEXT("Releasing the patrol removes every obstacle"), CountIndexed(), 0);
    const auto& Released = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Patrol[0]);
    TestTrue(TEXT("A returning NPC resumes at the last step"), Released.bHasSpawnOverride && Released.SpawnOverridePos == LastStep);
    for (int32 Index = 0; Index < Count; ++Index) {
        const auto Entity = Patrol[Index];
        TestTrue(TEXT("Demotion removes the current LOD, obstacle and motion while preserving the patrol"),
            Manager.GetArchetypeForEntity(Entity) == Archetype
            && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == Members[Index].Identity.GetEntityId());
    }
    TestEqual(TEXT("Demotion leaves the patrol registered"), Census->PatrolAt(Request.Cell, PatrolFaction).Soldiers, Before + Count);
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!TestNotNull(TEXT("Public presentation is ready"), Views)) return false;
    for (const auto Entity : Patrol) TestNull(TEXT("Demotion withdraws the agent"), Views->Find(Entity));

    // A batch can leave the server with no later replication chunk to clean up its last client rows.
    if (!World->IsNetMode(NM_Standalone)) {
        MythicNpcSpawner::ActivateAgents(Manager, *Living, Sites);
        for (const auto Entity : Patrol) {
            TestTrue(TEXT("The reactivated patrol is published for replication"),
                Views->Find(Entity) && Manager.DoesEntityHaveElement<FMassReplicatedAgentFragment>(Entity));
        }
    }
    Manager.BatchDestroyEntities(Patrol);
    for (const auto Entity : Patrol) TestNull(TEXT("Destruction withdraws each row immediately"), Views->Find(Entity));
    TestEqual(TEXT("Retirement restores the cell count"), Census->PatrolAt(Request.Cell, PatrolFaction).Soldiers, Before);
    TestEqual(TEXT("Retirement removes all patrol handles"), Census->GetTrackedEntityCount(), Tracked);
    return true;
}

namespace {
/** A new group may cost Mass one new order of its steps. Thinking, coming near and dying then cost none. */
bool ExerciseVersions(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Manager = *Fixture.Manager;
    const auto& Rules = UMythicPopulationSettings::Get().Significance;
    auto* Significance = NewObject<UMythicSignificanceProcessor>(Fixture.World);
    Significance->CallInitialize(Fixture.World, Manager.AsShared());
    FMythicNpcSpawnRequest Resident;
    Resident.Role = MythicTestIdentity::GuardRole();
    Resident.Cell = Fixture.Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    FMythicNpcSpawnRequest Wild;
    Wild.Purpose = EMythicNpcPurpose::Ecology;
    Wild.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Wolf"));
    Wild.Cell = Resident.Cell;
    for (const auto& Request : {Resident, Wild}) {
        FMythicNpcSpawn Spawn;
        if (!Test.TestTrue(TEXT("Prepare the NPC"), MythicNpcSpawner::PrepareSpawn(*Fixture.Living, Request, Spawn))) return false;
        const auto Created = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Spawn, 1));
        if (!Test.TestEqual(TEXT("Create the NPC"), Created.Num(), 1)) return false;
        const auto Entity = Created[0];
        Fixture.Entities.Add(Entity);
        const uint32 Known = Manager.GetArchetypeDataVersion();

        MythicNpcSpawner::ActivateAgents(Manager, *Fixture.Living, {{Entity, FVector::ZeroVector}});
        const auto Approach = [&] {
            Manager.SwapTagsForEntity(Entity, FMassLowLODTag::StaticStruct(), FMassMediumLODTag::StaticStruct());
            Manager.SwapTagsForEntity(Entity, FMassMediumLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
        };
        Approach();
        MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));

        auto& State = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
        State.Score = Rules.PromotionThreshold + Rules.SignificanceHysteresisMargin;
        State.bDirty = false;
        for (int32 Pass = 0; Pass < 4 && !Manager.DoesEntityHaveElement<FMythicHydratedTag>(Entity); ++Pass) {
            {
                UE::Mass::FProcessingContext Context(Manager.AsShared(), 0.f);
                UE::Mass::Executor::Run(*Significance, Context);
            }
            Manager.FlushCommands();
            Fixture.AdvanceTo(UMythicClockSubsystem::Now(*Fixture.World) + 1.);
        }
        if (!Test.TestTrue(TEXT("The NPC thinks"), Manager.DoesEntityHaveElement<FMythicHydratedTag>(Entity))) return false;
        MythicNpcSpawner::ActivateAgents(Manager, *Fixture.Living, {{Entity, FVector::ZeroVector}});
        Approach();
        Manager.AddTagToEntity(Entity, FMythicDeadTag::StaticStruct());
        Test.TestEqual(TEXT("Nothing an NPC goes through is new to Mass"), Manager.GetArchetypeDataVersion(), Known);
    }
    return !Test.HasAnyErrors();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcVersionsTest, "Mythic.LivingWorld.Mass.Agents.VersionsKnownAtOnce",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcVersionsTest::RunTest(const FString&) { return RunNpcTest(*this, ExerciseVersions); }

#endif
