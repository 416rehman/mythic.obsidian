#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/CognitiveTypes.h"
#include "Components/SplineComponent.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
using ETie = EMythicSocialRelation;

/** People who live in the world without a body, as if no player were near. */
struct FVillage {
    explicit FVillage(FMythicNpcTestWorld& InFixture)
        : Living(*InFixture.Living), Clock(*InFixture.World->GetSubsystemChecked<UMythicClockSubsystem>()),
          Minds(*Living.GetMinds()), Graph(*Living.GetSocialGraph()), People(*Living.GetPersistentNPCRegistry()),
          Rules(GetMutableDefault<UMythicKnowledgeSettings>()->BirthTies), Restore(Rules, FMythicTieRules()),
          Faction(MythicTestIdentity::CivicFaction(Living)) {}

    FMythicEntityId Settle(FGameplayTag Role = MythicTestIdentity::CivilianRole(), FGameplayTag Assignment = {}) {
        const auto Id = People.AllocateEntityIdentity(People.AllocateNameSeedSerial() + 1, EMythicEntityIdentityProvenance::SettlementPopulation);
        FMythicNpcOrigin Origin;
        Origin.Kind = MythicNpcSpawner::GetKinds().RoleKind->Profile.KindTag;
        Origin.Role = Role;
        Origin.Faction = Faction;
        Origin.Assignment = Assignment;
        Origin.CombatLevel = 1;
        FMythicResidentRecord Resident;
        Resident.Faction = Faction;
        Resident.RoleTag = Role;
        Resident.HomeCell = Resident.WorkCell = Resident.LastCell = Home;
        return People.SetOrigin(Id, Origin) && Living.RegisterResident(Id, MoveTemp(Resident)) ? Id : FMythicEntityId();
    }

    void Tie(const FMythicEntityId& A, const FMythicEntityId& B, ETie Relation) const {
        Graph.AddOrStrengthenEdge(A, B, Relation, 1.f, Now(), Relation == ETie::Family);
        Graph.AddOrStrengthenEdge(B, A, Relation, 1.f, Now(), Relation == ETie::Family);
    }

    int32 Count(const FMythicEntityId& Id, ETie Relation) const {
        int32 Total = 0;
        for (const auto& Edge : Graph.Outgoing(Id)) Total += Edge.Relation == Relation;
        return Total;
    }

    double Now() const { return Clock.GetWorldTime(); }
    float Grief(const FMythicEntityId& Id) const { return Minds.ReadFeelings(Id, Now())[EMythicPressureChannel::Grief]; }

    const FMythicBelief* FindDeath(const FMythicEntityId& Id, const FMythicEntityId& Dead) const {
        const auto* Mind = Minds.Find(Id);
        return Mind ? Mind->Beliefs.FindByPredicate([&Dead](const auto& Fact) { return Fact.Subject == Dead; }) : nullptr;
    }

    UMythicLivingWorldSubsystem& Living;
    UMythicClockSubsystem& Clock;
    UMythicNpcMinds& Minds;
    UMythicSocialGraph& Graph;
    UMythicPersistentNPCRegistry& People;
    FMythicTieRules& Rules;
    TGuardValue<FMythicTieRules> Restore;
    FMythicFactionId Faction;
    FMythicCellCoord Home{8, 8};
};

bool ExerciseBirthTies(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FVillage Village(Fixture);
    auto& Rules = Village.Rules;
    Rules.Household = {2, 2, 1.f, 0.8f, 0.8f};
    Rules.Friends = {1, 1, 1.f, 0.5f, 0.5f};
    TArray<FMythicEntityId> People;
    for (int32 Index = 0; Index < 4; ++Index) People.Add(Village.Settle());
    if (!Test.TestTrue(TEXT("Four neighbours"), !People.Contains(FMythicEntityId()))) return false;
    for (int32 Index = 0; Index < 3; ++Index) {
        Test.TestEqual(TEXT("Three share a household"), Village.Count(People[Index], ETie::Family), 2);
    }
    const auto* Kin = Village.Graph.FindEdge(People[0], People[2]);
    Test.TestTrue(TEXT("Kinship has the authored strength and lasts"), Kin && Kin->Strength == 0.8f && Kin->bLasting);
    Test.TestTrue(TEXT("The fourth finds no room there, and makes a friend"), Village.Count(People[3], ETie::Family) == 0
        && Village.Count(People[3], ETie::Friend) == 1);
    ++Village.Home.X;
    Test.TestTrue(TEXT("Somebody who moves in next door joins the one without a family"),
        Village.Graph.FindEdge(Village.Settle(), People[3]) && Village.Count(People[3], ETie::Family) == 1);

    // A town can have rules of its own, and so can a role.
    auto* Town = Fixture.World->SpawnActorDeferred<AMythicSettlement>(AMythicSettlement::StaticClass(), FTransform::Identity);
    if (!Town) return false;
    const auto& Grid = *Village.Living.GetTerritoryGrid();
    const FVector Center = Grid.CellToWorld({Grid.GetWidth() / 2, Grid.GetHeight() / 2});
    const double Half = Grid.GetCellSize() / 2.;
    Town->GetBoundarySpline()->SetSplinePoints({Center + FVector(-Half, -Half, 0.), Center + FVector(Half, -Half, 0.),
        Center + FVector(Half, Half, 0.), Center + FVector(-Half, Half, 0.)}, ESplineCoordinateSpace::World);
    Town->SettlementTag = FGameplayTag::RequestGameplayTag(TEXT("Settlement.IronHill"));
    Town->Ties.Emplace().Rivals = {1, 1, 1.f, 0.4f, 0.4f};
    Town->FinishSpawning(FTransform::Identity);
    Village.Home = Town->GetSettlementData().CenterCell;
    const auto First = Village.Settle();
    const auto Second = Village.Settle();
    Test.TestTrue(TEXT("In a quarrelsome town they become rivals and no family"), First.IsValid() && Second.IsValid()
        && Village.Count(Second, ETie::Rival) == 1 && Village.Count(Second, ETie::Family) == 0);

    auto& Catalog = const_cast<MythicNpcSpawner::FRoleCatalog&>(Village.Living.GetRoleCatalog());
    auto* Row = Catalog.Rows.FindByPredicate([](const auto& Role) { return Role.Archetype.RoleTag == MythicTestIdentity::FarmerRole(); });
    if (!Test.TestTrue(TEXT("The game has farmers and named characters"), Row && Catalog.Assignments.Num() > 1)) return false;
    {
        TGuardValue<TOptional<FMythicTieRules>> Farmers(Row->Ties, FMythicTieRules());
        Row->Ties->Friends = {1, 1, 1.f, 0.9f, 0.9f};
        const auto Farmer = Village.Settle(MythicTestIdentity::FarmerRole());
        Test.TestTrue(TEXT("The rules of a role count before those of the town"), Village.Count(Farmer, ETie::Friend) == 1
            && Village.Count(Farmer, ETie::Rival) == 0);
    }

    auto& Listed = Catalog.Assignments[0];
    const auto Relative = Catalog.Assignments[1].Assignment;
    TGuardValue<TArray<FMythicAuthoredTie>> Family(Listed.Ties, {{Relative, ETie::Family, 0.7f}});
    const auto Child = Village.Settle(Catalog.Assignments[1].Role, Relative);
    const auto Parent = Village.Settle(Listed.Role, Listed.Assignment);
    const auto* Bond = Village.Graph.FindEdge(Parent, Child);
    return Test.TestTrue(TEXT("Named characters get the family listed for them"), Bond && Bond->Relation == ETie::Family
        && Bond->Strength == 0.7f && Village.Graph.FindEdge(Child, Parent));
}

bool ExerciseGrief(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FVillage Village(Fixture);
    const auto Victim = Village.Settle(), Relative = Village.Settle(), Friend = Village.Settle(), Witness = Village.Settle(), Stranger = Village.Settle();
    Village.Tie(Victim, Relative, ETie::Family);
    Village.Tie(Victim, Friend, ETie::Friend);
    Village.Tie(Relative, Witness, ETie::Friend);
    const auto Killer = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    FMythicDeathRecord Death(Victim, Village.Faction, MythicTestIdentity::CivilianRole(), Village.Home);
    Death.KillerId = Killer;
    Death.IncidentId = FGuid::NewGuid();
    if (!Test.TestTrue(TEXT("Somebody is killed with nobody near"), Death.Publish(Village.Living))) return false;

    const float Fresh = Village.Grief(Relative);
    Test.TestTrue(TEXT("Those who loved them grieve wherever they are"), Fresh > 0.f && Village.Grief(Friend) > 0.f);
    Test.TestEqual(TEXT("Strangers do not"), Village.Grief(Stranger), 0.f);
    const auto* Known = Village.FindDeath(Relative, Victim);
    Test.TestTrue(TEXT("They know of the death and not who did it"), Known && Known->bPersonal && !Known->Culprit.IsValid()
        && !Village.Graph.FindEdge(Relative, Killer));
    Test.TestTrue(TEXT("The dead are missed and forget"), Village.Graph.FindEdge(Relative, Victim) && Village.Graph.Outgoing(Victim).IsEmpty()
        && !Village.Minds.Find(Victim));
    const auto Lines = Village.Minds.Describe(Relative, Village.Now());
    for (const auto& Line : Lines) Test.AddInfo(Line);
    Test.TestTrue(TEXT("It reads in plain words"), Lines.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("does not know who did it")); })
        && Lines.ContainsByPredicate([](const FString& Line) { return Line.StartsWith(TEXT("Feels Grief")); }));

    if (!Known) return false;
    auto Seen = *Known;
    Seen.Culprit = Killer;
    Village.Minds.Learn(Witness, Seen, Village.Now());
    Test.TestNull(TEXT("Who did it means nothing to a witness without a tie"), Village.Graph.FindEdge(Witness, Killer));
    Village.Minds.Tell(Witness, Relative, Village.Now());
    const auto* Accusation = Village.FindDeath(Relative, Victim);
    const auto* Grudge = Village.Graph.FindEdge(Relative, Killer);
    Test.TestTrue(TEXT("A relative who hears it bears a grudge"), Accusation && Accusation->Culprit == Killer
        && Grudge && Grudge->Relation == ETie::Rival);
    Test.TestEqual(TEXT("Hearing it does not hurt twice"), Village.Grief(Relative), Fresh);
    Seen.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER;
    Village.Minds.Learn(Witness, Seen, Village.Now());
    Test.TestTrue(TEXT("A crime has a plain name too"), Village.Minds.Describe(Witness, Village.Now()).ContainsByPredicate([](const FString& Line) {
        return Line.StartsWith(TEXT("Remembers Murder of"));
    }));

    Village.Clock.Restore(Village.Now() + UMythicDecisionSettings::Get().Pressure.HalfLifeSeconds[EMythicPressureChannel::Grief]);
    return Test.TestEqual(TEXT("Grief fades at its own rate with nobody near"), Village.Grief(Relative), Fresh * 0.5f, 0.01f);
}

bool ExerciseNews(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FVillage Village(Fixture);
    const int32 Limit = UMythicKnowledgeSettings::Get().MaxBeliefPropagationHops;
    TArray<FMythicEntityId> Chain;
    for (int32 Index = 0; Index < Limit + 2; ++Index) {
        Chain.Add(Village.Settle());
        if (Index) Village.Tie(Chain[Index - 1], Chain[Index], ETie::Friend);
    }
    const auto Rival = Village.Settle();
    Village.Tie(Chain[0], Rival, ETie::Rival);
    const auto Traveler = Village.Settle();
    Village.Tie(Chain[0], Traveler, ETie::Friend);
    const FMythicCellCoord Away(Village.Home.X + 3, Village.Home.Y);
    Village.People.UpdateResidentCell(Traveler, Away);

    FMythicBelief Fact;
    Fact.EventTag = TAG_WORLD_EVENT_DEATH_PERMANENT;
    Fact.Subject = MythicTestIdentity::MakePerson(77);
    Fact.Confidence = 1.f;
    Village.Minds.Learn(Chain[0], Fact, Village.Now());
    Village.Minds.SpreadNews(1, Village.Now());
    Test.TestTrue(TEXT("One speaker reaches the people they know"), Village.FindDeath(Chain[1], Fact.Subject) && !Village.FindDeath(Chain[2], Fact.Subject));
    for (int32 Index = 0; Index < Chain.Num(); ++Index) Village.Minds.SpreadNews(Chain.Num(), Village.Now());
    for (int32 Index = 1; Index <= Limit; ++Index) {
        const auto* Heard = Village.FindDeath(Chain[Index], Fact.Subject);
        const auto* Told = Village.FindDeath(Chain[Index - 1], Fact.Subject);
        Test.TestTrue(TEXT("Every retelling is less sure"), Heard && Told && Heard->PropagationHops == Index && Heard->Confidence < Told->Confidence);
    }
    Test.TestNull(TEXT("In the end nobody passes it on"), Village.FindDeath(Chain.Last(), Fact.Subject));
    Test.TestNull(TEXT("Rivals do not talk"), Village.FindDeath(Rival, Fact.Subject));
    Test.TestNull(TEXT("Somebody away hears nothing"), Village.FindDeath(Traveler, Fact.Subject));
    Village.People.UpdateResidentCell(Traveler, Village.Home);
    Village.Minds.SpreadNews(Chain.Num(), Village.Now());
    return Test.TestNotNull(TEXT("They hear it when they come home"), Village.FindDeath(Traveler, Fact.Subject));
}

bool ExerciseMindReload(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    FVillage Village(Fixture);
    const auto Id = Village.Settle(), Relative = Village.Settle(), Friend = Village.Settle();
    Village.Tie(Id, Relative, ETie::Family);
    Village.Tie(Id, Friend, ETie::Friend);
    FMythicBelief Fact;
    Fact.EventTag = TAG_WORLD_EVENT_DEATH_PERMANENT;
    Fact.Subject = Relative;
    Fact.Culprit = MythicTestIdentity::MakePerson(5);
    Fact.Confidence = 0.75f;
    Fact.SourceEventId = 9;
    Village.Minds.Learn(Id, Fact, Village.Now());
    FMythicFeelings Loss;
    Loss[EMythicPressureChannel::Grief] = 4.f;
    Village.Minds.Feel(Id, Loss, Village.Now());
    FMythicKnownPlace Orchard;
    Orchard.Subject = MythicTestIdentity::MakePerson(6);
    Orchard.Spot = FVector(100., 200., 300.);
    Orchard.Action = TAG_WORLD_EVENT_DEATH_PERMANENT;
    Orchard.Reach = 150.f;
    Orchard.SeenAt = Village.Now();
    Orchard.Effect.Goods = {{FStorageStudy::LoadItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple")), 1.f, 3}};
    Village.Minds.RememberPlace(Id, Orchard);

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Village.Living.SaveLivingWorld(Writer);
    Village.Minds.Reset();
    Village.Graph.Reset();
    Village.Minds.Feel(Friend, Loss, Village.Now());
    FName Problem;
    if (!Test.TestTrue(TEXT("The save can be read"), !Writer.IsError() && Village.Living.PreflightLoadLivingWorld(Bytes, Problem))) return false;
    FMemoryReader Reader(Bytes);
    Village.Living.LoadLivingWorld(Reader);
    if (!Test.TestFalse(TEXT("It loads"), Reader.IsError())) return false;

    const auto& Minds = *Village.Living.GetMinds();
    const auto& Graph = *Village.Living.GetSocialGraph();
    const auto* Kin = Graph.FindEdge(Id, Relative);
    const auto* Grudge = Graph.FindEdge(Id, Fact.Culprit);
    Test.TestTrue(TEXT("Ties come back"), Kin && Kin->Relation == ETie::Family && Kin->bLasting && Graph.FindEdge(Friend, Id)
        && Grudge && Grudge->Relation == ETie::Rival);
    const auto* Mind = Minds.Find(Id);
    if (!Test.TestTrue(TEXT("Memories come back"), Mind && Mind->Beliefs.Num() == 1 && Mind->Places.Num() == 1)) return false;
    const auto& Back = Mind->Beliefs[0];
    Test.TestTrue(TEXT("A memory is whole"), Back.EventTag == Fact.EventTag && Back.Subject == Relative && Back.Culprit == Fact.Culprit
        && Back.Confidence == Fact.Confidence && Back.SourceEventId == Fact.SourceEventId && Back.bPersonal && Back.HappenedAt > 0.);
    const auto& Spot = Mind->Places[0];
    Test.TestTrue(TEXT("So is a place"), Spot.Subject == Orchard.Subject && Spot.Spot == Orchard.Spot && Spot.Reach == Orchard.Reach
        && Spot.Action == Orchard.Action && Spot.Effect.Goods.Num() == 1 && Spot.Effect.Goods[0].Count == 3
        && Spot.Effect.Goods[0].Definition == Orchard.Effect.Goods[0].Definition);
    Test.TestEqual(TEXT("They still feel it"), Village.Grief(Id), 4.f, 0.05f);
    Test.TestNull(TEXT("What came after the save is gone"), Minds.Find(Friend));

    UMythicNpcMinds::FCheckpoint Rows;
    TArray<uint8> Section;
    FMemoryWriter Pack(Section);
    if (!Minds.CaptureCheckpoint(Rows)) return false;
    UMythicNpcMinds::SerializeCheckpoint(Pack, Rows);
    Test.AddInfo(FString::Printf(TEXT("One mind takes %d bytes"), Section.Num()));
    Section.SetNum(Section.Num() - 1);
    FMemoryReader Cut(Section);
    UMythicNpcMinds::FCheckpoint Broken;
    UMythicNpcMinds::SerializeCheckpoint(Cut, Broken);
    return Test.TestTrue(TEXT("A cut save is refused"), Cut.IsError());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTieRuleTest, "Mythic.LivingWorld.Minds.TieRules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTieRuleTest::RunTest(const FString&) {
    auto Rules = UMythicKnowledgeSettings::Get().BirthTies;
    TArray<FString> Errors;
    Rules.Validate(TEXT("the shipped rules"), Errors);
    TestTrue(TEXT("The shipped rules work"), Errors.IsEmpty() && Rules.Household.Most > 0 && Rules.Friends.Most > 0);
    Rules.Friends.Fewest = Rules.Friends.Most + 1;
    Rules.Validate(TEXT("Iron Hill"), Errors);
    return TestTrue(TEXT("A wrong rule is named with its place"), Errors.Num() == 1 && Errors[0].Contains(TEXT("Friends"))
        && Errors[0].Contains(TEXT("Iron Hill")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBirthTieTest, "Mythic.LivingWorld.Minds.BirthTies",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBirthTieTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseBirthTies);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGriefTest, "Mythic.LivingWorld.Minds.Grief",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGriefTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseGrief);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNewsTest, "Mythic.LivingWorld.Minds.News",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNewsTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseNews);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMindReloadTest, "Mythic.LivingWorld.Minds.Reload",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMindReloadTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseMindReload);
}
#endif
