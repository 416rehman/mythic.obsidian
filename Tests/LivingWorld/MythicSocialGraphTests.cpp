#include "Misc/AutomationTest.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Processors/BeliefPropagationProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Tasks/Task.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Social/SocialGraph.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocialGraphCaptureTest,
    "Mythic.LivingWorld.SocialGraph.CaptureAndRetire",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocialGraphCaptureTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("the authority starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("Mass and the shipped social graph are available"),
                  Mass && Clock && Living && Living->IsSystemActive() && Living->GetSocialGraph()
                      && Living->GetPersistentNPCRegistry())) {
        return false;
    }
    const auto *Settings = GetDefault<UMythicKnowledgeSettings>();
    auto *Registry = Living->GetPersistentNPCRegistry();
    auto *Graph = Living->GetSocialGraph();
    FMythicFactionId Faction;
    Living->GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &) {
        if (!Faction.IsValid()) {
            Faction = Id;
        }
    });
    const int32 Width = Settings->SocialMaxEdgesPerEntity;
    const float Weak = Settings->SocialPruneStrengthThreshold;
    const float Strong = Settings->SacrificeThreshold;
    if (!TestTrue(TEXT("the shipped rules distinguish weak and protective bonds"),
                  Faction.IsValid() && Width > 0 && Weak > 0.f && Strong > Weak)) {
        return false;
    }
    auto &Manager = Mass->GetMutableEntityManager();
    const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct()};
    const auto Archetype = Manager.CreateArchetype(MakeArrayView(Composition));
    TArray<FMassEntityHandle> Group;
    while (Group.Num() < Width + 3) {
        const auto Member = Manager.CreateEntity(Archetype);
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
        MythicTestIdentity::Edit(Identity).Faction = Faction;
        if (!MythicNpcSpawner::CreateGeneratedIdentity(
                *Registry, EMythicEntityIdentityProvenance::DynamicGroup, Identity, true)) {
            AddError(TEXT("group identity allocation failed"));
            return false;
        }
        Group.Add(Member);
    }

    using ERelation = EMythicSocialRelation;
    const auto Leader = Group[0];
    const double Start = Clock->GetWorldTime();
    for (int32 Index = 1; Index <= Width; ++Index) {
        Graph->AddOrStrengthenEdge(Leader, Group[Index], ERelation::Friend, Index == 1 ? Weak : Strong, Start, Faction);
        Graph->AddOrStrengthenEdge(Group[Index], Leader, ERelation::Debt, Strong, Start, Faction);
    }
    Graph->AddOrStrengthenEdge(Group[Width + 1], Leader, ERelation::Debt, Strong, Start, Faction);
    Graph->AddOrStrengthenEdge(Group.Last(), Group[Width + 1], ERelation::Family, Strong, Start, Faction);

    Clock->Restore(Start + Settings->SocialPruneIntervalSeconds, true);
    const double Now = Clock->GetWorldTime();
    FMythicSocialEdge Edge;
    if (!TestTrue(TEXT("the weakest friendship is addressable"), Graph->HasEdge(Leader, Group[1], Now, Edge))) {
        return false;
    }
    const float Decayed = Edge.Strength;
    Graph->AddOrStrengthenEdge(Leader, Group[1], ERelation::Friend, Weak, Now, Faction);
    Graph->HasEdge(Leader, Group[1], Now, Edge);
    TestEqual(TEXT("reinforcement includes elapsed decay"), Edge.Strength, FMath::Min(1.f, Decayed + Weak));

    Graph->AddOrStrengthenEdge(Leader, Group.Last(), ERelation::Family, Strong, Now, Faction);
    TestFalse(TEXT("eviction releases the old target"), Graph->HasEdge(Leader, Group[1], Now, Edge));
    const auto Captured = Graph->CaptureStrengths(Leader, Now);
    UE::Tasks::FTaskEvent Released(UE_SOURCE_LOCATION);
    auto Read = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Captured] {
        return Captured.Has(ERelation::Family) && !Captured.Has(ERelation::Debt)
            ? Captured.Get(ERelation::Family) : 0.f;
    }, UE::Tasks::Prerequisites(Released));

    TArray<FMassEntityHandle> Severed;
    Graph->RemoveAllEdges(Leader, Severed);
    Manager.DestroyEntity(Leader);
    Released.Trigger();
    TestEqual(TEXT("the worker sees the captured family bond after Mass retirement"), Read.GetResult(), Strong);
    TestEqual(TEXT("incoming and reciprocal neighbours are reported once"), Severed.Num(), Group.Num() - 1);
    for (int32 Index = 1; Index < Group.Num(); ++Index) {
        TestTrue(TEXT("every contact was severed"), Severed.Contains(Group[Index]));
    }
    TestTrue(TEXT("only the unrelated row survives compaction"), Graph->GetTotalEdgeCount() == 1
             && Graph->HasEdge(Group.Last(), Group[Width + 1], Now, Edge));

    for (int32 Index = 1; Index <= Width; ++Index) {
        Graph->AddOrStrengthenEdge(Group[Index], Group.Last(), ERelation::Associate, Weak * Weak, Now, Faction);
    }
    const int32 Sources = Graph->GetEntityCount();
    int32 Pruned = 0;
    for (int32 Index = 0; Index < Sources; ++Index) {
        const int32 Removed = Graph->PruneStaleEdges(Now, 1);
        TestTrue(TEXT("one source per budget slice"), Removed <= 1);
        Pruned += Removed;
    }
    TestEqual(TEXT("every weak row is reached despite swap removal"), Pruned, Width);
    Graph->RemoveAllEdges(Group[Width + 1], Severed);
    TestTrue(TEXT("the moved inbound link still identifies the correct source"),
             Severed.Num() == 1 && Severed[0] == Group.Last() && !Graph->GetTotalEdgeCount() && !Graph->GetEntityCount());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocialGraphReportsTest,
    "Mythic.LivingWorld.SocialGraph.BoundedReports",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocialGraphReportsTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("the authority owns the social graph and simulation clock"),
                  Mass && Clock && Living && Living->IsSystemActive() && Living->GetSocialGraph()
                      && Living->GetPersistentNPCRegistry())) {
        return false;
    }
    const auto *Knowledge = GetDefault<UMythicKnowledgeSettings>();
    const int32 Budget = Knowledge->MaxBeliefPropagationsPerTick;
    const double Interval = GetDefault<UMythicClockSettings>()->SimulationInterval();
    auto *Graph = Living->GetSocialGraph();
    auto &Manager = Mass->GetMutableEntityManager();
    const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicSignificanceFragment::StaticStruct(),
        FMythicSocialFragment::StaticStruct(), FMythicPsychodynamicFragment::StaticStruct(), FMythicHydratedTag::StaticStruct(),
        FMythicNPCTag::StaticStruct()};
    const auto Archetype = Manager.CreateArchetype(MakeArrayView(Composition));
    FMythicFactionId Faction;
    Living->GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &) {
        if (!Faction.IsValid()) {
            Faction = Id;
        }
    });
    if (!TestTrue(TEXT("the shipped rules allow contacts, pressure and a bounded batch"),
                  Faction.IsValid() && Budget > 0 && Knowledge->SocialMaxEdgesPerEntity >= 2
                      && Knowledge->BeliefPropagationPressureThreshold > 0 && Interval > 0)) {
        return false;
    }

    TArray<FMassEntityHandle> Witnesses;
    while (Witnesses.Num() < Budget + 3) {
        const auto Member = Manager.CreateEntity(Archetype);
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
        MythicTestIdentity::Edit(Identity).Faction = Faction;
        if (!MythicNpcSpawner::CreateGeneratedIdentity(*Living->GetPersistentNPCRegistry(),
                EMythicEntityIdentityProvenance::DynamicGroup, Identity, true)) {
            AddError(TEXT("group identity allocation failed"));
            return false;
        }
        Witnesses.Add(Member);
    }
    const auto Rival = Witnesses.Pop();
    const auto Listener = Witnesses.Pop();
    auto Evidence = [&](FMassEntityHandle Entity) -> FMythicSignificanceFragment & {
        return Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity);
    };
    auto Alert = [&](FMassEntityHandle Entity) {
        auto &Mind = Manager.GetFragmentDataChecked<FMythicPsychodynamicFragment>(Entity);
        Mind.Pressure[static_cast<int32>(EMythicPressureChannel::Threat)] = Knowledge->BeliefPropagationPressureThreshold;
    };
    const double Start = Clock->GetWorldTime();
    for (const auto Witness : Witnesses) {
        Graph->AddOrStrengthenEdge(Witness, Rival, EMythicSocialRelation::Rival, Knowledge->SacrificeThreshold, Start, Faction);
        Graph->AddOrStrengthenEdge(Witness, Listener, EMythicSocialRelation::Friend, Knowledge->SacrificeThreshold, Start, Faction);
        Evidence(Witness).RecordWitness();
    }
    Graph->AddOrStrengthenEdge(Listener, Witnesses[0], EMythicSocialRelation::Family, Knowledge->SacrificeThreshold, Start, Faction);
    Alert(Listener);
    Evidence(Listener).bDirty = false;

    auto *Processor = NewObject<UMythicBeliefPropagationProcessor>(World);
    Processor->CallInitialize(World, Manager.AsShared());
    auto Run = [&] {
        UE::Mass::FProcessingContext Context(Manager);
        UE::Mass::Executor::Run(*Processor, Context);
    };
    auto Step = [&] {
        Clock->Restore(Clock->GetWorldTime() + Interval);
        Run();
    };
    Step();
    TestFalse(TEXT("calm witnesses keep their reports"), Evidence(Listener).bDirty);
    for (const auto Witness : Witnesses) {
        Alert(Witness);
    }
    Clock->Restore(Clock->GetWorldTime() + Interval, true);
    Run();
    TestFalse(TEXT("the paused clock holds the batch"), Evidence(Listener).bDirty);
    Clock->SetPaused(false);
    Run();
    TestTrue(TEXT("one step delivers exactly the budget to one listener"),
             Evidence(Listener).bDirty && Evidence(Listener).RelevantEventCount == Budget);
    Run();
    TestEqual(TEXT("a second frame at the same clock instant spends no extra budget"), int32(Evidence(Listener).RelevantEventCount), Budget);
    Step();
    TestEqual(TEXT("the remaining source is served next"), int32(Evidence(Listener).RelevantEventCount), Witnesses.Num());
    Step();
    TestEqual(TEXT("the listener never starts a rumour from hearsay"), int32(Evidence(Witnesses[0]).RelevantEventCount), 1);
    TestEqual(TEXT("old reports never repeat"), int32(Evidence(Listener).RelevantEventCount), Witnesses.Num());
    TestEqual(TEXT("rivals receive no reports"), int32(Evidence(Rival).RelevantEventCount), 0);
    Evidence(Listener).RecordWitness();
    Step();
    TestEqual(TEXT("the listener can still share a fresh first-hand report"), int32(Evidence(Witnesses[0]).RelevantEventCount), 2);
    return true;
}

#endif
