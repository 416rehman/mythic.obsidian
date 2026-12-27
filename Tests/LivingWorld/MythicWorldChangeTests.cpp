#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "MassEntitySubsystem.h"
#include "Narrative/Dialogue/MythicDialogueJson.h"
#include "Narrative/MythicNarrativeJson.h"
#include "Narrative/MythicWorldChangeJson.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/LivingWorld/MythicDeathFixture.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Ownership/MythicOwnership.h"

namespace {
/** Two factions that talk to each other, and a player. */
struct FChangeStudy : FMythicDeathFixture {
    bool Start(FAutomationTestBase &Test) {
        if (!Open(Test)) return false;
        Factions->ForEachAliveFaction([this](FMythicFactionId Id, const FMythicFactionData &Data) {
            if (Id != Faction && Data.bCanNegotiate && Data.bHasEconomy) Rival = Id;
        });
        Grid = Living->GetTerritoryGrid();
        Cell = {Grid->GetWidth() / 2, Grid->GetHeight() / 2};
        Cause = {FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()), TAG_LIVINGWORLD_ACTION_SERVICE_QUEST,
            Faction, Grid->CellToWorld(Cell)};
        Flags = World->GetSubsystem<UMythicWorldStateSubsystem>();
        return Test.TestTrue(TEXT("a second faction with stores"), Rival.IsValid() && Flags);
    }

    FMythicSide Name(FMythicFactionId Id) const { return {EMythicSidePick::Named, Factions->FindTag(Id)}; }

    template <typename T>
    bool Change(const T &Row) const { return Living->Change(Row, Cause); }

    bool Tell(FGameplayTag What, FMythicFactionId Who) const {
        FMythicNewsChange News;
        News.Event = What;
        News.Side = Name(Who);
        const bool bTold = Change(News);
        Simulate();
        return bTold;
    }

    FMythicFactionId Rival;
    UMythicTerritoryGrid *Grid = nullptr;
    FMythicCellCoord Cell;
    FMythicWorldCause Cause;
    UMythicWorldStateSubsystem *Flags = nullptr;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldChangeTest, "Mythic.LivingWorld.WorldChange.Rows",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldChangeTest::RunTest(const FString &) {
    FChangeStudy Study;
    if (!Study.Start(*this)) return false;
    auto &Living = *Study.Living;

    const float Food = Living.GetStores(Study.Faction).Food;
    FMythicStoresChange Stores;
    Stores.Amount = 3.f;
    TestTrue(TEXT("stores count what is on its way"), Study.Change(Stores) && FMath::IsNearlyEqual(Living.GetStores(Study.Faction).Food, Food + 3.f, .01f));
    Stores.Side = {EMythicSidePick::Named, FGameplayTag()};
    TestTrue(TEXT("a change for nobody does nothing"), !Study.Change(Stores) && !Stores.FindMistake().IsEmpty());

    const auto Before = Study.Factions->GetRelationship(Study.Faction, Study.Rival);
    FMythicRelationsChange Relations;
    Relations.Other = Study.Name(Study.Rival);
    Relations.Favor = -1.f;
    for (int32 Insult = 0; Insult < 3; ++Insult) TestTrue(TEXT("an insult is heard"), Study.Change(Relations));
    Study.Simulate();
    Study.Simulate();
    TestTrue(TEXT("insults turn two factions against each other"), Study.Factions->GetRelationship(Study.Faction, Study.Rival) == EMythicFactionRelation::Hostile);
    Relations.Favor = 1.f;
    for (int32 Favor = 0; Favor < 6; ++Favor) Study.Change(Relations);
    Study.Simulate();
    Study.Simulate();
    TestTrue(TEXT("favours bring them closer than before"), Study.Factions->GetRelationship(Study.Faction, Study.Rival) <= EMythicFactionRelation::Friendly);
    const float Favor = Study.Factions->GetFavor(Study.Faction, Study.Rival);
    AddInfo(FString::Printf(TEXT("relation before %d, now %d, favour %.3f"), static_cast<int32>(Before),
        static_cast<int32>(Study.Factions->GetRelationship(Study.Faction, Study.Rival)), Favor));
    TestTrue(TEXT("it wears off slowly"), Favor > 2.9f && Favor < 3.f);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living.SaveLivingWorld(Writer);
    Study.Change(Relations);
    Study.Step();
    FMemoryReader Reader(Bytes);
    Living.LoadLivingWorld(Reader);
    TestTrue(TEXT("a save keeps it"), !Reader.IsError() && Study.Factions->GetFavor(Study.Faction, Study.Rival) == Favor);

    FMythicStandingChange Standing;
    Standing.Standing = 7.f;
    TestTrue(TEXT("the faction remembers whoever did it"), Study.Change(Standing)
        && Living.GetReputation()->GetStanding(Study.Cause.Who, Study.Faction) == Standing.Standing);

    FMythicInfluenceChange Influence;
    Influence.Influence = 1.f;
    Influence.Reach = 0;
    TestTrue(TEXT("somebody else holds the land"), Study.Grid->GetDominantFaction(Study.Cell) != Study.Faction);
    TestTrue(TEXT("influence is accepted"), Study.Change(Influence));
    Study.Simulate();
    TestTrue(TEXT("enough influence takes the land"), Study.Grid->GetDominantFaction(Study.Cell) == Study.Faction);
    FMythicSide Ruler;
    Ruler.Who = EMythicSidePick::Ruler;
    TestTrue(TEXT("the ruler is whoever holds the land"), Ruler.Find(Living, Study.Cause) == Study.Faction);
    Influence.Influence = -1.f;
    Study.Change(Influence);
    Study.Simulate();
    TestTrue(TEXT("and loses it the same way"), Study.Grid->GetDominantFaction(Study.Cell) != Study.Faction);

    FMythicFlagChange Flag;
    Flag.Flag = TAG_WORLD_FLAG_FAMINE;
    TestTrue(TEXT("a flag is raised once"), Study.Change(Flag) && Study.Flags->HasFlag(Flag.Flag) && !Study.Change(Flag));
    Flag.bClear = true;
    TestTrue(TEXT("and cleared once"), Study.Change(Flag) && !Study.Flags->HasFlag(Flag.Flag) && !Study.Change(Flag));

    FMythicNewsChange News;
    News.Event = TAG_LIVINGWORLD_EVENT_FACTION_FED;
    TestTrue(TEXT("news is written"), Study.Change(News));
    Study.Simulate();
    TArray<FMythicWorldEvent> Events;
    Study.Fabric->QueryEventsByTag(News.Event, 0., UE_DOUBLE_BIG_NUMBER, MAX_int32, Events);
    TestTrue(TEXT("the world hears it, and who caused it"), Events.Num() == 1 && Events[0].PrimaryFaction == Study.Faction && Events[0].PerpEntityId == Study.Cause.Who);

    const auto Notes = Living.GetRecentChanges();
    TestTrue(TEXT("the latest change comes last, with its cause"), !Notes.IsEmpty() && Notes.Last().Row.GetPtr<FMythicNewsChange>()
        && Notes.Last().Cause.Who == Study.Cause.Who && Notes.Last().Describe(Living).Contains(News.Event.ToString()));
    for (int32 Extra = 0; Extra <= UMythicWorldSimulationSettings::Get().ChangesKept; ++Extra) Study.Change(News);
    TestEqual(TEXT("only the latest are kept"), Living.GetRecentChanges().Num(), UMythicWorldSimulationSettings::Get().ChangesKept);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldFlagRulesTest, "Mythic.LivingWorld.WorldChange.Flags",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldFlagRulesTest::RunTest(const FString &) {
    FChangeStudy Study;
    if (!Study.Start(*this)) return false;
    auto &Flags = *Study.Flags;
    const FGameplayTag Famine = TAG_WORLD_FLAG_FAMINE;
    TestTrue(TEXT("a famine is a fact about the world"), Study.Tell(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE, Study.Faction) && Flags.HasFlag(Famine));
    Study.Tell(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE, Study.Rival);
    Study.Tell(TAG_LIVINGWORLD_EVENT_FACTION_FED, Study.Faction);
    TestTrue(TEXT("it holds while anybody starves"), Flags.HasFlag(Famine));
    const auto Saved = Flags.GetRaised();
    Study.Tell(TAG_LIVINGWORLD_EVENT_FACTION_FED, Study.Rival);
    TestFalse(TEXT("and ends when everybody has food"), Flags.HasFlag(Famine));
    Flags.Restore(Saved);
    TestTrue(TEXT("a save brings it back"), Flags.HasFlag(Famine));
    Study.Tell(TAG_LIVINGWORLD_EVENT_FACTION_FED, Study.Rival);
    TestFalse(TEXT("with whoever it is about"), Flags.HasFlag(Famine));

    const auto Leader = Study.Spawn(MythicTestIdentity::NobleRole());
    const FGameplayTag Leaderless = TAG_WORLD_FLAG_LEADERLESS;
    Study.Nominate(Leader);
    Study.Simulate();
    FMythicFactionData Data;
    TestTrue(TEXT("somebody leads"), Study.Factions->GetFaction(Study.Faction, Data) && Data.LeaderEntityId == Leader);
    TestTrue(TEXT("the leader dies"), Study.Kill(Leader, MythicTestIdentity::NobleRole()));
    Study.Simulate();
    Study.Simulate();
    TestTrue(TEXT("a faction without a leader is known"), Flags.HasFlag(Leaderless));
    Study.Nominate(Study.Spawn(MythicTestIdentity::NobleRole()));
    Study.Simulate();
    Study.Simulate();
    TestFalse(TEXT("until it has a new one"), Flags.HasFlag(Leaderless));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFlagEncounterTest, "Mythic.LivingWorld.WorldChange.EncounterWaits",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFlagEncounterTest::RunTest(const FString &) {
    FChangeStudy Study;
    if (!Study.Start(*this)) return false;
    const auto &Director = *Study.World->GetSubsystem<UMythicEncounterDirector>();
    FMythicEncounterTemplate Template;
    TestTrue(TEXT("most encounters wait for nothing"), Director.IsWorldReady(Template));
    Template.RequiredWorldState = FGameplayTagQuery::MakeQuery_MatchTag(TAG_WORLD_FLAG_FAMINE);
    TestFalse(TEXT("an encounter waits for a famine"), Director.IsWorldReady(Template));
    Study.Tell(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE, Study.Faction);
    TestTrue(TEXT("the famine opens it"), Director.IsWorldReady(Template));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLandTest, "Mythic.LivingWorld.WorldChange.Land",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLandTest::RunTest(const FString &) {
    FChangeStudy Study;
    if (!Study.Start(*this)) return false;
    auto &Living = *Study.Living;
    const auto *Wood = LoadObject<UItemDefinition>(nullptr, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood"));
    if (!TestNotNull(TEXT("wood"), Wood)) return false;
    const auto &Trading = UMythicWorldSimulationSettings::Get().Trading;
    const auto Hold = [&](FMythicFactionId Side) {
        Study.Grid->SetCellInfluence(Study.Cell, Side, 1.f);
        Study.Grid->CommitWrites();
    };
    const auto CountActs = [&] {
        return Study.World->GetSubsystem<UMythicActionEventSubsystem>()->GetPendingEvents().FilterByPredicate([&](const auto &Row) {
            return Row.WorldEvent.EventTag == TAG_LIVINGWORLD_ACTION_PROPERTY_GATHER && Row.WorldEvent.SecondaryFaction == Study.Rival;
        }).Num();
    };
    const MythicStores::FTaken Logs(Wood, 6);
    const auto Take = [&](const FMythicEntityId &Who) {
        const float Before = Living.GetStores(Study.Rival).Materials;
        MythicStores::TakeFromLand(Living, Who, Study.Cause.Place, MakeArrayView(&Logs, 1));
        const auto Row = Living.GetStores(Study.Rival);
        return Before - Row.Materials;
    };
    Hold({});
    TestTrue(TEXT("what grows in the wild belongs to nobody"), Take(Study.Cause.Who) == 0.f && CountActs() == 0);
    Hold(Study.Rival);
    TestTrue(TEXT("what grows on their land is theirs"), FMath::IsNearlyEqual(Take(Study.Cause.Who), Logs.Value / Trading.GoodsPerUnit, .01f) && CountActs() == 1);
    TestTrue(TEXT("an NPC from elsewhere takes it from them as well"), Take(Study.Spawn(MythicTestIdentity::CivilianRole())) > 0.f);
    Hold(Study.Faction);
    auto &Manager = Study.World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Local = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::CivilianRole(), Study.Faction, Study.Cause.Place);
    Study.World->GetSubsystem<UMythicPopulationCensusSubsystem>()->SyncEntity(Manager, Local);
    TestTrue(TEXT("their own people use their own land"),
        !MythicStores::FindLandOwner(Living, Study.Cause.Place, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Local).GetEntityId()).IsOwned()
        && MythicStores::FindLandOwner(Living, Study.Cause.Place, Study.Cause.Who).Faction == Study.Faction);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldChangeJsonTest, "Mythic.LivingWorld.WorldChange.Json",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldChangeJsonTest::RunTest(const FString &) {
    const FString Text = TEXT(R"json({"worldChanges": [
        {"change": "Stores", "side": {"who": "Giver"}, "resource": "Food", "amount": -12.5},
        {"change": "Relations", "side": {"who": "Named", "faction": "Faction.AzrianRepublic"}, "other": {"who": "Ruler"}, "favor": 0.5},
        {"change": "Flag", "flag": "World.Flag.Famine"}
    ]})json");
    TSharedPtr<FJsonObject> Parent;
    if (!TestTrue(TEXT("the text is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Parent) && Parent)) return false;
    const auto Rows = MythicWorldChangeJson::Read(*Parent);
    if (!TestEqual(TEXT("every row is read"), Rows.Num(), 3)) return false;
    const auto *Stores = Rows[0].GetPtr<FMythicStoresChange>();
    const auto *Relations = Rows[1].GetPtr<FMythicRelationsChange>();
    const auto *Flag = Rows[2].GetPtr<FMythicFlagChange>();
    TestTrue(TEXT("a row has its numbers"), Stores && Stores->Resource == EMythicResourceType::Food && Stores->Amount == -12.5f);
    TestTrue(TEXT("a faction is written as a plain tag"), Relations && Relations->Side.Who == EMythicSidePick::Named
        && Relations->Side.Faction == FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic")) && Relations->Other.Who == EMythicSidePick::Ruler);
    TestTrue(TEXT("and so is a flag"), Flag && Flag->Flag == TAG_WORLD_FLAG_FAMINE);
    FJsonObject Again;
    MythicWorldChangeJson::Write(Again, Rows);
    TestTrue(TEXT("what is written reads the same"), MythicWorldChangeJson::Read(Again) == Rows);

    AddExpectedError(TEXT("there is no such change"), EAutomationExpectedErrorFlags::Contains, 1);
    TSharedPtr<FJsonObject> Wrong;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(TEXT(R"json({"worldChanges": [{"change": "Weather"}]})json"))), Wrong);
    TestTrue(TEXT("an unknown change is refused"), MythicWorldChangeJson::Read(*Wrong).IsEmpty());
    return true;
}

#endif
