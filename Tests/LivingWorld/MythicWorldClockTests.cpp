#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Async/Async.h"
#include "GameFramework/WorldSettings.h"
#include "MassEntitySubsystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"

struct FMythicWorldClockFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    UMythicCausalFabric *Fabric = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    UMythicFactionDatabase *Factions = nullptr;
    const UMythicLivingWorldSettings *Settings = nullptr;
    const UMythicClockSettings *Time = GetDefault<UMythicClockSettings>();
    FMythicFactionId Origin;
    FMythicFactionId Target;

    ~FMythicWorldClockFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>();
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Test.TestTrue(TEXT("the shipped world has a running simulation and Clock"),
                           Clock && Living && Living->IsSystemActive() && Living->GetSettings())) {
            return false;
        }
        Settings = Living->GetSettings();
        Fabric = Living->GetCausalFabric();
        Factions = Living->GetFactionDatabase();
        TArray<FMythicFactionId> Negotiators;
        Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
            if (Data.bCanNegotiate) {
                Negotiators.Add(Id);
            }
        });
        if (!Test.TestTrue(TEXT("two shipped factions can negotiate"), Negotiators.Num() >= 2)) {
            return false;
        }
        Origin = Negotiators[0];
        Target = Negotiators[1];
        for (int32 First = 0; First < Negotiators.Num(); ++First) {
            for (int32 Second = First + 1; Second < Negotiators.Num(); ++Second) {
                if (Factions->GetRelationship(Negotiators[First], Negotiators[Second]) != EMythicFactionRelation::Hostile) {
                    Origin = Negotiators[First];
                    Target = Negotiators[Second];
                    return true;
                }
            }
        }
        return true;
    }

    void StopAutomaticTicks() const {
        Living->SimThread->StopThread();
    }

    void PublishFrame() const {
        Fabric->PublishFrame(World, LEVELTICK_All, 0.f);
    }

    void Step() const {
        PublishFrame();
        Async(EAsyncExecution::ThreadPool, [Sim = Living->SimThread.Get()] { Sim->SimTick(); }).Get();
    }

    void WeatherStep(double When) const {
        Clock->Restore(When);
        PublishFrame();
        Async(EAsyncExecution::ThreadPool, [Sim = Living->SimThread.Get(), When] { Sim->SimTick(When); }).Get();
        Living->AdoptWeather();
    }

    FMassEntityHandle SpawnResident(FGameplayTag Role, FMythicFactionId Faction) const {
        FMythicFactionData Data;
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        auto *Registry = Living->GetPersistentNPCRegistry();
        if (!Mass || !Registry || !Factions->GetFaction(Faction, Data)) {
            return {};
        }
        auto &Manager = Mass->GetMutableEntityManager();
        const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicPersonalityFragment::StaticStruct()};
        const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        Identity.Faction = Identity.TrueFaction = Faction;
        Identity.RoleTag = Role;
        if (!FMythicNPCGenerator::CreateGeneratedIdentity(*Registry,
                EMythicEntityIdentityProvenance::SettlementPopulation, Identity, true)) {
            Manager.DestroyEntity(Entity);
            return {};
        }
        Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Entity) =
            FMythicNPCGenerator::GeneratePersonality(Identity.NameSeed, Data.Ideology, Role);
        return Entity;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockDeedReachesIdeologyTest,
    "Mythic.LivingWorld.Clock.DeedReachesIdeology",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockDeedReachesIdeologyTest::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Actions = Server.World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!TestNotNull(TEXT("authority action intake"), Actions)) {
        return false;
    }
    Server.Clock->Restore(Server.Time->DayLengthSeconds);
    FMythicActionEvent Attack;
    Attack.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.OverrideCell = FMythicCellCoord();
    Attack.PerpFactionOverride = Server.Origin;
    Attack.VictimFactionOverride = Server.Target;
    Attack.CategoryFlags = EMythicEventCategory::Combat;
    // A single attack can move the score without crossing an authored diplomatic band.
    for (int32 Index = 0; Index < Server.Settings->DiplomacyEventScanCap; ++Index) {
        Attack.IncidentId = FGuid::NewGuid();
        Actions->SubmitAction(Attack);
    }
    Server.StopAutomaticTicks();
    Server.Step();
    TArray<FMythicWorldEvent> Deeds;
    const double Time = Server.Clock->GetWorldTime();
    Server.Fabric->QueryEventsByTag(Attack.ActionTag, Time, Time, Server.Settings->DiplomacyEventScanCap, Deeds);
    if (!TestTrue(TEXT("the intake stamps the distinct incidents and resolves their moral vector"),
                  Deeds.Num() == Server.Settings->DiplomacyEventScanCap && !Deeds.IsEmpty()
                      && Deeds[0].IncidentId == Attack.IncidentId && Deeds[0].MoralVector.HasDirection())) {
        return false;
    }
    FMythicFactionData Before;
    if (!TestTrue(TEXT("the acting faction is published"), Server.Factions->GetFaction(Server.Origin, Before))) {
        return false;
    }
    const auto PreviousRelation = Server.Factions->GetRelationship(Server.Origin, Server.Target);
    Server.Step();
    FMythicFactionData After;
    if (!TestTrue(TEXT("the next tick publishes the acting faction"), Server.Factions->GetFaction(Server.Origin, After))) {
        return false;
    }
    const float Violence = Deeds[0].MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] * Deeds[0].Significance;
    TestTrue(TEXT("ideology moves toward the authored violence signal"),
             FMath::Abs(After.Ideology.Violence - Violence) < FMath::Abs(Before.Ideology.Violence - Violence));
    const auto CurrentRelation = Server.Factions->GetRelationship(Server.Origin, Server.Target);
    TestTrue(TEXT("the same deeds worsen the relation"),
             Server.Factions->GetRelationStandingBaseline(CurrentRelation)
                 < Server.Factions->GetRelationStandingBaseline(PreviousRelation));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockSimEventReachesBeliefTest,
    "Mythic.LivingWorld.Clock.SimEventReachesBelief",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSimEventReachesBeliefTest::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    Server.StopAutomaticTicks();
    Server.Clock->Restore(Server.Time->DayLengthSeconds);
    Server.PublishFrame();
    auto *Engine = Server.Living->GetSchemeEngine();
    const auto Resident = Server.SpawnResident(TAG_NPC_ROLE_GUARD, Server.Target);
    if (!TestTrue(TEXT("the world has a scheme engine and a Mass guard"), Engine && Resident.IsSet())) {
        return false;
    }
    const auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Resident);
    const auto &Personality = Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Resident);
    FMythicScheme Raid;
    Raid.OriginFaction = Server.Origin;
    Raid.TargetFaction = Server.Target;
    Raid.TargetCell = Identity.Cell;
    Raid.Type = EMythicSchemeType::MilitaryRaid;
    Async(EAsyncExecution::ThreadPool, [&] {
        Server.Fabric->BeginSimulationTick();
        Engine->ExecuteScheme(Raid);
        Server.Fabric->CommitWrites();
    }).Get();
    const uint32 SchemeId = Server.Fabric->GetTotalEventCount();
    const auto Completion = Server.Fabric->GetEvent(SchemeId);
    if (!TestTrue(TEXT("the scheme commits in the Clock's frame"),
                  Completion && Completion->EventTag == TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED
                      && Completion->WorldTime == Server.Clock->GetWorldTime())) {
        return false;
    }
    auto *Brain = NewObject<UMythicCognitiveBrainComponent>(Server.World->GetWorldSettings());
    Brain->RegisterComponent();
    if (!Brain->HasBegunPlay()) {
        Brain->RegisterAllComponentTickFunctions(true);
        Brain->BeginPlay();
    }
    Brain->InitializeBrain(Identity.Faction, Identity.Cell, Personality, Resident, Identity.TrueFaction, Identity.RoleTag);
    FMythicCellRecordRead Read;
    Read.Cell = Identity.Cell;
    const double Now = Server.Clock->GetWorldTime();
    Server.Fabric->ReadCellsSince(MakeArrayView(&Read, 1), Now - Server.Time->BeliefWindowSeconds,
        Now, Server.Settings->MaxFabricQueriesPerThink);
    Brain->UpdateBeliefs(Now, Read);
    TestTrue(TEXT("the guard remembers the scheme by its record id"),
             Brain->GetBeliefs().ContainsByPredicate([SchemeId](const FMythicBelief &Belief) {
                 return Belief.SourceEventId == SchemeId && Belief.EventTag == TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED;
             }));
    Brain->DestroyComponent();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockShopSuccessionWaitsTest,
    "Mythic.LivingWorld.Clock.ShopSuccessionWaits",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockShopSuccessionWaitsTest::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Registry = Server.Living->GetSettlementRegistry();
    auto *Town = Server.World->SpawnActor<AMythicSettlement>();
    if (!TestTrue(TEXT("the settlement owner is available"), Registry && Town)) {
        return false;
    }
    Town->SettlementTag = FGameplayTag::RequestGameplayTag(TEXT("Settlement.IronHill"));
    Town->DispatchBeginPlay();
    TArray<int32> Ids;
    Registry->GetAllSettlementIds(Ids);
    const auto *Id = Ids.FindByPredicate([&](int32 Candidate) { return Registry->GetSettlementActor(Candidate) == Town; });
    if (!TestNotNull(TEXT("the town registered its shops"), Id)) {
        return false;
    }
    const auto Merchant = Server.SpawnResident(TAG_NPC_ROLE_MERCHANT, Server.Origin);
    const auto Successor = Server.SpawnResident(TAG_NPC_ROLE_MERCHANT, Server.Origin);
    if (!TestTrue(TEXT("two merchants enter Mass"), Merchant.IsSet() && Successor.IsSet())) {
        return false;
    }
    const auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto OwnerId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Merchant).EntityId;
    const auto NextId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Successor).EntityId;
    auto &Shops = Registry->GetMutableSettlementData(*Id)->Shops;
    const int32 Shop = Shops.AddDefaulted();
    Shops[Shop].RequiredRole = TAG_NPC_ROLE_MERCHANT;
    TestEqual(TEXT("the first merchant claims the shop"), Registry->ClaimVacantShop(*Id, OwnerId, TAG_NPC_ROLE_MERCHANT), Shop);
    Server.Clock->Restore(Server.Time->DayLengthSeconds);
    const double Death = Server.Clock->GetWorldTime();
    const double Delay = Server.Settings->ShopSuccessionDelaySeconds;
    if (!TestTrue(TEXT("the authority accepts the merchant's death"), Server.Living->GetPersistentNPCRegistry()->RegisterDeath(
            OwnerId, Server.Origin, TAG_NPC_ROLE_MERCHANT, {}, Death, Server.Living))) {
        return false;
    }
    Server.StopAutomaticTicks();
    Server.Clock->Restore(Death + Delay * .5);
    Server.Step();
    TestEqual(TEXT("the vacancy stays reserved during the delay"),
              Registry->ClaimVacantShop(*Id, NextId, TAG_NPC_ROLE_MERCHANT), INDEX_NONE);
    Server.Clock->Restore(Death + Delay);
    Server.Step();
    TestEqual(TEXT("the successor can claim at the deadline"),
              Registry->ClaimVacantShop(*Id, NextId, TAG_NPC_ROLE_MERCHANT), Shop);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockSaveRoundTripTest,
    "Mythic.LivingWorld.Clock.SaveRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSaveRoundTripTest::RunTest(const FString &Parameters) {
    TArray<uint8> Bytes;
    double SavedTime = 0.;
    uint32 EventId = 0;
    {
        FMythicWorldClockFixture Server;
        if (!Server.Open(*this)) {
            return false;
        }
        Server.Clock->Restore(Server.Time->DayLengthSeconds, true);
        FMythicWorldEvent Event;
        Event.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION;
        Event.CategoryFlags = EMythicEventCategory::Diplomacy;
        Event.PrimaryFaction = Server.Origin;
        Server.Living->SubmitWorldEvent(Event);
        Server.StopAutomaticTicks();
        SavedTime = Server.Clock->GetWorldTime();
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("the authority world saves"), Writer.IsError())) {
            return false;
        }
        EventId = Server.Fabric->GetTotalEventCount();
    }
    FMythicWorldClockFixture Restored;
    if (!Restored.Open(*this)) {
        return false;
    }
    FMemoryReader Reader(Bytes);
    Restored.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("a fresh authority world restores"), Reader.IsError())) {
        return false;
    }
    TestEqual(TEXT("the fresh world resumes from the saved epoch"), Restored.Clock->GetWorldTime(), SavedTime);
    TArray<FMythicWorldEvent> Events;
    auto InWindow = [&] {
        const double Now = Restored.Clock->GetWorldTime();
        Restored.Fabric->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION,
                                         Now - Restored.Time->DiplomacyWindowSeconds, Now, MAX_int32, Events);
        return Events.ContainsByPredicate([&](const FMythicWorldEvent &Event) {
            return Event.EventId == EventId && Event.WorldTime == SavedTime;
        });
    };
    TestTrue(TEXT("the restored event is inside the current diplomacy window"), InWindow());
    TestTrue(TEXT("the saved clock stays paused until explicitly resumed"), Restored.Clock->IsPaused());
    Restored.Clock->Restore(SavedTime + Restored.Time->DiplomacyWindowSeconds + Restored.Settings->SimTickIntervalSeconds);
    TestFalse(TEXT("the event expires as the restored clock advances"), InWindow());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWeatherSaveRoundTrip, "Mythic.LivingWorld.Weather.SaveRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherSaveRoundTrip::RunTest(const FString &Parameters) {
    TArray<uint8> Bytes;
    FMythicWeatherProjection Saved;
    FMythicWeatherProjection Expected;
    auto Continue = [&](FMythicWorldClockFixture &Server) {
        const double Step = Server.Settings->SimTickIntervalSeconds;
        const double Pause = Saved.BlendStartedAt + Step;
        Server.WeatherStep(Pause);
        const auto &Front = Server.Living->WeatherProjection;
        TestEqual(TEXT("the pending pause runs once at the next deadline"), Front.PausedAt, Pause);
        Server.WeatherStep(Pause + Server.Time->DayLengthSeconds);
        TestEqual(TEXT("the same blend survives a paused day"), Front.NextSeed, Saved.NextSeed);
        Server.Living->SetWeatherPaused(false);
        Server.WeatherStep(Pause + Server.Time->DayLengthSeconds + Step);
        TestTrue(TEXT("resume shifts the transition by the pause duration"),
                 FMath::IsNearlyEqual(Front.BlendStartedAt, Saved.BlendStartedAt + Server.Time->DayLengthSeconds + Step));
        const double Resume = Pause + Server.Time->DayLengthSeconds + Step;
        for (int32 Index = 1; Index <= Server.Living->WeatherCatalog.Num(); ++Index) {
            Server.WeatherStep(Resume + Server.Time->DayLengthSeconds * Index / Server.Living->WeatherCatalog.Num());
        }
        return Front;
    };
    {
        FMythicWorldClockFixture Server;
        if (!Server.Open(*this)) {
            return false;
        }
        Server.StopAutomaticTicks();
        if (!TestTrue(TEXT("clear and rain are authored"),
                      Server.Living->RequestWeather(Environment_Weather_Clear, true)
                          && Server.Living->RequestWeather(Environment_Weather_Rain, false))) {
            return false;
        }
        Server.Living->SetWindTarget(FLinearColor::Transparent);
        Server.WeatherStep(Server.Settings->SimTickIntervalSeconds);
        Saved = Server.Living->WeatherProjection;
        if (!TestTrue(TEXT("a blend has started without a presenter"), Saved.Next != INDEX_NONE && Saved.Goal != INDEX_NONE)) {
            return false;
        }
        Server.Living->SetWeatherPaused(true);
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("a blend with pending input saves"), Writer.IsError())) {
            return false;
        }
        Expected = Continue(Server);
    }
    FMythicWorldClockFixture Restored;
    if (!Restored.Open(*this)) {
        return false;
    }
    FMemoryReader Reader(Bytes);
    Restored.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("a different authority restores the weather"), Reader.IsError())) {
        return false;
    }
    Restored.StopAutomaticTicks();
    const auto &Loaded = Restored.Living->WeatherProjection;
    TestTrue(TEXT("both assets, goal and seeds survive"), Saved.Current == Loaded.Current && Saved.Next == Loaded.Next
             && Saved.Goal == Loaded.Goal && Saved.CurrentSeed == Loaded.CurrentSeed && Saved.NextSeed == Loaded.NextSeed);
    TestTrue(TEXT("an explicit wind origin survives"), Loaded.Wind.bIsSet && Loaded.Wind.Position == Saved.Wind.Position);
    const auto Actual = Continue(Restored);
    TestTrue(TEXT("subsequent weather matches uninterrupted simulation"),
             Actual.Current == Expected.Current && Actual.CurrentSeed == Expected.CurrentSeed && Actual.Next == Expected.Next
             && Actual.NextSeed == Expected.NextSeed && Actual.BlendStartedAt == Expected.BlendStartedAt);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockDeadlines, "Mythic.LivingWorld.Clock.Deadlines",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockDeadlines::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    Server.StopAutomaticTicks();
    auto &Clock = *Server.Clock;
    auto Advance = [&] { Server.World->Tick(LEVELTICK_All, 0.f); };
    TestTrue(TEXT("the authored rate curve has a unique inverse"), Server.Time->HasValidRateCurve());
    for (const FVector2D &Point : Server.Time->RateCurve) {
        const double Seconds = Point.X * Server.Time->DayLengthSeconds;
        const double Elapsed = Server.Time->ConvertSeconds(Seconds, false);
        TestTrue(TEXT("the world epoch survives inversion at each breakpoint"),
                 FMath::IsNearlyEqual(Server.Time->ConvertSeconds(Elapsed, true), Seconds));
    }
    const double Now = Clock.GetWorldTime();
    int32 Calls = 0;
    Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] {
        ++Calls;
        Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { ++Calls; }));
    }));
    const uint64 Cancelled = Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { AddError(TEXT("A cancelled deadline fired")); }));
    Clock.Cancel(Cancelled);
    Clock.SetPaused(true);
    Advance();
    TestEqual(TEXT("pause holds due work"), Calls, 0);
    Clock.SetPaused(false);
    Advance();
    TestEqual(TEXT("work queued during a callback waits for the next frame"), Calls, 1);
    Advance();
    TestEqual(TEXT("the nested callback runs once"), Calls, 2);
    Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { Clock.SetPaused(true); }));
    Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { ++Calls; }));
    Advance();
    TestEqual(TEXT("a callback pause holds remaining jobs"), Calls, 2);
    Clock.SetPaused(false);
    Advance();
    TestEqual(TEXT("resume releases exactly the held job"), Calls, 3);

    const auto *Row = Server.Time->Cadences.FindByPredicate([&](const FMythicCadence &Entry) {
        return Entry.Id == Server.Time->WeatherCadenceId;
    });
    if (!TestNotNull(TEXT("weather cadence is authored"), Row)) {
        return false;
    }
    TArray<uint64> Handles;
    int32 Jobs = 0;
    for (int32 Index = 0; Index <= Row->HostBudget; ++Index) {
        Handles.Add(Clock.RegisterCadence(Row->Id, Index, FSimpleDelegate::CreateLambda([&, Index] {
            ++Jobs;
            Clock.Cancel(Handles[Index]);
        })));
    }
    Clock.Restore(Clock.GetWorldTime() + Row->IntervalSeconds);
    Advance();
    TestEqual(TEXT("a full frame spends only the host budget"), Jobs, Row->HostBudget);
    Advance();
    TestEqual(TEXT("the next frame serves the remaining job"), Jobs, Handles.Num());
    Clock.Restore(Clock.GetWorldTime() + Row->IntervalSeconds);
    Advance();
    TestEqual(TEXT("a cadence can cancel itself without firing again"), Jobs, Handles.Num());

    int32 AfterRollback = 0;
    const uint64 Repeating = Clock.RegisterCadence(Row->Id, 0, FSimpleDelegate::CreateLambda([&] { ++AfterRollback; }));
    Clock.Restore(Now);
    Clock.Restore(Now + Row->IntervalSeconds);
    Advance();
    Advance();
    TestEqual(TEXT("rollback resumes a cadence within one interval"), AfterRollback, 1);
    Clock.Cancel(Repeating);
    return true;
}

#endif
