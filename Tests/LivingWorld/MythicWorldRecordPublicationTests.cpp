#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "HAL/Event.h"
#include "MassEntitySubsystem.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

#include <atomic>

namespace MythicWorldRecordTests {
// An odd capacity moves both ends of the hot window through every page offset.
constexpr uint32 Capacity = 131;
constexpr uint32 PublicStride = 13;

struct FReadResult {
    uint32 Samples = 0;
    uint32 LastId = 0;
    bool bCoherent = true;
};

FMythicWorldEvent MakeEvent(uint32 Id) {
    FMythicWorldEvent Event;
    Event.EventTag = TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT;
    Event.CategoryFlags = EMythicEventCategory::Diplomacy;
    Event.Cell = FMythicCellCoord(Id % 3, Id % 5);
    Event.PrimaryFaction.Index = static_cast<uint8>(Id % 7);
    Event.PerpNameSeed = Id;
    Event.VictimNameSeed = ~Id;
    Event.MoralVector.AxisValues[Id % MoralAxisCount] = 1.f;
    Event.Significance = static_cast<float>(Id % 256) / 256.f;
    Event.VisibilityGroup = static_cast<uint8>(Id % PublicStride);
    Event.ActionCategory = EMythicActionCategory::Ranged;
    return Event;
}

bool Matches(const FMythicWorldEvent &Event, uint32 Id) {
    return Event.EventId == Id && Event.PerpNameSeed == Id && Event.VictimNameSeed == ~Id
        && Event.Cell == FMythicCellCoord(Id % 3, Id % 5) && Event.PrimaryFaction.Index == Id % 7
        && Event.MoralVector.AxisValues[Id % MoralAxisCount] == 1.f
        && Event.Significance == static_cast<float>(Id % 256) / 256.f
        && Event.VisibilityGroup == static_cast<uint8>(Id % PublicStride) && Event.ActionCategory == EMythicActionCategory::Ranged;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordNoTearTest,
    "Mythic.WorldRecord.NoTear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordNoTearTest::RunTest(const FString &Parameters) {
    using namespace MythicWorldRecordTests;
    TStrongObjectPtr<UMythicCausalFabric> Fabric(NewObject<UMythicCausalFabric>());
    Fabric->Initialize(Capacity);
    for (uint32 Id = 1; Id <= Capacity; ++Id) {
        auto Event = MakeEvent(Id);
        if (!TestEqual(TEXT("each submission receives a unique id"), Fabric->Submit(Event), Id)) {
            return false;
        }
    }
    TestEqual(TEXT("a pending batch is invisible"), Fabric->GetTotalEventCount(), 0u);
    TestFalse(TEXT("an uncommitted id cannot be read"), Fabric->GetEvent(Capacity).IsSet());
    Fabric->CommitWrites();
    const auto Held = Fabric->GetEvent(Capacity);

    std::atomic<bool> Finished{false};
    std::atomic<int32> ReadyCount{0};
    FEventRef Ready(EEventMode::AutoReset);
    std::atomic<int32> ActiveCount{0};
    FEventRef Active(EEventMode::AutoReset);
    const auto Read = [&]() {
        FReadResult Result;
        TArray<FMythicWorldEvent> Rows;
        do {
            const uint32 Newest = Fabric->GetTotalEventCount();
            const auto Current = Fabric->GetEvent(Newest);
            // A lookup may race a whole ring of commits, but an id still in range must be readable.
            Result.bCoherent &= Current ? Matches(*Current, Newest) : Fabric->GetTotalEventCount() - Newest >= Capacity;
            const uint32 Previous = Result.LastId;
            const uint32 Lost = Fabric->ReadSince(Result.LastId, Rows);
            Result.bCoherent &= Result.LastId == Previous + Lost + Rows.Num();
            for (int32 Index = 0; Index < Rows.Num(); ++Index) {
                Result.bCoherent &= Matches(Rows[Index], Previous + Lost + Index + 1);
            }
            if (Previous <= Capacity && Result.LastId > Capacity && ++ActiveCount == 2) {
                Active->Trigger();
            }
            const FMythicCellCoord Cell(Newest % 3, Newest % 5);
            Fabric->QueryEventsByCell(Cell, 0., MAX_dbl, Capacity, Rows);
            uint32 Prior = MAX_uint32;
            Result.bCoherent &= !Rows.IsEmpty();
            for (const auto &Event : Rows) {
                Result.bCoherent &= Event.Cell == Cell && Event.EventId < Prior && Matches(Event, Event.EventId);
                Prior = Event.EventId;
            }
            if (++Result.Samples == 1 && ++ReadyCount == 2) {
                Ready->Trigger();
            }
        } while (!Finished.load());
        return Result;
    };

    auto First = Async(EAsyncExecution::Thread, Read);
    auto Second = Async(EAsyncExecution::Thread, Read);
    const FTimespan WorkerTimeout = FTimespan::FromSeconds(10);
    const bool bStarted = Ready->Wait(WorkerTimeout);
    bool bSequential = true;
    const uint32 Commits = Capacity * Capacity;
    TArray<FMythicWorldEvent> Consumer;
    TArray<FMythicWorldEventSummary> Missed;
    bool bConcurrent = false;
    const double Start = FPlatformTime::Seconds();
    for (uint32 Id = Capacity + 1; Id <= Capacity + Commits; ++Id) {
        auto Event = MakeEvent(Id);
        bSequential &= Fabric->Submit(Event) == Id;
        Fabric->CommitWrites();
        if (Id % Capacity == 0) {
            Fabric->ReadSince(EMythicRecordReader::Chronicle, Consumer, Missed);
        }
        if (Id == Capacity + Commits / 2) {
            bConcurrent = Active->Wait(WorkerTimeout);
        }
    }
    const double Duration = FPlatformTime::Seconds() - Start;
    Finished.store(true);
    const FReadResult A = First.Get();
    const FReadResult B = Second.Get();
    TestTrue(TEXT("both workers read during publication"), bStarted && bConcurrent);
    TestTrue(TEXT("all commits advanced one id"), bSequential);
    TestTrue(TEXT("all worker snapshots were coherent"), A.bCoherent && B.bCoherent);
    TestTrue(TEXT("an owned event survives page reuse"), Held.IsSet() && Matches(*Held, Capacity));
    TArray<FMythicWorldEventSummary> Totals;
    Fabric->GetCompactedSummaries(Totals);
    uint64 Folded = 0;
    for (const auto &Total : Totals) {
        Folded += Total.Count;
    }
    TestEqual(TEXT("every evicted row was compacted once during page reuse"), Folded, static_cast<uint64>(Commits));
    AddInfo(FString::Printf(TEXT("%u submissions and commits in %.3f ms with %u concurrent read passes"),
                            Commits, Duration * 1000., A.Samples + B.Samples));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordCursorSurvivesSaveTest,
    "Mythic.WorldRecord.CursorSurvivesSave",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordCursorSurvivesSaveTest::RunTest(const FString &Parameters) {
    using namespace MythicWorldRecordTests;
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(Capacity);
    const uint32 Newest = Capacity * 3;
    const auto Subject = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    for (uint32 Id = 1; Id <= Newest; ++Id) {
        auto Event = MakeEvent(Id);
        if (!Event.VisibilityGroup) {
            Event.VictimEntityId = Subject;
        }
        Fabric->Submit(Event);
    }
    Fabric->CommitWrites();

    const auto Cursor = EMythicRecordReader::Chronicle;
    TArray<FMythicWorldEventSummary> Missed;
    TArray<FMythicWorldEvent> Rows;
    TestEqual(TEXT("the first read reports the exact gap"), Fabric->ReadSince(Cursor, Rows, Missed, 1), Newest - Capacity);
    TestTrue(TEXT("the oldest retained event comes first"), Rows.Num() == 1 && Matches(Rows[0], Newest - Capacity + 1));

    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        Fabric->Serialize(Writer);
        TestFalse(TEXT("the wrapped record saves"), Writer.IsError());
    }
    auto *Restored = NewObject<UMythicCausalFabric>();
    FMemoryReader Reader(Bytes);
    Restored->Serialize(Reader);
    if (!TestFalse(TEXT("the wrapped record restores"), Reader.IsError())) {
        return false;
    }
    Restored->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT, 0., MAX_dbl, MAX_int32, Rows);
    TestTrue(TEXT("the restored tag index covers the hot window newest first"),
             Rows.Num() == static_cast<int32>(Capacity) && Rows[0].EventId == Newest && Rows.Last().EventId == Newest - Capacity + 1);
    Restored->QueryEventsBySubject(Subject, 0., MAX_dbl, MAX_int32, Rows);
    const uint32 LatestPublic = Newest - Newest % PublicStride;
    const int32 PublicCount = static_cast<int32>(Newest / PublicStride - (Newest - Capacity) / PublicStride);
    TestTrue(TEXT("the restored subject index spans full and partial pages"),
             Rows.Num() == PublicCount
                 && Rows[0].EventId == LatestPublic && Rows[1].EventId == LatestPublic - PublicStride);
    Restored->GetRecentPublicEvents(EMythicEventCategory::Diplomacy, .25f, 2, Rows);
    TestTrue(TEXT("the Chronicle limit counts public matches across pages"),
             Rows.Num() == 2 && Rows[0].EventId == LatestPublic && Rows[1].EventId == LatestPublic - PublicStride);
    Restored->GetRecentPublicEvents(EMythicEventCategory::Diplomacy, 1.f, MAX_int32, Rows);
    TestTrue(TEXT("insignificant events stay out of the Chronicle"), Rows.IsEmpty());

    TestEqual(TEXT("the reader resumes without a second gap"), Restored->ReadSince(Cursor, Rows, Missed), 0u);
    TestEqual(TEXT("all remaining events arrive exactly once"), Rows.Num(), static_cast<int32>(Capacity - 1));
    for (int32 Index = 0; Index < Rows.Num(); ++Index) {
        TestTrue(TEXT("restored fields match the original event"), Matches(Rows[Index], Newest - Capacity + 2 + Index));
    }
    Restored->ReadSince(Cursor, Rows, Missed);
    TestTrue(TEXT("the saved reader is caught up"), Rows.IsEmpty());
    auto Next = MakeEvent(Newest + 1);
    TestEqual(TEXT("the restored writer continues the same sequence"), Restored->Submit(Next), Newest + 1);
    Restored->CommitWrites();
    Restored->ReadSince(Cursor, Rows, Missed);
    TestTrue(TEXT("only the new event follows"), Rows.Num() == 1 && Matches(Rows[0], Newest + 1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordCompactionSummariesTest,
    "Mythic.WorldRecord.CompactionSummaries",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordCompactionSummariesTest::RunTest(const FString &Parameters) {
    auto *Fabric = NewObject<UMythicCausalFabric>();
    Fabric->Initialize(5);
    FMythicWorldEvent Event = MythicWorldRecordTests::MakeEvent(1);
    Event.Significance = .5f;
    Event.Retention = EMythicRecordRetention::Never;
    TestEqual(TEXT("transient records take no id"), Fabric->Submit(Event), 0u);
    const auto First = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    const auto Second = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    TArray<FMythicWorldEvent> Rows;
    TArray<FMythicWorldEventSummary> Summaries;
    for (uint32 Id = 1; Id <= 11; ++Id) {
        Event.PerpEntityId = Id % 2 ? First : Second;
        Event.Retention = Id == 2 ? EMythicRecordRetention::Hot : EMythicRecordRetention::Summary;
        Fabric->Submit(Event);
        if (Id == 1) {
            Fabric->CommitWrites();
            Fabric->ReadSince(EMythicRecordReader::Chronicle, Rows, Summaries);
        }
    }
    Fabric->CommitWrites();
    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes);
        Fabric->Serialize(Writer);
        TestFalse(TEXT("the pending summaries save"), Writer.IsError());
    }
    auto *Restored = NewObject<UMythicCausalFabric>();
    FMemoryReader Reader(Bytes);
    Restored->Serialize(Reader);
    if (!TestFalse(TEXT("the pending summaries restore"), Reader.IsError())) {
        return false;
    }
    auto CheckTotals = [&](uint32 FirstCount) {
        TestEqual(TEXT("one total per subject"), Summaries.Num(), 2);
        for (const auto &Row : Summaries) {
            const uint32 Count = Row.Subject == First ? FirstCount : 2u;
            TestTrue(TEXT("the group retains its subject, cell, faction and tag"),
                     (Row.Subject == First || Row.Subject == Second) && Row.Cell == Event.Cell
                         && Row.Faction == Event.PrimaryFaction && Row.EventTag == Event.EventTag);
            TestEqual(TEXT("only summary rows count"), Row.Count, Count);
            TestEqual(TEXT("significance is conserved"), Row.TotalSignificance, .5 * Count);
        }
    };
    Restored->GetCompactedSummaries(Summaries);
    CheckTotals(3);
    const auto Chronicle = EMythicRecordReader::Chronicle;
    const auto Quests = EMythicRecordReader::EmergentQuests;
    TestEqual(TEXT("the Chronicle excludes its first read"), Restored->ReadSince(Chronicle, Rows, Summaries, 1), 5u);
    CheckTotals(2);
    TestTrue(TEXT("the retained rows start after the summaries"), Rows.Num() == 1 && Rows[0].EventId == 7);
    Restored->ReadSince(Chronicle, Rows, Summaries);
    TestTrue(TEXT("a partial read does not repeat a summary"), Summaries.IsEmpty() && Rows.Num() == 4);
    TestEqual(TEXT("quests retain their independent gap"), Restored->ReadSince(Quests, Rows, Summaries), 6u);
    CheckTotals(3);

    Fabric->Initialize(1);
    Event.EventTag = TAG_WORLD_EVENT_DEATH_PERMANENT;
    Event.CategoryFlags = EMythicEventCategory::Death;
    Event.PerpEntityId = {};
    Event.bRetainSubject = false;
    Event.VisibilityGroup = 0;
    for (const auto &Victim : {First, Second, First, Second}) {
        Event.VictimEntityId = Victim;
        Fabric->Submit(Event);
        Fabric->CommitWrites();
    }
    Fabric->GetCompactedSummaries(Summaries);
    TestTrue(TEXT("ambient deaths share one total without an individual key"),
             Summaries.Num() == 1 && Summaries[0].Count == 3 && !Summaries[0].Subject.IsValid());
    TestTrue(TEXT("the hot death keeps the individual identity"), Fabric->GetEvent(4)->VictimEntityId == Second);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordTerminalRetentionTest,
    "Mythic.WorldRecord.TerminalRetention",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordTerminalRetentionTest::RunTest(const FString &Parameters) {
    using ESource = EMythicEntityIdentityProvenance;
    TStrongObjectPtr<UMythicPersistentNPCRegistry> Registry(NewObject<UMythicPersistentNPCRegistry>());
    TArray<FMythicEntityId> Ambient;
    for (uint32 Index = 0; Index < MythicWorldRecordTests::Capacity; ++Index) {
        Ambient.Add(Registry->AllocateEntityIdentity(Index, ESource::Encounter));
    }
    const FGuid Definition = FGuid::NewGuid();
    const auto Authored = Registry->GetOrCreateAuthoredIdentity(Definition);
    const auto Known = Registry->AllocateEntityIdentity(GetTypeHash(Definition), ESource::Encounter);
    Registry->MarkRetainedByLearnedDossier(Known);
    auto Die = [&](const FMythicEntityId &Id) {
        return Registry->RegisterDeath(Id, {}, MythicTestIdentity::GuardRole(), {}, 0.);
    };
    if (!TestTrue(TEXT("authored and learned identities commit once"), Die(Authored) && Die(Known))) {
        return false;
    }
    TArray<uint8> Bytes;
    auto Save = [&] {
        Bytes.Reset();
        FMemoryWriter Writer(Bytes);
        Registry->Serialize(Writer);
        return !Writer.IsError();
    };
    if (!TestTrue(TEXT("the persistent rows save"), Save())) {
        return false;
    }
    const int32 Before = Bytes.Num();
    for (const auto &Id : Ambient) {
        if (!Die(Id)) {
            AddError(TEXT("an ambient death was rejected"));
            return false;
        }
    }
    if (!TestTrue(TEXT("the terminal identities save"), Save())) {
        return false;
    }
    TestEqual(TEXT("ambient deaths add no bytes to the identity section"), Bytes.Num(), Before);
    TStrongObjectPtr<UMythicPersistentNPCRegistry> Restored(NewObject<UMythicPersistentNPCRegistry>());
    FMemoryReader Reader(Bytes);
    Restored->Serialize(Reader);
    if (!TestFalse(TEXT("the terminal identities restore"), Reader.IsError())) {
        return false;
    }
    const auto &Details = Restored->GetDeathRecords();
    TestTrue(TEXT("only persistent details survive, in original order"),
             Details.Num() == 2 && Details[0].EntityId == Authored && Details[1].EntityId == Known);
    TestTrue(TEXT("the authored definition still resolves the dead person"),
             Restored->GetOrCreateAuthoredIdentity(Definition) == Authored && Restored->IsPermaDead(Authored));
    TestTrue(TEXT("the learned dossier survives death"),
             Restored->IsRetainedByLearnedDossier(Known) && Restored->IsPermaDead(Known));
    for (const auto &Id : Ambient) {
        if (!Restored->IsPermaDead(Id) || Restored->RegisterDeath(Id, {}, MythicTestIdentity::GuardRole(), {}, 0.)
            || Restored->GetOrCreateAuthoredIdentity(Id.GetAuthorityGuid()).IsValid()) {
            AddError(TEXT("a compacted identity was lost, counted twice or reused"));
            return false;
        }
    }
    TestEqual(TEXT("every canonical death counts once"), Restored->GetDeathCount(), Ambient.Num() + Details.Num());
    const auto Replacement = Restored->AllocateEntityIdentity(GetTypeHash(Definition), ESource::Encounter);
    TestTrue(TEXT("a new person with the same name seed has a fresh identity"),
             Replacement.IsValid() && Replacement != Known && !Restored->IsPermaDead(Replacement));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordWitnessParentTest,
    "Mythic.WorldRecord.WitnessParentAfterRestore",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordWitnessParentTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("the authority world starts"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    auto *Record = Living ? Living->GetCausalFabric() : nullptr;
    if (!TestTrue(TEXT("real world, record and law owners"),
                  Actions && Record && Living->IsSystemActive() && Living->GetFactionDatabase())) return false;

    FMythicActionEvent Theft;
    Theft.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    Theft.OverrideCell = FMythicCellCoord();
    Theft.PerpetratorId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    Living->GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &) {
        if (!Theft.VictimFactionOverride.IsValid()) Theft.VictimFactionOverride = Id;
    });
    if (!TestTrue(TEXT("there is a faction to steal from"), Theft.VictimFactionOverride.IsValid())) return false;
    const auto Save = [&] (TArray<uint8> &Bytes) {
        Bytes.Reset();
        FMemoryWriter Writer(Bytes);
        Living->SaveLivingWorld(Writer);
        return !Writer.IsError() && !Bytes.IsEmpty();
    };
    auto &Pending = Actions->GetPendingEvents();
    Actions->SubmitAction(Theft);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("the writer assigns the claim its incident id"), Save(Bytes)
                  && !Pending.IsEmpty() && Pending.Last().Claim.IsBound())) return false;
    const FGuid Incident = Pending.Last().WorldEvent.IncidentId;
    const auto Source = Record->GetRecentEvents(1);
    if (!TestTrue(TEXT("the source is a real retained theft"), !Source.IsEmpty() && Source[0].IncidentId == Incident)) return false;
    const uint32 Root = Source[0].EventId;
    for (int32 Index = 0; Index < UMythicWorldRecordSettings::Get().FabricCapacity; ++Index) {
        FMythicWorldEvent Event;
        Event.EventTag = TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT;
        Event.CategoryFlags = EMythicEventCategory::Diplomacy;
        Event.Cell = Theft.OverrideCell;
        if (!Living->SubmitWorldEvent(Event)) return false;
    }
    if (!TestTrue(TEXT("the claim survives eviction without retaining the hot row"),
                  Save(Bytes) && !Record->GetEvent(Root).IsSet())) return false;
    Pending.Last().bFullyProcessed = true;
    Actions->FlushProcessedEvents();
    TestTrue(TEXT("no-witness review releases the pending claim"), Pending.IsEmpty());
    {
        FMemoryReader Reader(Bytes);
        Living->LoadLivingWorld(Reader);
        if (!TestTrue(TEXT("restore replaces the queue with the saved review"),
                      !Reader.IsError() && Pending.Num() == 1 && Pending[0].WorldEvent.IncidentId == Incident && Pending[0].Claim.IsBound())) return false;
    }
    const auto Guard = MythicTestIdentity::SpawnOfficer(*Living, Theft.VictimFactionOverride);
    if (!TestTrue(TEXT("an officer"), Guard.IsSet())) return false;
    const FMythicEyewitness Officer{World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager()
        .GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId(), Theft.VictimFactionOverride, true};
    World->GetSubsystemChecked<UMythicJusticeSubsystem>()->Report(Pending[0], MakeArrayView(&Officer, 1));
    Pending[0].bFullyProcessed = true;
    Actions->FlushProcessedEvents();
    if (!TestTrue(TEXT("confirmation drained the only pending claim"), Pending.IsEmpty() && Save(Bytes))) return false;
    const auto Confirmation = Record->GetRecentEvents(1);
    TestTrue(TEXT("the ruling names the exact pre-wrap parent in the restored world"),
             !Confirmation.IsEmpty() && Confirmation[0].IncidentId == Incident && Confirmation[0].ParentEventId == Root);
    const int32 Batch = UMythicWorldRecordSettings::Get().PendingActionReserve + 1;
    Actions->SubmitAction(Theft);
    if (!TestEqual(TEXT("one pending theft"), Pending.Num(), 1)) return false;
    const FGuid First = Pending[0].WorldEvent.IncidentId;
    for (int32 Index = 1; Index < Batch; ++Index) Actions->SubmitAction(Theft);
    if (!TestEqual(TEXT("every theft gets a witness review past the initial reserve"), Pending.Num(), Batch)) return false;
    if (!TestTrue(TEXT("the outstanding claims save"), Save(Bytes))) return false;
    FMemoryReader RestoredClaims(Bytes);
    Living->LoadLivingWorld(RestoredClaims);
    TestTrue(TEXT("the oldest claim survives the full batch and reload"), !RestoredClaims.IsError()
        && Pending.Num() == Batch && Pending[0].WorldEvent.IncidentId == First);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordOneIntakeTest,
    "Mythic.WorldRecord.OneIntake",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordOneIntakeTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("the authority world starts"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!TestTrue(TEXT("the world has its record, action and clock owners"),
                  Living && Living->IsSystemActive() && Living->GetCausalFabric()
                      && Living->GetPersistentNPCRegistry() && Actions && Clock)) {
        return false;
    }
    Clock->Restore(Clock->GetWorldTime() + GetDefault<UMythicClockSettings>()->SimulationInterval());
    const double Stamp = Clock->GetWorldTime();
    FMythicActionEvent Action;
    Action.ActionTag = TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE;
    Action.CategoryFlags = EMythicEventCategory::Social;
    auto *Registry = Living->GetPersistentNPCRegistry();
    const uint32 Seed = Registry->AllocateNameSeedSerial();
    Action.SubjectEntityId = Registry->AllocateEntityIdentity(Seed, EMythicEntityIdentityProvenance::Encounter);
    Action.OverrideCell = FMythicCellCoord();
    Actions->SubmitAction(Action);
    const auto &Pending = Actions->GetPendingEvents();
    TestTrue(TEXT("witnesses receive the intake's clock time"),
             !Pending.IsEmpty() && Pending.Last().WorldEvent.WorldTime == Stamp);

    FMythicWorldEvent Outcome;
    Outcome.EventTag = TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT;
    Outcome.CategoryFlags = EMythicEventCategory::Diplomacy;
    Outcome.PerpEntityId = Action.SubjectEntityId;
    TestTrue(TEXT("the outcome refers to a registered subject"), Living->SubmitWorldEvent(Outcome));
    TestFalse(TEXT("an ambient subject leaves no permanent outcome key"), Outcome.bRetainSubject);
    FMythicWorldEvent Invalid = Outcome;
    Invalid.PerpEntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    TestFalse(TEXT("an unknown NPC cannot write a deed"), Living->SubmitWorldEvent(Invalid));
    Invalid = Outcome;
    Invalid.Cell.X = INDEX_NONE;
    TestFalse(TEXT("an invalid site cannot enter the record"), Living->SubmitWorldEvent(Invalid));
    TestEqual(TEXT("the world producer receives the same clock time"), Outcome.WorldTime, Stamp);
    auto RegisterDeath = [&] {
        return FMythicDeathRecord(Action.SubjectEntityId, {}, MythicTestIdentity::GuardRole(), Outcome.Cell).Publish(*Living);
    };
    TestTrue(TEXT("a terminal outcome enters the record once"), RegisterDeath() && !RegisterDeath());

    const auto *Fabric = Living->GetCausalFabric();
    TArray<FMythicWorldEvent> Rows;
    Fabric->QueryEventsBySubject(Action.SubjectEntityId, 0., MAX_dbl, MAX_int32, Rows);
    TestTrue(TEXT("the unfinished game frame is private"), Rows.IsEmpty());

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (!TestFalse(TEXT("the authority flushes the unfinished frame at checkpoint"), Writer.IsError())) {
        return false;
    }
    Fabric->QueryEventsBySubject(Action.SubjectEntityId, Stamp, Stamp, MAX_int32, Rows);
    TestTrue(TEXT("all producers enter one ordered stream with the dead NPC as victim"),
             Rows.Num() == 3 && Rows[0].EventTag == TAG_WORLD_EVENT_DEATH_PERMANENT
                 && !Rows[0].bRetainSubject && Rows[0].VictimEntityId == Action.SubjectEntityId && Rows[0].VictimNameSeed == Seed
                 && !Rows[0].PerpEntityId.IsValid() && Rows[1].EventTag == Outcome.EventTag
                 && !Rows[2].bRetainSubject && Rows[2].EventTag == Action.ActionTag && Rows[2].Cell == Action.OverrideCell
                 && Rows[0].EventId == Rows[1].EventId + 1 && Rows[1].EventId == Rows[2].EventId + 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWorldRecordVisitorQueriesTest,
    "Mythic.WorldRecord.VisitorQueries",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldRecordVisitorQueriesTest::RunTest(const FString &Parameters) {
    using namespace MythicWorldRecordTests;
    TStrongObjectPtr<UMythicCausalFabric> Fabric(NewObject<UMythicCausalFabric>());
    Fabric->Initialize(256);

    const FMythicEntityId PerpId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    const FMythicEntityId VictimId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    const FMythicCellCoord TargetCell(2, 3);
    FMythicFactionId TargetFaction;
    TargetFaction.Index = 4;

    // Seed 200 events across three sealed pages plus an open tail page with staggered simulation times.
    for (uint32 Id = 1; Id <= 200; ++Id) {
        const double Stamp = static_cast<double>(Id) * 2.0;
        Fabric->BeginSimulationTick(Stamp);
        FMythicWorldEvent Event = MakeEvent(Id);
        if (Id % 5 == 0) {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION;
            Event.CategoryFlags = EMythicEventCategory::Diplomacy | EMythicEventCategory::Trade;
        } else if (Id % 3 == 0) {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_FAMINE;
            Event.CategoryFlags = EMythicEventCategory::Trade;
        }
        if (Id % 4 == 0) {
            Event.PerpEntityId = PerpId;
        } else if (Id % 6 == 0) {
            Event.VictimEntityId = VictimId;
        }
        if (Id % 7 == 0) {
            Event.Cell = TargetCell;
        }
        if (Id % 9 == 0) {
            Event.PrimaryFaction = TargetFaction;
        }
        Fabric->Submit(Event);
    }
    Fabric->CommitWrites();

    TArray<FMythicWorldEvent> Queried;
    TArray<uint32> VisitedIds;
    auto CollectIds = [&](const FMythicWorldEvent &Event) {
        VisitedIds.Add(Event.EventId);
        return true;
    };
    auto AssertParity = [&](const TCHAR *Label) {
        TArray<uint32> QueriedIds;
        QueriedIds.Reserve(Queried.Num());
        for (const auto &Row : Queried) QueriedIds.Add(Row.EventId);
        TestTrue(Label, VisitedIds == QueriedIds && !QueriedIds.IsEmpty());
    };

    Fabric->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION, 0., 1000., MAX_int32, Queried);
    VisitedIds.Reset();
    Fabric->VisitEventsByTag(TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION, 0., 1000., MAX_int32, CollectIds);
    AssertParity(TEXT("tag visitor matches query order across pages"));

    Fabric->QueryEventsBySubject(VictimId, 0., 1000., MAX_int32, Queried);
    VisitedIds.Reset();
    Fabric->VisitEventsBySubject(VictimId, 0., 1000., MAX_int32, CollectIds);
    AssertParity(TEXT("victim subject visitor matches query order"));

    Fabric->QueryEventsBySubject(PerpId, 0., 1000., MAX_int32, Queried);
    VisitedIds.Reset();
    Fabric->VisitEventsBySubject(PerpId, 0., 1000., MAX_int32, CollectIds);
    AssertParity(TEXT("perp subject visitor matches query order"));

    Fabric->QueryEventsByCell(TargetCell, 0., 1000., MAX_int32, Queried);
    VisitedIds.Reset();
    Fabric->VisitEventsByCell(TargetCell, 0., 1000., MAX_int32, CollectIds);
    AssertParity(TEXT("cell visitor matches query order"));

    Fabric->QueryEventsByCategory(EMythicEventCategory::Trade, 140., 240., MAX_int32, Queried);
    VisitedIds.Reset();
    Fabric->VisitEventsByCategory(EMythicEventCategory::Trade, 140., 240., MAX_int32, CollectIds);
    AssertParity(TEXT("time-windowed category visitor excludes out-of-window sealed pages"));
    for (const auto &Row : Queried) {
        TestTrue(TEXT("windowed category hit respects bounds"), Row.WorldTime >= 140. && Row.WorldTime <= 240.);
    }

    Fabric->QueryEventsByFaction(TargetFaction, Queried, MAX_int32);
    VisitedIds.Reset();
    Fabric->VisitEventsByFaction(TargetFaction, MAX_int32, CollectIds);
    AssertParity(TEXT("faction visitor matches query order"));

    // Limit and early-stop contract.
    VisitedIds.Reset();
    Fabric->VisitEventsByCategory(EMythicEventCategory::Trade, 0., 1000., 0, CollectIds);
    TestTrue(TEXT("MaxResults == 0 visits nothing"), VisitedIds.IsEmpty());

    VisitedIds.Reset();
    Fabric->VisitEventsByCategory(EMythicEventCategory::Trade, 0., 1000., 3, CollectIds);
    TestEqual(TEXT("MaxResults == 3 stops after 3 hits"), VisitedIds.Num(), 3);

    uint32 StopId = 0;
    int32 EarlyVisits = 0;
    Fabric->VisitEventsByCell(TargetCell, 0., 1000., MAX_int32, [&](const FMythicWorldEvent &Event) {
        ++EarlyVisits;
        if (EarlyVisits == 2) {
            StopId = Event.EventId;
            return false;
        }
        return true;
    });
    Fabric->QueryEventsByCell(TargetCell, 0., 1000., 2, Queried);
    TestTrue(TEXT("returning false stops immediately on the second hit"),
             EarlyVisits == 2 && Queried.Num() >= 2 && StopId == Queried[1].EventId);

    // Concurrent publication with visitor traversal produces zero torn rows.
    TStrongObjectPtr<UMythicCausalFabric> Stream(NewObject<UMythicCausalFabric>());
    Stream->Initialize(Capacity);
    FMythicWorldEvent SeedEvent = MakeEvent(1);
    SeedEvent.WorldTime = 1.0;
    Stream->Submit(SeedEvent);
    Stream->CommitWrites();

    std::atomic<bool> Done{false};
    FEventRef ReaderReady(EEventMode::AutoReset);
    auto Reader = Async(EAsyncExecution::Thread, [&]() {
        bool bOK = true;
        uint32 Passes = 0;
        do {
            uint32 PriorCat = MAX_uint32;
            uint32 Count = 0;
            Stream->VisitEventsByCategory(EMythicEventCategory::Diplomacy, 0., MAX_dbl, 64,
                [&](const FMythicWorldEvent &Event) {
                    bOK &= Event.EventId < PriorCat && Matches(Event, Event.EventId);
                    PriorCat = Event.EventId;
                    ++Count;
                    return Count < 16;
                });
            bOK &= Count > 0;
            const uint32 Newest = Stream->GetTotalEventCount();
            const FMythicCellCoord Cell(Newest % 3, Newest % 5);
            uint32 PriorCell = MAX_uint32;
            Stream->VisitEventsByCell(Cell, 0., MAX_dbl, 32, [&](const FMythicWorldEvent &Event) {
                bOK &= Event.Cell == Cell && Event.EventId < PriorCell && Matches(Event, Event.EventId);
                PriorCell = Event.EventId;
                return true;
            });
            if (++Passes == 1) ReaderReady->Trigger();
        } while (!Done.load());
        return bOK;
    });
    const bool bReaderStarted = ReaderReady->Wait(FTimespan::FromSeconds(5));
    for (uint32 Id = 2; Id <= 1200; ++Id) {
        FMythicWorldEvent Next = MakeEvent(Id);
        Next.WorldTime = static_cast<double>(Id);
        Stream->Submit(Next);
        Stream->CommitWrites();
    }
    Done.store(true);
    TestTrue(TEXT("concurrent visitor traversal never reads torn events"), bReaderStarted && Reader.Get());
    return !HasAnyErrors();
}

#endif
