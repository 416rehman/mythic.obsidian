#if WITH_DEV_AUTOMATION_TESTS
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Avoidance/MassAvoidanceProcessors.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
#include "MassArchetypeTypes.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassExecutor.h"
#include "MassLODTypes.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationProcessors.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassProcessingContext.h"
#include "MassSimulationLOD.h"
#include "NavigationSystem.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
template <typename T>
void RunStep(FMythicNpcTestWorld& Fixture, float Seconds = 0.f) {
    auto* Step = NewObject<T>(Fixture.World);
    Step->CallInitialize(Fixture.World, Fixture.Manager->AsShared());
    UE::Mass::FProcessingContext Context(Fixture.Manager->AsShared(), Seconds);
    UE::Mass::Executor::Run(*Step, Context);
    Fixture.Manager->FlushCommands();
}

/** NPCs far from every player move only in some updates. Returns how many are affected. */
int32 SetDue(FMassEntityManager& Manager, bool bDue) {
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddChunkRequirement<FMassSimulationVariableTickChunkFragment>(EMassFragmentAccess::ReadWrite);
    FMassExecutionContext Context(Manager, 0.f, false);
    int32 Count = 0;
    Query.ForEachEntityChunk(Context, [bDue, &Count](FMassExecutionContext& Chunk) {
        Chunk.GetMutableChunkFragment<FMassSimulationVariableTickChunkFragment>().Update(bDue, 0.f, 0);
        Count += Chunk.GetNumEntities();
    });
    return Count;
}

bool ExercisePoses(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Manager = *Fixture.Manager;
    auto& Domestic = *Fixture.Living->GetDomesticPopulation();
    const auto& Views = *Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto Walker = Fixture.Place(MythicTestIdentity::GuardRole());
    const UMythicNpcKindDefinition* Kind = nullptr;
    for (const auto& Entry : MythicNpcSpawner::GetKinds().Definitions) {
        if (Entry && Entry->Riding.IsRideable()) Kind = Entry.Get();
    }
    if (!Test.TestTrue(TEXT("An NPC and a kind that carries people"), Views.Find(Walker) && Kind)) return false;
    const auto Mount = Domestic.Find(Domestic.PlaceMount(FGuid::NewGuid(), Kind->Profile.KindTag, FTransform::Identity));
    MythicNpcSpawner::ActivateAgents(Manager, *Fixture.Living, {{Mount, FVector::ZeroVector}});
    const auto Move = [&](const FVector& Location) {
        Manager.GetFragmentDataChecked<FTransformFragment>(Walker).GetMutableTransform().SetLocation(Location);
        RunStep<UMythicNpcGroundProcessor>(Fixture);
    };
    const auto IsShownAt = [&](FMassEntityHandle Entity, const FVector& Location) {
        const auto* View = Views.Find(Entity);
        return View && FVector::Dist2D(View->Frame.Motion.Location, Location) < 1.;
    };

    const FVector First(300., 0., 0.), Second(600., 0., 0.), Third(900., 0., 0.);
    if (!Test.TestTrue(TEXT("Both take turns"), SetDue(Manager, true) >= 2)) return false;
    Move(First);
    Test.TestTrue(TEXT("A step is shown in the update that made it"), IsShownAt(Walker, First));
    SetDue(Manager, false);
    Move(Second);
    Test.TestTrue(TEXT("Between two turns an NPC stays in view where it was"), IsShownAt(Walker, First));
    SetDue(Manager, true);
    Move(Second);
    Test.TestTrue(TEXT("The next turn shows where it is"), IsShownAt(Walker, Second));

    const auto Rider = FMythicParticipant::Find(*Fixture.World, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Walker).GetEntityId());
    if (!Test.TestTrue(TEXT("The NPC mounts"), Rider && Rider->CanRide() && Rider->Ride(Mount, *Kind))) return false;
    SetDue(Manager, true);
    Move(Second);
    Test.TestTrue(TEXT("A mount follows its rider in the same update"), IsShownAt(Mount, Second));
    Test.TestTrue(TEXT("The rider sits in the saddle"), FMath::IsNearlyEqual(Kind->FindSeat().Size2D(),
        FVector::Dist2D(Views.Find(Walker)->Frame.Motion.Location, Views.Find(Mount)->Frame.Motion.Location), 1.));
    SetDue(Manager, false);
    Move(Third);
    return Test.TestTrue(TEXT("A mount never waits for its own turn"), IsShownAt(Mount, Third));
}

/** Routes are only worked out near a player, on a map with navigation. */
bool PrepareRoutes(FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    if (!FNavigationSystem::GetCurrent<UNavigationSystemV1>(Fixture.World)) {
        FNavigationSystem::AddNavigationSystemToWorld(*Fixture.World, FNavigationSystemRunMode::GameMode);
    }
    ++GFrameCounter;
    return FMythicMassViewers::Read(*Fixture.World).NumPlayers() == 1 && FNavigationSystem::GetCurrent<UNavigationSystemV1>(Fixture.World);
}

bool ExerciseFollowing(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Manager = *Fixture.Manager;
    const auto Walker = Fixture.Place(MythicTestIdentity::GuardRole());
    if (!Test.TestTrue(TEXT("An NPC near a player"), Walker.IsSet() && PrepareRoutes(Fixture))) return false;
    const auto Agent = [&]() -> auto& { return Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Walker); };
    const auto Target = [&]() -> auto& { return Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Walker); };
    const auto Segment = [&]() -> auto& { return Manager.GetFragmentDataChecked<FMassNavMeshShortPathFragment>(Walker); };
    const float Gap = 200.f, Speed = 100.f, Seconds = 1.f;
    const auto SetOut = [&](bool bPartial) {
        const auto Points = bPartial ? Segment().MaxPoints : 3;
        Segment().Reset();
        Segment().NumPoints = Points;
        Segment().bPartialResult = bPartial;
        for (int32 Index = 0; Index < Points; ++Index) {
            auto& Point = Segment().Points[Index];
            Point.Position = FVector(Gap * Index, 0., 0.);
            Point.Distance.Set(Gap * Index);
            Point.Tangent.Set(FVector2D(1., 0.));
        }
        Target().CreateNewAction(EMassMovementAction::Move, *Fixture.World);
        Target().DesiredSpeed.Set(Speed);
        Target().bSteeringFallingBehind = false;
        // It has a way to go, and asks for no other one.
        Agent().bTravel = true;
        Agent().bReplan = false;
        Agent().RetryAt = TNumericLimits<double>::Max();
    };
    const auto Walk = [&](const FVector& Body) {
        SetDue(Manager, true);
        Manager.GetFragmentDataChecked<FTransformFragment>(Walker).GetMutableTransform().SetLocation(Body);
        Manager.GetFragmentDataChecked<FMassSimulationVariableTickFragment>(Walker).DeltaTime = Seconds;
        RunStep<UMythicNpcPathProcessor>(Fixture);
    };
    // Distances are stored in whole centimeters.
    const float Close = 1.f;

    SetOut(false);
    Walk(FVector::ZeroVector);
    Test.TestTrue(TEXT("The goal moves on along the route"), Target().Center.Equals(FVector(Speed * Seconds, 0., 0.), Close)
        && Target().Forward.Equals(FVector::ForwardVector, 0.02) && FMath::IsNearlyEqual(Target().DistanceToGoal, 2.f * Gap - Speed * Seconds, Close)
        && FMath::IsNearlyEqual(Target().EntityDistanceToGoal, 2.f * Gap, Close));
    Target().bSteeringFallingBehind = true;
    Walk(FVector(Gap, 0., 0.));
    Test.TestTrue(TEXT("It waits for a body that falls behind"), Target().Center.Equals(FVector(Speed * Seconds, 0., 0.), Close)
        && FMath::IsNearlyEqual(Target().EntityDistanceToGoal, Gap, Close) && !Segment().bDone);
    Target().bSteeringFallingBehind = false;
    for (int32 Index = 0; Index < 4; ++Index) Walk(FVector(Gap, 0., 0.));
    Test.TestTrue(TEXT("At the end it waits until the body is there too"), Target().Center.Equals(FVector(2. * Gap, 0., 0.), Close)
        && Target().DistanceToGoal == 0.f && !Segment().bDone);
    Walk(FVector(2. * Gap, 2. * Segment().EndReachedDistance, 0.));
    Test.TestTrue(TEXT("Passing beside the goal is an arrival"), Segment().bDone);
    Walk(FVector(2. * Gap, 0., 0.));
    Test.TestTrue(TEXT("Then the NPC stands"), Target().GetCurrentAction() == EMassMovementAction::Stand && !Agent().bTravel);

    SetOut(true);
    const int32 Turn = Segment().MaxPoints - Segment().NumPointsBeyondUpdate;
    for (int32 Index = 0; Index <= Turn * FMath::CeilToInt(Gap / (Speed * Seconds)) && !Segment().bDone; ++Index) {
        Walk(FVector(Gap * (Turn - 1), 0., 0.));
        if (!Segment().bDone) Test.TestTrue(TEXT("A long route is followed up to its next part"), Target().Center.X <= Gap * Turn + Close);
    }
    return Test.TestTrue(TEXT("The next part takes over without a stop"), Segment().bDone && Target().GetCurrentAction() == EMassMovementAction::Move);
}

TArray<FVector> ReadForces(const FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Crowd) {
    TArray<FVector> Forces;
    for (const auto Entity : Crowd) Forces.Add(Manager.GetFragmentDataChecked<FMassForceFragment>(Entity).Value);
    return Forces;
}

bool ExerciseAvoidance(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Manager = *Fixture.Manager;
    const FGameplayTag Roles[] = {MythicTestIdentity::GuardRole(), MythicTestIdentity::BanditRole()};
    const int32 Count = 24;
    TArray<FMassEntityHandle> Crowd;
    for (int32 Index = 0; Index < Count; ++Index) {
        const FVector Side = FVector::ForwardVector.RotateAngleAxis(360. * Index / Count, FVector::UpVector);
        const auto Entity = Fixture.Place(Roles[Index % UE_ARRAY_COUNT(Roles)], EMythicEntityIdentityProvenance::Runtime, 200. * Side);
        if (!Test.TestTrue(TEXT("Everybody has a body"), Entity.IsSet())) return false;
        auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
        Target.CreateNewAction(EMassMovementAction::Move, *Fixture.World);
        Target.DesiredSpeed.Set(150.f);
        Target.DistanceToGoal = 1000.f;
        Target.Forward = -Side;
        Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value = -150. * Side;
        // Without a home to roam around, NPCs of every detail steer alike.
        Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).RoamRadius = 0.f;
        Crowd.Add(Entity);
    }
    RunStep<UMassNavigationObstacleGridProcessor>(Fixture);
    SetDue(Manager, true);
    RunStep<UMythicNpcSteeringProcessor>(Fixture);
    const auto Steered = ReadForces(Manager, Crowd);
    for (const auto Entity : Crowd) Manager.SwapTagsForEntity(Entity, FMassLowLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
    RunStep<UMassMovingAvoidanceProcessor>(Fixture);
    const auto Expected = ReadForces(Manager, Crowd);
    SetDue(Manager, true);
    RunStep<UMythicNpcSteeringProcessor>(Fixture);
    const auto Actual = ReadForces(Manager, Crowd);
    Test.TestTrue(TEXT("Only people near a player are pushed aside when they walk into each other"), Steered != Expected);
    return Test.TestTrue(TEXT("Sharing the work between threads changes nobody's way"), Expected == Actual);
}

bool ExerciseStanding(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Manager = *Fixture.Manager;
    const int32 Columns = 4, Steps = 30;
    const float Seconds = 1.f / Steps;
    TArray<FMassEntityHandle> Crowd;
    for (int32 Index = 0; Index < Columns * Columns; ++Index) {
        // In straight rows many neighbours are equally close, and which of them count is chance.
        const FVector Place(50. * (Index % Columns) + 1.3 * Index, 60. * (Index / Columns) + 7. * FMath::Sin(2. * Index), 0.);
        const auto Entity = Fixture.Place(MythicTestIdentity::GuardRole(), EMythicEntityIdentityProvenance::Runtime, Place);
        if (!Test.TestTrue(TEXT("Everybody has a body"), Entity.IsSet())) return false;
        const bool bWalks = Index % Columns == 2;
        auto& Target = Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Entity);
        Target.CreateNewAction(bWalks ? EMassMovementAction::Move : EMassMovementAction::Stand, *Fixture.World);
        Target.Center = Place;
        Target.Forward = FVector::ForwardVector;
        Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).RoamRadius = 100.f;
        Manager.GetFragmentDataChecked<FMassSimulationVariableTickFragment>(Entity).DeltaTime = Seconds;
        Manager.SwapTagsForEntity(Entity, FMassLowLODTag::StaticStruct(), FMassHighLODTag::StaticStruct());
        Crowd.Add(Entity);
    }
    const auto Read = [&] {
        TArray<FMassGhostLocationFragment> Places;
        for (const auto Entity : Crowd) Places.Add(Manager.GetFragmentDataChecked<FMassGhostLocationFragment>(Entity));
        return Places;
    };
    RunStep<UMassNavigationObstacleGridProcessor>(Fixture);
    SetDue(Manager, true);
    RunStep<UMythicNpcSteeringProcessor>(Fixture);
    const auto First = Read();
    double Apart = 0.;
    UMassProcessor* const Stock = NewObject<UMassStandingAvoidanceProcessor>(Fixture.World);
    Stock->CallInitialize(Fixture.World, Manager.AsShared());
    for (int32 Step = 0; Step < Steps; ++Step) {
        // Unreal lets each person see those who have already moved. Moving one at a time gives everybody the same start.
        auto Expected = Read();
        for (int32 Index = 0; Index < Crowd.Num(); ++Index) {
            auto& Place = Manager.GetFragmentDataChecked<FMassGhostLocationFragment>(Crowd[Index]);
            const auto Before = Place;
            const FMassArchetypeEntityCollection Single(Manager.GetArchetypeForEntity(Crowd[Index]),
                MakeArrayView(&Crowd[Index], 1), FMassArchetypeEntityCollection::NoDuplicates);
            UE::Mass::FProcessingContext Context(Manager.AsShared(), Seconds);
            UE::Mass::Executor::RunProcessorsView(MakeArrayView(&Stock, 1), Context, MakeArrayView(&Single, 1));
            Expected[Index] = Place;
            Place = Before;
        }
        SetDue(Manager, true);
        RunStep<UMythicNpcSteeringProcessor>(Fixture);
        const auto Actual = Read();
        for (int32 Index = 0; Index < Crowd.Num(); ++Index) {
            Apart = FMath::Max(Apart, FVector::Distance(Expected[Index].Location, Actual[Index].Location));
        }
    }
    double Moved = 0.;
    const auto Last = Read();
    for (int32 Index = 0; Index < Crowd.Num(); ++Index) {
        Moved = FMath::Max(Moved, FVector::Distance(First[Index].Location, Last[Index].Location));
    }
    Test.TestTrue(TEXT("People who stand too close make room for each other"), Moved > 1.);
    Test.AddInfo(FString::Printf(TEXT("Moved %.2f cm, at most %.6f cm from Unreal's step"), Moved, Apart));
    return Test.TestTrue(TEXT("Every step puts everybody where Unreal does"), Apart < .001);
}

bool ExerciseRoutes(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Manager = *Fixture.Manager;
    const auto& Population = UMythicPopulationSettings::Get();
    const auto& Grid = *Fixture.Living->GetTerritoryGrid();
    const auto Read = [&Manager](FMassEntityHandle Entity) { return Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity); };

    const int32 Starts = Population.Agents.PathsPerFrame;
    TArray<FMassEntityHandle> Crowd;
    for (int32 Index = 0; Index < 3 * Starts; ++Index) Crowd.Add(Fixture.Place(MythicTestIdentity::GuardRole()));
    const auto Wanderer = Fixture.Place(MythicTestIdentity::GuardRole(), EMythicEntityIdentityProvenance::Runtime,
        FVector(3. * Population.MaxPreparationDistance, 0., 0.));
    const auto Slowed = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    if (!Test.TestTrue(TEXT("A crowd around a player"), Read(Slowed) && Read(Rival) && Read(Wanderer) && PrepareRoutes(Fixture))) return false;

    const FVector NextCell(Grid.GetCellSize(), 0., 0.);
    for (const auto Entity : Crowd) {
        Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform().SetLocation(NextCell);
        auto& Agent = *Read(Entity);
        Agent.RoamRadius = 100.f;
        Agent.bReplan = true;
        Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity).Activity = EMythicSchedulePhase::Work;
    }
    Read(Slowed)->RoamRadius = Read(Rival)->RoamRadius = 0.f;
    const auto* Slow = Fixture.FindStatus(EMythicStatusMeter::Slow);
    if (!Test.TestTrue(TEXT("One of them is slowed for a while"), Slow && MythicMassHit::NpcGivesNpcStatus(*Fixture.Living, Rival, Slowed,
            Slow->StatusType, GetDefault<UMythicCombatSettings>()->MinStatusDurationSeconds) && Read(Slowed)->SpeedMultiplier < 1.f)) return false;
    Fixture.World->GetSubsystem<UMythicClockSubsystem>()->Restore(Read(Slowed)->SpeedValidUntil);
    RunStep<UMythicNpcPathProcessor>(Fixture);

    Test.TestNull(TEXT("Whoever is far from every player goes back to sleep"), Read(Wanderer));
    Test.TestTrue(TEXT("A slowdown that ran out ends"), Read(Slowed) && Read(Slowed)->SpeedMultiplier == 1.f);
    const auto Cell = Grid.WorldToCell(NextCell);
    Test.TestTrue(TEXT("Everybody is recorded where they walked"), !Crowd.ContainsByPredicate([&](FMassEntityHandle Entity) {
        return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).Cell != Cell;
    }));
    // This world has no ground to walk on, so an NPC sleeps as soon as its request is taken up.
    Crowd.Sort([](FMassEntityHandle A, FMassEntityHandle B) { return A.AsNumber() < B.AsNumber(); });
    for (int32 Index = 0; Index < Crowd.Num(); ++Index) {
        const auto* Agent = Read(Crowd[Index]);
        if (Index < Starts ? Agent != nullptr : !Agent || !Agent->bQueued) {
            Test.AddError(FString::Printf(TEXT("Requests are taken up in order, but number %d is not where it belongs"), Index));
            return false;
        }
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcPoseTest, "Mythic.LivingWorld.Walking.PosesFollowMovement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcPoseTest::RunTest(const FString&) { return RunNpcTest(*this, ExercisePoses); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcFollowTest, "Mythic.LivingWorld.Walking.FollowsItsRoute",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcFollowTest::RunTest(const FString&) { return RunNpcTest(*this, ExerciseFollowing); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcAvoidTest, "Mythic.LivingWorld.Walking.AvoidsLikeUnreal",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcAvoidTest::RunTest(const FString&) { return RunNpcTest(*this, ExerciseAvoidance); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcStandTest, "Mythic.LivingWorld.Walking.StandsApartLikeUnreal",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcStandTest::RunTest(const FString&) { return RunNpcTest(*this, ExerciseStanding); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcRouteTest, "Mythic.LivingWorld.Walking.RoutesStartInOrder",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcRouteTest::RunTest(const FString&) { return RunNpcTest(*this, ExerciseRoutes); }
#endif
