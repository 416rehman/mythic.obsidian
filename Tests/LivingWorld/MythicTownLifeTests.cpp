#include "Tests/LivingWorld/MythicDeathFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveTypes.h"
#include "Components/SplineComponent.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/Death/MythicGraves.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/MythicTownLife.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Ownership/MythicOwnership.h"

namespace {
using EChange = EMythicTownChange;

/** Two towns of forty homes in the shipped world. Nothing happens in them but what a test turns on. */
struct FTownFixture : FMythicDeathFixture {
    static constexpr int32 HomeCount = 40;

    TGuardValue<FMythicWorldSimDemographicsConfig> RestoreRates{Rates(), Rates()};
    TGuardValue<FMythicTownLifeConfig> RestoreRules{Rules(), Rules()};
    TGuardValue<FMythicTieRules> RestoreTies{Ties(), Ties()};
    FMythicFactionId Rival;
    int32 Home = INDEX_NONE;
    int32 Away = INDEX_NONE;

    static FMythicWorldSimDemographicsConfig& Rates() { return GetMutableDefault<UMythicWorldSimulationSettings>()->Demographics; }
    static FMythicTownLifeConfig& Rules() { return GetMutableDefault<UMythicWorldSimulationSettings>()->TownLife; }
    static FMythicTieRules& Ties() { return GetMutableDefault<UMythicKnowledgeSettings>()->BirthTies; }

    FTownFixture() {
        auto& Quiet = Rates();
        Quiet.BaseBirthRate = Quiet.SettlingRate = Quiet.BaseDeathRate = Quiet.HungerDeathRate = Quiet.MigrationRate = 0.f;
        Rules().RefugeRoom = 1.f;
        Ties().Household = {2, 4, 1.f, .8f, .8f};
    }

    bool OpenTowns(FAutomationTestBase& Test, bool bSameSide = false, TArray<FMythicShopSlot> Shops = {}) {
        if (!Open(Test)) return false;
        Worker().FinishDispatchedWork();
        Factions->ForEachAliveFactionMutable([&](FMythicFactionId Id, FMythicFactionData& Row) {
            if (Id != Faction && Row.bHasEconomy && !Rival.IsValid()) Rival = Id;
        });
        if (!Test.TestTrue(TEXT("The game has two factions with an economy"), Rival.IsValid())) return false;
        for (const auto Id : {Faction, Rival}) {
            auto& Row = *Factions->GetFactionMutable(Id);
            Row.Unsettled = 5000.;
            Row.bHasCivilianPopulation = true;
            Row.Demand.Food = 1.f;
            Row.Reserves.Food = 100.f;
            Row.Conquest = {.1f, .15f, .2f, .25f};
        }
        Factions->CountPeople();
        Factions->CommitWrites();
        Home = AddTown(TEXT("Settlement.IronHill"), 20, Faction, MoveTemp(Shops));
        Away = AddTown(TEXT("Settlement.JoesVillage"), 60, bSameSide ? Faction : Rival);
        return Test.TestTrue(TEXT("Both towns stand"), Home != INDEX_NONE && Away != INDEX_NONE);
    }

    int32 AddTown(const TCHAR* Tag, int32 Column, FMythicFactionId Governor, TArray<FMythicShopSlot> Shops = {}) const {
        const auto& Grid = *Living->GetTerritoryGrid();
        const double Size = Grid.GetCellSize();
        const FVector Corner = Grid.CellToWorld({Column, 20}) - FVector(Size / 2., Size / 2., 0.);
        const FVector Side(8 * Size, 0., 0.);
        const FVector Front(0., 5 * Size, 0.);
        auto* Town = World->SpawnActorDeferred<AMythicSettlement>(AMythicSettlement::StaticClass(), FTransform::Identity);
        if (!Town) return INDEX_NONE;
        Town->GetBoundarySpline()->SetSplinePoints({Corner, Corner + Side, Corner + Side + Front, Corner + Front}, ESplineCoordinateSpace::World);
        for (int32 Point = 0; Point < 4; ++Point) Town->GetBoundarySpline()->SetSplinePointType(Point, ESplinePointType::Linear);
        Town->SettlementTag = FGameplayTag::RequestGameplayTag(Tag);
        FMythicFactionData Row;
        Factions->GetFaction(Governor, Row);
        Town->InitialFactionTag = Row.FactionTag;
        Town->AuthoredShops = MoveTemp(Shops);
        Town->ResidentsPerHectare = static_cast<float>(1e8 / FMath::Square(Size));
        Town->FinishSpawning(FTransform::Identity);
        if (!Town->HasActorBegunPlay()) Town->DispatchBeginPlay();
        TArray<int32> Ids;
        Living->GetSettlementRegistry()->GetAllSettlementIds(Ids);
        const auto* Id = Ids.FindByPredicate([&](int32 Candidate) { return Living->GetSettlementActorSafe(Candidate) == Town; });
        return Id ? *Id : INDEX_NONE;
    }

    /** Lets time pass in the towns and hands what changed to the simulation. */
    void Live(double Days, int32 Budget = MAX_int32) const {
        Clock->Restore(Clock->GetWorldTime() + Days * GetDefault<UMythicClockSettings>()->DayLengthSeconds, true);
        Living->GetTownLife()->Step(Budget, Clock->GetWorldTime());
        Step();
    }

    void Edit(FMythicFactionId Id, TFunctionRef<void(FMythicFactionData&)> Change) const {
        Worker().FinishDispatchedWork();
        Change(*Factions->GetFactionMutable(Id));
        Factions->CommitWrites();
    }

    FMythicFactionData Read(FMythicFactionId Id) const {
        FMythicFactionData Row;
        Factions->GetFaction(Id, Row);
        return Row;
    }

    TArray<FMythicEntityId> People(int32 Town) const {
        TArray<FMythicEntityId> Found;
        const auto& Data = *Living->GetSettlementRegistry()->GetSettlementData(Town);
        for (const auto& Cell : Data.RasterizedCells) Found.Append(Registry->FindResidentsAtHome(Cell));
        return Found;
    }

    uint32 Total(int32 Town, EChange Change) const { return Living->GetTownLife()->Find(Town)->Totals[static_cast<int32>(Change)]; }

    TArray<FMythicEntityId> Dead(FGameplayTag Cause) const {
        TArray<FMythicEntityId> Found;
        for (const auto& Record : Registry->GetDeathRecords()) {
            if (Record.Cause == Cause) Found.Add(Record.EntityId);
        }
        return Found;
    }

    /** The population of every faction is made of its residents and the people outside the towns. */
    void CheckNumbers(FAutomationTestBase& Test, const TCHAR* When) const {
        const UMythicFactionDatabase::FReadScope Published(*Factions);
        int32 Listed = 0;
        for (int32 Index = 0; Index < Published.Rows.Num(); ++Index) {
            const auto& Row = Published.Rows[Index];
            const FMythicFactionId Id{static_cast<uint8>(Index)};
            Listed += Row.Residents;
            Test.TestEqual(FString::Printf(TEXT("%s, the faction counts everybody on the list"), When), Row.Residents, Registry->GetResidentCount(Id));
            Test.TestEqual(FString::Printf(TEXT("%s, its population follows from the list"), When), Row.Population,
                FMath::RoundToInt32(Row.Unsettled + static_cast<double>(Row.Residents) * Rates().PeoplePerResident));
        }
        int32 AtHome = 0;
        for (const int32 Town : {Home, Away}) AtHome += People(Town).Num();
        Test.TestEqual(FString::Printf(TEXT("%s, everybody lives in a town"), When), AtHome, Listed);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTownFamineTest, "Mythic.LivingWorld.TownLife.Famine",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTownFamineTest::RunTest(const FString&) {
    FTownFixture Server;
    Server.Rates().HungerDeathRate = .05f;
    if (!Server.OpenTowns(*this)) return false;
    const int32 Before = Server.Read(Server.Faction).Population;
    Server.Live(0.);
    const auto Residents = Server.People(Server.Home);
    TestEqual(TEXT("Every home has somebody from the countryside"), Residents.Num(), FTownFixture::HomeCount);
    TestEqual(TEXT("Moving into town changes no number"), Server.Read(Server.Faction).Population, Before);

    Server.Live(4.);
    TestEqual(TEXT("Nobody starves while there is food"), Server.People(Server.Home).Num(), FTownFixture::HomeCount);
    Server.Edit(Server.Faction, [](auto& Row) { Row.Reserves.Food = 0.f; });
    // Those who die leave the graph of the living.
    TMultiMap<FMythicEntityId, FMythicEntityId> Families;
    for (const auto& Id : Residents) {
        for (const auto& Tie : Server.Living->GetSocialGraph()->Outgoing(Id)) {
            if (Tie.Relation == EMythicSocialRelation::Family) Families.Add(Id, Tie.Target);
        }
    }
    Server.Live(4.);
    const auto Starved = Server.Dead(TAG_LIVINGWORLD_CAUSE_HUNGER);
    TestEqual(TEXT("A fifth of the town starves in four days at five percent a day"), Starved.Num(), FTownFixture::HomeCount / 5);
    TestEqual(TEXT("The other faction still eats"), Server.People(Server.Away).Num(), FTownFixture::HomeCount);
    TestEqual(TEXT("The population falls by the share that each of them stands for"), Server.Read(Server.Faction).Population,
        Before - Starved.Num() * Server.Rates().PeoplePerResident);
    TestEqual(TEXT("The town counts its dead"), static_cast<int32>(Server.Total(Server.Home, EChange::Died)), Starved.Num());
    Server.CheckNumbers(*this, TEXT("After a famine"));

    const double Now = Server.Clock->GetWorldTime();
    int32 Mourners = 0;
    for (const auto& Id : Starved) {
        TestTrue(TEXT("They stay dead"), Server.Registry->IsPermaDead(Id));
        TestTrue(TEXT("Their family gave them a grave"), Server.Living->GetGraves()->Find(Id) != nullptr);
        for (auto Relative = Families.CreateConstKeyIterator(Id); Relative; ++Relative) {
            if (Server.Registry->IsPermaDead(Relative.Value())) continue;
            ++Mourners;
            TestTrue(TEXT("Those at home grieve"),
                Server.Living->GetMinds()->ReadFeelings(Relative.Value(), Now)[EMythicPressureChannel::Grief] > 0.f);
        }
    }
    TestTrue(TEXT("Somebody is left to mourn"), Mourners > 0);
    const auto* First = Server.Registry->GetDeathRecords().FindByPredicate([&](const auto& Record) { return Record.EntityId == Starved[0]; });
    TestTrue(TEXT("Nobody was near enough to see it"), First && First->bUnseen);
    TestTrue(TEXT("The inspector names the cause"), Server.Living->GetTownLife()->Describe(Server.Home).Last().Contains(TEXT("died (hunger)")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTownConquestTest, "Mythic.LivingWorld.TownLife.Conquest",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTownConquestTest::RunTest(const FString&) {
    TArray<uint8> Bytes;
    TArray<FMythicEntityId> Before;
    {
        FTownFixture Server;
        if (!Server.OpenTowns(*this, true)) return false;
        Server.Live(0.);
        Before = Server.People(Server.Home);
        const int32 Share = GetDefault<UMythicWorldSimulationSettings>()->Demographics.PeoplePerResident;
        // The conquered land brings its own people along, so it is empty here.
        Server.Edit(Server.Faction, [](auto& Row) { Row.Unsettled = 0.; });
        Server.Edit(Server.Rival, [Share](auto& Row) { Row.Unsettled = 6. * Share; });
        const auto FindRuler = [&Server] {
            const FMythicOwnership Shared{EMythicPropertyOf::Town, {}};
            const auto Center = Server.Living->GetSettlementRegistry()->GetSettlementData(Server.Home)->CenterCell;
            return MythicProperty::FindOwner(*Server.Living, Shared, Server.Living->GetTerritoryGrid()->CellToWorld(Center)).Faction;
        };
        TestTrue(TEXT("What stands in a town belongs to its rulers"), FindRuler() == Server.Faction);
        Server.Conquer(Server.Home, Server.Rival);
        TestTrue(TEXT("A conquest hands it over"), FindRuler() == Server.Rival);
        TestTrue(TEXT("The new rulers have hardly more people outside than their garrison needs"), Server.Read(Server.Rival).Unsettled < 12. * Share);
        Server.Live(0., 5);
        TestTrue(TEXT("Some still wait to learn their fate"), !Server.Living->GetTownLife()->Find(Server.Home)->Fates.IsEmpty());
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("A town saves in the middle of a conquest"), Writer.IsError())) return false;
    }
    FTownFixture Server;
    if (!Server.OpenTowns(*this, true)) return false;
    FMemoryReader Reader(Bytes);
    Server.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("It loads"), Reader.IsError())) return false;
    Server.Live(0.);
    // The garrison waits until the simulation has counted those who changed sides.
    Server.Live(0.);

    int32 Killed = 0;
    int32 Resisting = 0;
    int32 Fled = 0;
    int32 Changed = 0;
    TArray<int32> Ids;
    const auto& Towns = *Server.Living->GetSettlementRegistry();
    for (const auto& Id : Before) {
        const auto* Person = Server.Registry->FindResident(Id);
        if (!TestNotNull(TEXT("Nobody is forgotten"), Person)) return false;
        const bool bAtHome = Towns.SettlementAt(Person->HomeCell) == Server.Home;
        if (Server.Registry->IsPermaDead(Id)) ++Killed;
        else if (!bAtHome && Person->Faction == Server.Faction) ++Fled;
        else if (bAtHome && Person->Faction == Server.Faction) ++Resisting;
        else if (bAtHome && Person->Faction == Server.Rival) ++Changed;
    }
    TestEqual(TEXT("The new rulers kill a tenth"), Killed, 4);
    TestEqual(TEXT("A fifth resists"), Resisting, 8);
    TestTrue(TEXT("A quarter flees, and families stay together"), Fled >= 10 && Fled <= 10 + Server.Ties().Household.Most);
    TestEqual(TEXT("Everybody else changes sides"), Killed + Resisting + Fled + Changed, FTownFixture::HomeCount);
    TestEqual(TEXT("They died in the conquest"), Server.Dead(TAG_LIVINGWORLD_CAUSE_CONQUEST).Num(), Killed);

    int32 Garrison = 0;
    for (const auto& Id : Server.People(Server.Home)) {
        if (Before.Contains(Id)) continue;
        const auto& Person = *Server.Registry->FindResident(Id);
        const auto* Role = Server.Living->GetRoleCatalog().Find(Person.RoleTag);
        TestTrue(TEXT("The garrison can fight for the new rulers"), Role && Role->CanFight() && Person.Faction == Server.Rival);
        ++Garrison;
    }
    TestEqual(TEXT("The garrison fills the authored share of the homes"), Garrison, 6);
    Server.CheckNumbers(*this, TEXT("After a conquest"));

    // The refugees start where they lived and walk to the new home.
    const auto* Refugee = Before.FindByPredicate([&](const auto& Id) {
        return !Server.Registry->IsPermaDead(Id) && Towns.SettlementAt(Server.Registry->FindResident(Id)->HomeCell) == Server.Away;
    });
    if (!TestNotNull(TEXT("Somebody fled"), Refugee)) return false;
    const auto& Person = *Server.Registry->FindResident(*Refugee);
    auto Place = Person.LastCell;
    TestTrue(TEXT("Nobody jumps to another town"), Towns.SettlementAt(Place) == Server.Home);
    int32 Steps = 0;
    while (Towns.SettlementAt(Place) != Server.Away && Steps < 200) {
        FMythicCellCoord Next;
        if (!TestTrue(TEXT("They know the way at any hour"), Server.Living->FindResidentScheduleStep(Place, Person, false, false, Next))) break;
        if (!TestTrue(TEXT("Each step is one cell"), FMath::Max(FMath::Abs(Next.X - Place.X), FMath::Abs(Next.Y - Place.Y)) == 1)) break;
        Place = Next;
        ++Steps;
    }
    TestTrue(TEXT("They arrive"), Towns.SettlementAt(Place) == Server.Away);

    Server.Conquer(Server.Away, Server.Rival);
    Server.Edit(Server.Rival, [](auto& Row) { Row.Unsettled = 5000.; });
    const int32 Known = Server.Factions->GetRegisteredCount();
    Server.Worker().Wake(4);
    Server.Worker().FinishDispatchedWork();
    TestEqual(TEXT("A town far from the others does not split off by itself"), Server.Factions->GetRegisteredCount(), Known);
    TestTrue(TEXT("Its rulers keep it"), Towns.GetSettlementData(Server.Away)->GoverningFaction == Server.Rival);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTownYearTest, "Mythic.LivingWorld.TownLife.LongYear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTownYearTest::RunTest(const FString&) {
    TArray<uint8> Bytes;
    TArray<FString> Told;
    int32 Residents = 0;
    {
        FTownFixture Server;
        auto& Rates = Server.Rates();
        Rates.BaseBirthRate = .2f;
        Rates.BaseDeathRate = .02f;
        Rates.SettlingRate = .1f;
        Rates.HungerDeathRate = .05f;
        Rates.MigrationRate = .1f;
        if (!Server.OpenTowns(*this)) return false;
        const int32 Days = 28;
        for (int32 Day = 0; Day < Days; ++Day) {
            const bool bHungry = Day / 4 == 3;
            for (const auto Id : {Server.Faction, Server.Rival}) {
                Server.Edit(Id, [bHungry](auto& Row) { Row.Reserves.Food = bHungry ? 0.f : 100.f; });
            }
            if (Day == Days / 2) Server.Conquer(Server.Away, Server.Faction);
            Server.Live(1., 16);
            Server.Worker().Wake(4);
            Server.Worker().FinishDispatchedWork();
        }
        Server.Step();
        Server.CheckNumbers(*this, TEXT("After a year"));
        uint32 Born = 0;
        uint32 Died = 0;
        for (const int32 Town : {Server.Home, Server.Away}) {
            Born += Server.Total(Town, EChange::Born);
            Died += Server.Total(Town, EChange::Died);
        }
        TestTrue(TEXT("Children grew up"), Born > 0);
        TestTrue(TEXT("People died"), Died > 0 && !Server.Dead(TAG_LIVINGWORLD_CAUSE_OLD_AGE).IsEmpty());
        TestEqual(TEXT("Every death in a town has a record"), Server.Registry->GetDeathRecords().Num(), static_cast<int32>(Died));
        Told = Server.Living->GetTownLife()->Describe(Server.Home);
        Residents = Server.People(Server.Home).Num();
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("The year saves"), Writer.IsError())) return false;
    }
    FTownFixture Server;
    if (!Server.OpenTowns(*this)) return false;
    FMemoryReader Reader(Bytes);
    Server.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("It loads"), Reader.IsError())) return false;
    TestEqual(TEXT("The same people live there"), Server.People(Server.Home).Num(), Residents);
    TestTrue(TEXT("The town tells the same story"), Server.Living->GetTownLife()->Describe(Server.Home) == Told);
    Server.CheckNumbers(*this, TEXT("After a restart"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTownMigrationTest, "Mythic.LivingWorld.TownLife.Migration",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTownMigrationTest::RunTest(const FString&) {
    FTownFixture Server;
    Server.Rates().MigrationRate = .1f;
    if (!Server.OpenTowns(*this)) return false;
    Server.Live(0.);
    Server.Edit(Server.Faction, [&](auto& Row) {
        Row.Reserves.Food = 0.f;
        Server.Factions->SetRelationship(Server.Faction, Server.Rival, EMythicFactionRelation::Hostile);
    });
    Server.Live(1.);
    TestEqual(TEXT("Nobody seeks shelter with an enemy"), Server.People(Server.Home).Num(), FTownFixture::HomeCount);
    Server.Edit(Server.Faction, [&](auto&) {
        Server.Factions->SetRelationship(Server.Faction, Server.Rival, EMythicFactionRelation::Friendly);
    });
    const auto Before = Server.People(Server.Home);
    Server.Live(1.);
    const auto After = Server.People(Server.Away);
    const int32 Moved = FTownFixture::HomeCount - Server.People(Server.Home).Num();
    TestTrue(TEXT("A tenth of the town leaves with their families"), Moved >= 4 && Moved <= 4 + Server.Ties().Household.Most
        && After.Num() == FTownFixture::HomeCount + Moved);
    TestEqual(TEXT("Both towns wrote it down"), Server.Total(Server.Home, EChange::MovedAway), Server.Total(Server.Away, EChange::MovedIn));
    for (const auto& Id : After) {
        if (!Before.Contains(Id)) continue;
        TestTrue(TEXT("They belong to those who took them in"), Server.Registry->FindResident(Id)->Faction == Server.Rival);
        for (const auto& Tie : Server.Living->GetSocialGraph()->Outgoing(Id)) {
            if (Tie.Relation == EMythicSocialRelation::Family) TestTrue(TEXT("The household moved together"), After.Contains(Tie.Target));
        }
    }
    Server.CheckNumbers(*this, TEXT("After moving"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTownRaidTest, "Mythic.LivingWorld.TownLife.RaidsAndShops",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTownRaidTest::RunTest(const FString&) {
    FTownFixture Server;
    FMythicShopSlot Stall;
    Stall.RequiredRole = FGameplayTag::RequestGameplayTag(TEXT("NPC.Role"));
    if (!Server.OpenTowns(*this, false, {Stall})) return false;
    Server.Live(0.);
    const auto Keeper = [&] { return Server.Living->GetSettlementRegistry()->GetSettlementData(Server.Home)->Shops[0].OwnerEntityId; };
    const auto First = Keeper();
    TestTrue(TEXT("Somebody of the town keeps the shop"), Server.People(Server.Home).Contains(First));

    const auto Leader = *Server.People(Server.Home).FindByPredicate([&](const auto& Id) { return Id != First; });
    Server.Edit(Server.Faction, [&](auto& Row) {
        Row.RaidToll = 3;
        Row.Raider = Server.Rival;
        Row.LeaderEntityId = Row.Marked = Leader;
    });
    Server.Live(0.);
    TestEqual(TEXT("A raid kills as many as the simulation says"), Server.Dead(TAG_LIVINGWORLD_CAUSE_RAID).Num()
        + Server.Dead(TAG_LIVINGWORLD_CAUSE_ASSASSINATION).Num(), 4);
    TestTrue(TEXT("An assassin finds the leader"), Server.Registry->IsPermaDead(Leader));
    const auto Row = Server.Read(Server.Faction);
    TestTrue(TEXT("The faction needs a new leader"), !Row.LeaderEntityId.IsValid() && !Row.Marked.IsValid());
    Server.Live(0.);
    TestEqual(TEXT("Nobody dies twice for one raid"), Server.People(Server.Home).Num(), FTownFixture::HomeCount - 4);

    if (!Server.Registry->IsPermaDead(First)) {
        TestTrue(TEXT("The keeper dies"), FMythicDeathRecord::Befall(*Server.Living, First, TAG_LIVINGWORLD_CAUSE_HUNGER));
        Server.Step();
    }
    TestFalse(TEXT("The shop closes"), Keeper().IsValid());
    const double Delay = UMythicWorldSimulationSettings::Get().Evolution.ShopSuccessionDelaySeconds;
    Server.Clock->Restore(Server.Clock->GetWorldTime() + Delay, true);
    Server.Step();
    const double Behind = Server.Clock->GetWorldTime() - Server.Worker().GetNextTickTime();
    Server.Worker().Wake(FMath::CeilToInt32(Behind / Server.Worker().GetTickIntervalSeconds()) + 1);
    Server.Worker().FinishDispatchedWork();
    Server.Live(0.);
    TestTrue(TEXT("A neighbour takes it over"), Keeper() != First && Server.People(Server.Home).Contains(Keeper()));
    Server.CheckNumbers(*this, TEXT("After a raid"));
    return true;
}

#endif
