#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MassEntitySubsystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

struct FMythicDeathFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    UMythicPersistentNPCRegistry *Registry = nullptr;
    UMythicCausalFabric *Fabric = nullptr;
    UMythicFactionDatabase *Factions = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    const UMythicWorldSimulationSettings *Simulation = GetDefault<UMythicWorldSimulationSettings>();
    FMythicFactionId Faction;

    ~FMythicDeathFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Test.TestTrue(TEXT("the server runs the shipped population simulation"), Living && Living->IsSystemActive() && Clock
            && World->GetSubsystem<UMassEntitySubsystem>() && !Simulation->ArmedRoles.IsEmpty())) {
            return false;
        }
        Registry = Living->GetPersistentNPCRegistry();
        Fabric = Living->GetCausalFabric();
        Factions = Living->GetFactionDatabase();
        Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
            if (!Faction.IsValid() && Data.bHasEconomy && Data.Population > Simulation->Demographics.KillPopulationLoss) {
                Faction = Id;
            }
        });
        Clock->SetPaused(true);
        return Test.TestTrue(TEXT("a populated economy can take losses"), Registry && Faction.IsValid());
    }

    FMythicEntityId Spawn(FGameplayTag Role) const {
        auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct()};
        const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::SetRole(Identity, Role, Faction);
        MythicNpcSpawner::CreateGeneratedIdentity(*Registry, EMythicEntityIdentityProvenance::SettlementPopulation, Identity, true);
        return Identity.GetEntityId();
    }

    bool Kill(const FMythicEntityId &Id, FGameplayTag Role, bool bAffectsFaction = true) const {
        return FMythicDeathRecord(Id, Faction, Role, {}, bAffectsFaction).Publish(*Living);
    }

    bool WhileWriterBusy(TFunctionRef<void()> Submit) const {
        auto *Sim = Living->SimThread.Get();
        Sim->FinishDispatchedWork();
        Living->EnqueuePlayerResourceDelta(Faction, EMythicResourceType::Arms,
            GetDefault<UMythicWorldSimulationSettings>()->Trading.MaxReserveInjectionPerAxisPerTick);
        FEventRef Busy, Done;
        const auto Timeout = FTimespan::FromSeconds(10);
        bool bSubmitted = false;
        const auto Handle = Sim->OnWorldSimCommitted.AddLambda([&](bool bSimulated) {
            if (bSimulated && !bSubmitted) {
                Busy->Trigger();
                bSubmitted = Done->Wait(Timeout);
            }
        });
        Sim->Wake();
        const bool bStarted = Busy->Wait(Timeout);
        if (bStarted) Submit();
        Done->Trigger();
        Sim->FinishDispatchedWork();
        Sim->OnWorldSimCommitted.Remove(Handle);
        return bStarted && bSubmitted;
    }

    void Step() const {
        Fabric->PublishFrame(World, LEVELTICK_All, 0.f);
        Living->SimThread->FinishDispatchedWork();
    }

    FMythicWorldSimThread &Worker() const { return *Living->SimThread; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldSimDispatchTest, "Mythic.LivingWorld.Phase2.WorldSimThread.Dispatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldSimDispatchTest::RunTest(const FString &) {
    FMythicDeathFixture Server;
    if (!Server.Open(*this)) return false;
    auto &Worker = Server.Worker();
    Worker.FinishDispatchedWork();
    const uint64 Before = Worker.GetTickCount();
    const double First = Worker.GetNextTickTime();
    const double Interval = Worker.GetTickIntervalSeconds();
    const bool bQueued = Server.WhileWriterBusy([&] {
        Worker.WakeForRecords();
        Worker.Wake();
        Worker.WakeForRecords();
    });
    if (!TestTrue(TEXT("the next batch arrives before the first commit returns"), bQueued)) return false;
    TestEqual(TEXT("mixed work preserves both Clock steps"), Worker.GetTickCount(), Before + 2);
    TestEqual(TEXT("paused records do not advance the deadline"), Worker.GetNextTickTime(), First + Interval + Interval);
    Worker.Wake();
    Worker.FinishDispatchedWork();
    TestEqual(TEXT("the worker accepts another batch after going idle"), Worker.GetTickCount(), Before + 3);
    const auto *Row = GetDefault<UMythicClockSettings>()->SimulationCadence();
    if (!TestNotNull(TEXT("simulation cadence"), Row)) return false;
    const int32 Batch = Row->BudgetFor(Server.World->GetNetMode());
    int32 Notifications = 0;
    const auto Handle = Worker.OnWorldSimCommitted.AddLambda([&](bool bSimulated) {
        if (bSimulated) ++Notifications;
    });
    TestTrue(TEXT("a full grant is accepted"), Worker.Wake(Batch));
    Worker.Stop();
    TestFalse(TEXT("stop rejects another grant"), Worker.Wake(Batch));
    Worker.StopThread();
    Worker.OnWorldSimCommitted.Remove(Handle);
    TestEqual(TEXT("one full grant schedules one game-thread update"), Notifications, 1);
    TestEqual(TEXT("shutdown completes every accepted step"), Worker.GetTickCount(), Before + 3 + Batch);
    TestEqual(TEXT("shutdown leaves no queued work"), Worker.OutstandingSteps(), uint64{0});
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPermanentDeathHandoff, "Mythic.LivingWorld.Phase5.KillFeedback.ReportNpcDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPermanentDeathHandoff::RunTest(const FString &Parameters) {
    FMythicDeathFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    const auto &Demographics = UMythicWorldSimulationSettings::Get().Demographics;
    const auto Armed = Server.Simulation->ArmedRoles[0];
    const auto Leader = Server.Spawn(Armed);
    const auto Successor = Server.Spawn(MythicTestIdentity::CivilianRole());
    const auto Preview = Server.Spawn(Armed);
    const auto Civilian = Server.Spawn(MythicTestIdentity::CivilianRole());
    if (!TestTrue(TEXT("the registry assigned four Mass identities"),
                  Leader.IsValid() && Successor.IsValid() && Preview.IsValid() && Civilian.IsValid())) {
        return false;
    }
    FMythicFactionData Before;
    uint32 Existing = 0;
    const auto Accepted = Server.WhileWriterBusy([&] {
        TestTrue(TEXT("the economy published arms"), Server.Factions->GetFaction(Server.Faction, Before)
            && Before.Reserves.Arms >= Demographics.KillMilitaryArmsLoss);
        Existing = Server.Fabric->GetTotalEventCount();
        Server.Living->ReportLeaderCandidate(Server.Faction, Leader, 1.f);
        TestFalse(TEXT("invalid territory rejects the whole death"), FMythicDeathRecord(
            Leader, Server.Faction, Armed, {INDEX_NONE, INDEX_NONE}).Publish(*Server.Living));
        TestFalse(TEXT("rejection did not tombstone the leader"), Server.Registry->IsPermaDead(Leader));
        TestTrue(TEXT("the first death is accepted"), Server.Kill(Leader, Armed));
        TestTrue(TEXT("the tombstone is immediate"), Server.Registry->IsPermaDead(Leader));
        TestFalse(TEXT("duplicate reports are rejected before publication"), Server.Kill(Leader, Armed));
        Server.Living->ReportLeaderCandidate(Server.Faction, Successor, .5f);
        Server.Living->ReportLeaderCandidate(Server.Faction, Leader, 1.f);
        TestTrue(TEXT("the civilian death is accepted"), Server.Kill(Civilian, MythicTestIdentity::CivilianRole()));
        TestTrue(TEXT("a preview still retires its identity"), Server.Kill(Preview, Armed, false));
    });
    if (!TestTrue(TEXT("the game thread submits every command while the real worker is still committing"), Accepted)) {
        return false;
    }
    FMythicFactionData After;
    TestTrue(TEXT("the worker has not yet changed population"),
             Server.Factions->GetFaction(Server.Faction, After) && After.Population == Before.Population);
    TestTrue(TEXT("an outstanding nomination protects its identity"),
             Server.Living->TryRetireEntityIdentity(Successor) == EMythicEntityRetirementResult::RetainedByDurableReference);
    Server.Step();
    TestTrue(TEXT("the lower-scoring successor follows the death in submission order"),
             Server.Factions->GetFaction(Server.Faction, After) && After.LeaderEntityId == Successor);
    TestEqual(TEXT("only two gameplay deaths reduce population"), After.Population, FMath::Max(0, Before.Population - 2 * Demographics.KillPopulationLoss));
    TestEqual(TEXT("only the armed gameplay death consumes arms"), After.Reserves.Arms, Before.Reserves.Arms - Demographics.KillMilitaryArmsLoss);
    TestEqual(TEXT("no paused economy tick writes military strength"), After.MilitaryStrength, Before.MilitaryStrength);
    TestEqual(TEXT("one permanent record per accepted identity"), Server.Fabric->GetTotalEventCount(), Existing + 3);
    auto Event = Server.Fabric->GetEvent(Existing + 1);
    TestTrue(TEXT("the canonical death retains the leader as victim and subject"), Event
        && Event->EventTag == TAG_WORLD_EVENT_DEATH_PERMANENT && Event->Subject() == Leader && Event->VictimEntityId == Leader);
    Server.Step();
    FMythicFactionData Unchanged;
    TestTrue(TEXT("an empty paused step cannot apply the same death twice"), Server.Factions->GetFaction(Server.Faction, Unchanged)
        && Unchanged.Population == After.Population && Unchanged.Reserves.Arms == After.Reserves.Arms);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPermanentDeathCheckpoint, "Mythic.LivingWorld.Phase5.KillFeedback.Checkpoint",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPermanentDeathCheckpoint::RunTest(const FString &Parameters) {
    TArray<uint8> Bytes;
    FMythicEntityId Victim;
    FMythicFactionId Faction;
    FMythicFactionData Before;
    uint32 RecordId = 0;
    {
        FMythicDeathFixture Server;
        if (!Server.Open(*this)) {
            return false;
        }
        Victim = Server.Spawn(MythicTestIdentity::CivilianRole());
        Faction = Server.Faction;
        if (!TestTrue(TEXT("the faction and living candidate exist"), Victim.IsValid() && Server.Factions->GetFaction(Faction, Before))) {
            return false;
        }
        for (int32 Index = 0; Index < Server.Simulation->MaxPopulationCommandsPerTick; ++Index) {
            Server.Living->ReportLeaderCandidate(Faction, Victim, 1.f);
        }
        TestTrue(TEXT("the death follows a full budget"), Server.Kill(Victim, MythicTestIdentity::CivilianRole()));
        Server.Step();
        FMythicFactionData Interim;
        TestTrue(TEXT("the paused step carries excess commands"), Server.Factions->GetFaction(Faction, Interim)
            && Interim.LeaderEntityId == Victim && Interim.Population == Before.Population);
        RecordId = Server.Fabric->GetTotalEventCount();
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("the checkpoint drained the pending death"), Writer.IsError())) {
            return false;
        }
    }
    FMythicDeathFixture Loaded;
    if (!Loaded.Open(*this)) {
        return false;
    }
    FMemoryReader Reader(Bytes);
    Loaded.Living->LoadLivingWorld(Reader);
    if (!TestTrue(TEXT("a new server restores and resumes"), !Reader.IsError() && Loaded.Living->IsSystemActive())) {
        return false;
    }
    TestTrue(TEXT("the restored identity is terminal"), Loaded.Registry->IsPermaDead(Victim));
    TestFalse(TEXT("restore cannot accept another death"), Loaded.Kill(Victim, MythicTestIdentity::CivilianRole()));
    Loaded.Step();
    FMythicFactionData After;
    TestTrue(TEXT("the dead leader stays cleared"), Loaded.Factions->GetFaction(Faction, After) && !After.LeaderEntityId.IsValid());
    TestEqual(TEXT("the loss survived the checkpoint once"), After.Population, Before.Population - UMythicWorldSimulationSettings::Get().Demographics.KillPopulationLoss);
    TestEqual(TEXT("no new record was created during restore"), Loaded.Fabric->GetTotalEventCount(), RecordId);
    const auto Death = Loaded.Fabric->GetEvent(RecordId);
    TestTrue(TEXT("the restored death names the same canonical subject"), Death && Death->Subject() == Victim);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPermanentDeathTravel, "Mythic.LivingWorld.Phase5.KillFeedback.Travel",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPermanentDeathTravel::RunTest(const FString &Parameters) {
    FMythicDeathFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    Server.World->BeginPlay();
    if (!TestTrue(TEXT("the play world entered gameplay"), Server.World->HasBegunPlay())) return false;
    const auto Victim = Server.Spawn(MythicTestIdentity::CivilianRole());
    const auto Survivor = Server.Spawn(MythicTestIdentity::CivilianRole());
    FMythicFactionData Before;
    if (!TestTrue(TEXT("the last game frame has an accepted death"), Victim.IsValid() && Survivor.IsValid()
            && Server.Factions->GetFaction(Server.Faction, Before) && Server.Kill(Victim, MythicTestIdentity::CivilianRole()))) {
        return false;
    }
    const auto Last = Server.Fabric->GetTotalEventCount();
    if (!TestTrue(TEXT("travel ends play for the world and its subsystems"),
                  Server.World->EndPlay(EEndPlayReason::LevelTransition))) return false;
    TestFalse(TEXT("the worker stopped before detachment"), Server.Living->IsSystemActive());
    TestFalse(TEXT("the detached world cannot accept further deaths"), Server.Kill(Survivor, MythicTestIdentity::CivilianRole()));
    TestFalse(TEXT("a rejected post-travel death leaves the survivor alive"), Server.Registry->IsPermaDead(Survivor));
    FMythicFactionData After;
    TestTrue(TEXT("the final unpublished death reached the faction"), Server.Factions->GetFaction(Server.Faction, After)
        && After.Population == Before.Population - Server.Simulation->Demographics.KillPopulationLoss);
    const auto Record = Server.Fabric->GetEvent(Last + 1);
    TestTrue(TEXT("the final record names the same victim"), Record && Record->Subject() == Victim);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Server.Living->SaveLivingWorld(Writer);
    TestTrue(TEXT("a detached authority cannot begin another checkpoint"), Writer.IsError() && Bytes.IsEmpty());
    return true;
}

#endif
