#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntitySubsystem.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/LivingWorld/MythicTestTown.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/EmergentQuests/MythicEmergentQuestSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Ownership/MythicOwnership.h"

namespace {
/** A faction with a chest and coins, and what it asks people to do. */
struct FQuestStudy {
    explicit FQuestStudy(FStorageStudy &InStudy) : Study(InStudy), Living(*InStudy.Living), Test(InStudy.Test) {}

    bool Open() {
        const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"));
        auto *Chest = NewObject<UMythicStorageComponent>();
        Chest->Ownership = {EMythicPropertyOf::Faction, Tag};
        if (!Study.Place(*Chest, TEXT("DA_Identity_Chest"), 8)) return false;
        Quests = Study.World->GetSubsystem<UMythicEmergentQuestSubsystem>();
        Clock = Study.World->GetSubsystem<UMythicClockSubsystem>();
        Clock->SetPaused(true);
        Side = Living.GetFactionDatabase()->FindFactionId(Tag);
        Living.GetFactionDatabase()->ForEachAliveFaction([this](FMythicFactionId Id, const FMythicFactionData &Data) {
            if (Id != Side && Data.bHasEconomy) Rival = Id;
        });
        Place = Living.GetSites()->Find(Study.Id)->Pose.GetLocation();
        Player = Study.Join(8);
        PlayerId = GetId(*Player);
        Food = FStorageStudy::LoadItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"));
        Wood = FStorageStudy::LoadItem(TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood"));
        if (!Test.TestTrue(TEXT("a faction with stores, a rival and a helper"), Quests && Living.GetFactionDatabase()->HasEconomy(Side)
                && Rival.IsValid() && Food && Wood)) return false;
        Fill(EMythicResourceType::Wealth, 40.f);
        return true;
    }

    static FMythicEntityId GetId(const AMythicPlayerController &Who) { return Who.GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId(); }
    int32 CountCoins() const { return MythicStores::CountCoins(Living, Side); }
    TConstArrayView<FMythicQuestOffer> GetOffers() const { return Quests->GetOffers(); }

    void Fill(EMythicResourceType Resource, float Units) const {
        FMythicStoresChange Goods;
        Goods.Resource = Resource;
        Goods.Amount = Units - Living.GetStores(Side).GetResource(Resource);
        Living.Change(Goods, {{}, {}, Side});
    }

    /** Lets everybody hear what happened, and the factions answer. The simulation writes it down on its own thread. */
    void Hear(uint32 Known) const {
        const auto &Record = *Living.GetCausalFabric();
        Study.World->Tick(LEVELTICK_All, 0.f);
        for (int32 Wait = 0; Wait < 5000 && Record.GetTotalEventCount() == Known; ++Wait) FPlatformProcess::Sleep(.001f);
        Quests->Step();
    }

    bool Report(FGameplayTag Event, const FMythicEntityId &Who = {}, FMythicFactionId Other = {}, FMythicFactionId Doer = {}) const {
        FMythicWorldEvent News;
        News.EventTag = Event;
        News.PrimaryFaction = Doer.IsValid() ? Doer : Side;
        News.SecondaryFaction = Other;
        News.PerpEntityId = Who;
        News.Cell = Living.GetTerritoryGrid()->WorldToCell(Place);
        News.Significance = 1.f;
        News.CategoryFlags = EMythicEventCategory::Diplomacy;
        const uint32 Known = Living.GetCausalFabric()->GetTotalEventCount();
        const bool bHeard = Living.SubmitWorldEvent(News);
        Hear(Known);
        return bHeard;
    }

    /** Somebody brings goods to the chest, or takes them out when below zero. */
    void Bring(const UItemDefinition &Goods, int32 Pieces, const FMythicEntityId &Who) const {
        MythicStores::MoveProperty(Living, FMythicOwner{Side}, Who, Place, Goods, Pieces);
    }

    FMythicEntityId Meet(FMythicFactionId Faction) const {
        const auto Npc = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::CivilianRole(), Faction, Place);
        auto &Manager = Study.World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
        return Npc.IsSet() ? Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Npc).GetEntityId() : FMythicEntityId();
    }

    void Kill(const FMythicEntityId &Victim, FMythicFactionId Faction, const FMythicEntityId &Killer) const {
        FMythicDeathRecord Death(Victim, Faction, MythicTestIdentity::CivilianRole(), Living.GetTerritoryGrid()->WorldToCell(Place));
        Death.KillerId = Killer;
        const uint32 Known = Living.GetCausalFabric()->GetTotalEventCount();
        Test.TestTrue(TEXT("the death is known"), Death.Publish(Living));
        Hear(Known);
    }

    /** Lets the oldest request run out. */
    void Outwait() const {
        Clock->Restore(GetOffers()[0].Until + 1., true);
        Quests->Step();
    }

    FStorageStudy &Study;
    UMythicLivingWorldSubsystem &Living;
    FAutomationTestBase &Test;
    UMythicEmergentQuestSubsystem *Quests = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    AMythicPlayerController *Player = nullptr;
    FMythicEntityId PlayerId;
    const UItemDefinition *Food = nullptr;
    const UItemDefinition *Wood = nullptr;
    FMythicFactionId Side;
    FMythicFactionId Rival;
    FVector Place = FVector::ZeroVector;
};

void CheckRelief(FStorageStudy &Storage) {
    FQuestStudy Study(Storage);
    if (!Study.Open()) return;
    auto &Test = Study.Test;
    const int32 Before = Study.CountCoins();
    Study.Fill(EMythicResourceType::Food, 0.f);
    if (!Test.TestTrue(TEXT("a famine leads to one request"), Study.Report(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE) && Study.GetOffers().Num() == 1)) return;
    const FMythicQuestOffer Asked = Study.GetOffers()[0];
    const auto &Rule = *UMythicDirectorSettings::Get().EmergentQuests.Find(Asked.Kind);
    const auto &Requests = Study.Player->GetObjectiveTracker()->GetActiveObjectives();
    Test.TestTrue(TEXT("A request for supplies reaches the Journal as goods"),
                  Requests.ContainsByPredicate([](const auto &Row) {
                      return Row.bShared && Row.RuntimeDisplay.Activity == GAS_EVENT_ITEM_ACQUIRED;
                  }));
    Test.TestTrue(TEXT("a hungry faction asks for food"), Asked.Giver == Study.Side && Rule.Task == EMythicQuestTask::Bring && Rule.Goods == EMythicResourceType::Food);
    Test.TestTrue(TEXT("it can never offer more than its share"), Asked.Coins > 0
        && Asked.Coins <= FMath::FloorToInt32(Before * UMythicDirectorSettings::Get().EmergentQuests.RewardShare));
    Test.TestEqual(TEXT("the reward is set aside at once"), Study.CountCoins(), Before - Asked.Coins);
    Study.Report(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE);
    Test.TestTrue(TEXT("the same need is asked for once"), Study.GetOffers().Num() == 1 && Study.CountCoins() == Before - Asked.Coins);

    Study.Bring(*Study.Wood, 30, Study.PlayerId);
    Test.TestEqual(TEXT("wood feeds nobody"), Study.GetOffers()[0].CountDone(), 0);
    Study.Bring(*Study.Food, Asked.Count, Study.Meet(Study.Side));
    Test.TestEqual(TEXT("their own people do not earn it"), Study.GetOffers()[0].CountDone(), 0);
    const float Hunger = Study.Living.GetStores(Study.Side).Food;
    Study.Bring(*Study.Food, Asked.Count - 1, Study.PlayerId);
    Study.Bring(*Study.Food, -2, Study.PlayerId);
    Test.TestEqual(TEXT("what is taken away again does not count"), Study.GetOffers()[0].CountDone(), Asked.Count - 3);

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Study.Living.SaveLivingWorld(Writer);
    Study.Bring(*Study.Food, 1, Study.PlayerId);
    FMemoryReader Reader(Bytes);
    Study.Living.LoadLivingWorld(Reader);
    if (!Test.TestTrue(TEXT("a request and its progress are saved"), !Reader.IsError() && Study.GetOffers().Num() == 1
            && Study.GetOffers()[0].Id == Asked.Id && Study.GetOffers()[0].Coins == Asked.Coins && Study.GetOffers()[0].CountDone() == Asked.Count - 3)) return;
    Test.TestEqual(TEXT("the coins set aside stay set aside"), Study.CountCoins(), Before - Asked.Coins);

    Study.Bring(*Study.Food, 3, Study.PlayerId);
    Test.TestTrue(TEXT("the food reaches the stores"), FMath::IsNearlyEqual(Study.Living.GetStores(Study.Side).Food,
        Hunger + Asked.Count / UMythicWorldSimulationSettings::Get().Trading.GoodsPerUnit, .01f));
    Study.Quests->Step();
    Test.TestTrue(TEXT("the helper is paid exactly what was set aside"), Study.GetOffers().IsEmpty()
        && Study.Player->GetCarriedCurrency() == Asked.Coins && Study.CountCoins() == Before - Asked.Coins);
    Test.TestTrue(TEXT("the faction remembers who helped"), Study.Living.GetReputation()->GetStanding(Study.PlayerId, Study.Side) > 0.f);
}

void CheckHunt(FStorageStudy &Storage) {
    FQuestStudy Study(Storage);
    if (!Study.Open()) return;
    auto &Test = Study.Test;
    const int32 Before = Study.CountCoins();
    Study.Report(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, Study.PlayerId);
    Test.TestTrue(TEXT("nobody is asked to hunt a player"), Study.GetOffers().IsEmpty() && Study.CountCoins() == Before);

    const auto Murderer = Study.Meet(Study.Rival);
    if (!Test.TestTrue(TEXT("a murder leads to a hunt for whoever did it"), Study.Report(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, Murderer)
            && Study.GetOffers().Num() == 1 && Study.GetOffers()[0].Target == Murderer)) return;
    const int32 Reward = Study.GetOffers()[0].Coins;
    Study.Kill(Study.Meet(Study.Rival), Study.Rival, Study.PlayerId);
    Test.TestTrue(TEXT("anybody else's death changes nothing"), Study.GetOffers().Num() == 1 && Study.GetOffers()[0].CountDone() == 0);
    Study.Kill(Murderer, Study.Rival, Study.PlayerId);
    Test.TestTrue(TEXT("the hunter gets the reward"), Reward > 0 && Study.GetOffers().IsEmpty()
        && Study.Player->GetCarriedCurrency() == Reward && Study.CountCoins() == Before - Reward);

    const auto Second = Study.Meet(Study.Rival);
    if (!Test.TestTrue(TEXT("another murder, another hunt"), Study.Report(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, Second) && Study.GetOffers().Num() == 1)) return;
    Study.Kill(Second, Study.Rival, {});
    Test.TestTrue(TEXT("a hunt ends when somebody else gets there first, and the reward goes back"), Study.GetOffers().IsEmpty()
        && Study.CountCoins() == Before - Reward);

    const auto Third = Study.Meet(Study.Rival);
    if (!Test.TestTrue(TEXT("a hunt for a passer-by"), Study.Report(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, Third) && Study.GetOffers().Num() == 1)) return;
    Study.Quests->Step();
    Test.TestEqual(TEXT("it stays open while they are around"), Study.GetOffers().Num(), 1);
    Test.TestTrue(TEXT("they leave the world"), Study.Living.TryRetireEntityIdentity(Third) == EMythicEntityRetirementResult::Retired);
    Study.Quests->Step();
    Test.TestTrue(TEXT("nobody can find them any more, so the hunt ends and the reward goes back"), Study.GetOffers().IsEmpty()
        && Study.CountCoins() == Before - Reward);

    if (!Test.TestTrue(TEXT("a hunt that nobody joins"), Study.Report(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, Study.Meet(Study.Rival))
            && Study.GetOffers().Num() == 1)) return;
    auto *Tracker = Study.Player->GetObjectiveTracker();
    const auto *Hunt = Tracker->GetActiveObjectives().FindByPredicate([](const auto &Row) {
        return Row.bShared && !Row.bCompleted && Row.RuntimeDisplay.Activity == GAS_EVENT_KILL;
    });
    if (!Test.TestTrue(TEXT("The hunt can be marked before its deadline"), Hunt && Tracker->FollowTask(Hunt->TrackingId))) return;
    const uint32 Pinned = Hunt->TrackingId;
    Study.Outwait();
    Test.TestTrue(TEXT("Expiration removes the pinned request from both the Journal and the HUD"),
                  !Tracker->GetFollowedTask() && !Tracker->GetActiveObjectives().ContainsByPredicate(
                      [Pinned](const auto &Row) { return Row.TrackingId == Pinned; }));
    Test.TestTrue(TEXT("it lapses and the reward goes back"), Study.GetOffers().IsEmpty() && Study.CountCoins() == Before - Reward);
}

void CheckWarEffort(FStorageStudy &Storage) {
    FQuestStudy Study(Storage);
    if (!Study.Open()) return;
    auto &Test = Study.Test;
    auto &Factions = *Study.Living.GetFactionDatabase();
    Factions.SetRelationship(Study.Side, Study.Rival, EMythicFactionRelation::Neutral);
    Factions.CommitWrites();
    Study.Report(TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT, {}, Study.Rival);
    Test.TestTrue(TEXT("nobody goes to war with a neutral neighbour"), Study.GetOffers().IsEmpty());

    auto &Grid = *Study.Living.GetTerritoryGrid();
    Grid.SetCellInfluence(Grid.WorldToCell(Study.Place), Study.Side, 1.f);
    Grid.CommitWrites();
    Study.Report(FGameplayTag::RequestGameplayTag(TEXT("LivingWorld.Encounter.Raid")), {}, {}, Study.Rival);
    Test.TestTrue(TEXT("whoever is raided asks for help, whatever they thought of the raiders"), Study.GetOffers().Num() == 1
        && Study.GetOffers()[0].Giver == Study.Side && Study.GetOffers()[0].TargetSide == Study.Rival);
    Study.Outwait();

    Test.TestTrue(TEXT("both sides have a town"), MythicTestTown::Add(Study.Living, TEXT("Settlement.IronHill"), 20, Study.Side) != INDEX_NONE
        && MythicTestTown::Add(Study.Living, TEXT("Settlement.JoesVillage"), 60, Study.Rival) != INDEX_NONE);
    Factions.SetRelationship(Study.Side, Study.Rival, EMythicFactionRelation::Hostile);
    Factions.CommitWrites();
    if (!Test.TestTrue(TEXT("a war leads to a request"), Study.Report(TAG_LIVINGWORLD_EVENT_DIPLOMACY_SHIFT, {}, Study.Rival)
            && Study.GetOffers().Num() == 2 && Study.GetOffers()[0].TargetSide == Study.Rival)) return;
    Test.TestTrue(TEXT("and the other side asks for the opposite at home"), Study.GetOffers()[1].Giver == Study.Rival
        && Study.GetOffers()[1].TargetSide == Study.Side && Study.GetOffers()[1].Place != Study.GetOffers()[0].Place);
    const FMythicQuestOffer Asked = Study.GetOffers()[0];
    auto *Friend = Study.Study.Join(8);
    const auto FriendId = FQuestStudy::GetId(*Friend);
    for (int32 Fallen = 0; Fallen < Asked.Count; ++Fallen) {
        Study.Kill(Study.Meet(Study.Rival), Study.Rival, Fallen == 0 ? FriendId : Study.PlayerId);
    }
    const int32 Mine = Study.Player->GetCarriedCurrency(), Theirs = Friend->GetCarriedCurrency();
    Test.TestTrue(TEXT("two helpers share one reward by what they did"), Study.GetOffers().Num() == 1 && Mine + Theirs == Asked.Coins && Mine > Theirs && Theirs > 0);
}

/** How a story ends can turn two factions against each other. */
void CheckOutcome(FStorageStudy &Study) {
    FQuestStudy World(Study);
    if (!World.Open()) return;
    const auto &Factions = *World.Living.GetFactionDatabase();
    auto *Quest = NewObject<UMythicQuestDefinition>(World.Player);
    auto *Task = Quest->Tasks.Add_GetRef(NewObject<UObjectiveDefinition>(Quest)).Get();
    Task->TriggerEventTag = GAS_EVENT_TALKED_TO_NPC;
    FMythicRelationsChange Insult;
    Insult.Side = {EMythicSidePick::Named, Factions.FindTag(World.Side)};
    Insult.Other = {EMythicSidePick::Named, Factions.FindTag(World.Rival)};
    Insult.Favor = -1.f;
    Quest->Outcomes.AddDefaulted_GetRef().WorldChanges.Add(FMythicWorldChangeRow::Make<FMythicRelationsChange>(Insult));
    auto &State = *World.Player->GetPlayerState<AMythicPlayerState>();
    auto &Journal = *State.GetQuestJournal();
    Journal.ServerStartQuest(Quest);
    const auto CountInsults = [&World] {
        return World.Living.GetRecentChanges().FilterByPredicate([&World](const auto &Note) {
            return Note.Row.template GetPtr<FMythicRelationsChange>() && Note.Cause.Who == World.PlayerId;
        }).Num();
    };
    Study.Test.TestEqual(TEXT("nothing happens before the story ends"), CountInsults(), 0);
    FMythicEventData Talk;
    Talk.EventTag = Task->TriggerEventTag;
    UMythicEventComponent::Send(*UMythicCombatComponent::Find(World.Player), Talk);
    Study.Test.TestEqual(TEXT("the ending changes the world once, in the player's name"), CountInsults(), 1);
    TArray<FMythicWorldEvent> Insults;
    World.Hear(World.Living.GetCausalFabric()->GetTotalEventCount());
    World.Living.GetCausalFabric()->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_DIPLOMACY_INSULT, 0., UE_DOUBLE_BIG_NUMBER, MAX_int32, Insults);
    Study.Test.TestTrue(TEXT("both factions remember it"), Insults.Num() == 1 && Insults[0].PrimaryFaction == World.Side && Insults[0].SecondaryFaction == World.Rival
        && Factions.GetFavor(World.Side, World.Rival) == Insult.Favor);
}

bool RunQuestCheck(FAutomationTestBase &Test, void (*Check)(FStorageStudy &)) {
    auto Study = MakeShared<FStorageStudy>(Test);
    if (Study->Start()) ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, Check));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEmergentQuestRulesTest, "Mythic.LivingWorld.EmergentQuest.Rules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEmergentQuestRulesTest::RunTest(const FString &) {
    FMythicEmergentQuestTuning Tuning;
    auto &Rule = Tuning.Rules.AddDefaulted_GetRef();
    Rule.Events.AddTag(TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED);
    Rule.MinSignificance = .5f;
    TestEqual(TEXT("a rule answers the events below its own"), MythicEmergentQuests::FindRules(Tuning, TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, .5f).Num(), 1);
    TestEqual(TEXT("a small event is left alone"), MythicEmergentQuests::FindRules(Tuning, TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER, .4f).Num(), 0);
    TestEqual(TEXT("other events are left alone"), MythicEmergentQuests::FindRules(Tuning, TAG_LIVINGWORLD_EVENT_FACTION_FAMINE, 1.f).Num(), 0);

    TestEqual(TEXT("a rich faction pays what it wants to"), MythicEmergentQuests::FindReward(150, 1000, .25f), 150);
    TestEqual(TEXT("a poor one pays its share"), MythicEmergentQuests::FindReward(150, 100, .25f), 25);
    TestEqual(TEXT("one in debt pays nothing"), MythicEmergentQuests::FindReward(150, -40, .25f), 0);

    FMythicQuestOffer Offer;
    Offer.Count = 7;
    Offer.Coins = 100;
    const auto First = MythicTestIdentity::MakePerson(1), Second = MythicTestIdentity::MakePerson(2), Third = MythicTestIdentity::MakePerson(3);
    TestTrue(TEXT("work counts"), Offer.Credit(First, 3) && Offer.CountDone() == 3);
    TestFalse(TEXT("taking without bringing is not progress"), Offer.Credit(Third, -2));
    Offer.Credit(Second, 1);
    Offer.Credit(First, 20);
    TestTrue(TEXT("nothing counts beyond what was asked"), Offer.IsDone() && Offer.CountDone() == 7);
    TestFalse(TEXT("nor after it is done"), Offer.Credit(Second, 1));
    int32 Paid = 0;
    for (int32 Helper = 0; Helper < Offer.Helpers.Num(); ++Helper) Paid += Offer.FindShare(Helper);
    TestEqual(TEXT("the shares add up to the reward"), Paid, Offer.Coins);

    const auto Mistakes = UMythicDirectorSettings::Get().FindMistakes();
    for (const auto &Mistake : Mistakes) AddError(Mistake.ToString());
    TestTrue(TEXT("the shipped game asks for help with something"), UMythicDirectorSettings::Get().EmergentQuests.Rules.Num() > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicReliefQuestTest, "Mythic.LivingWorld.EmergentQuest.Relief",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReliefQuestTest::RunTest(const FString &) { return RunQuestCheck(*this, &CheckRelief); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHuntQuestTest, "Mythic.LivingWorld.EmergentQuest.Hunt",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHuntQuestTest::RunTest(const FString &) { return RunQuestCheck(*this, &CheckHunt); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWarQuestTest, "Mythic.LivingWorld.EmergentQuest.WarEffort",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWarQuestTest::RunTest(const FString &) { return RunQuestCheck(*this, &CheckWarEffort); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicQuestOutcomeWorldTest, "Mythic.LivingWorld.EmergentQuest.StoryEnds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicQuestOutcomeWorldTest::RunTest(const FString &) { return RunQuestCheck(*this, &CheckOutcome); }

#endif
