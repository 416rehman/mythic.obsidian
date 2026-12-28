#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/CognitiveTypes.h"
#include "AI/Cognition/MythicWorthRules.h"
#include "Algo/MaxElement.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Vendor/MythicVendorPricing.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "MassCommonFragments.h"
#include "MassExecutor.h"
#include "MassNavigationProcessors.h"
#include "MassProcessingContext.h"
#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/AI/MythicErrandStudy.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseConfig.h"
#include "World/Death/MythicCorpses.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Crime/MythicTestimony.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/MythicPeople.h"
#include "World/LivingWorld/Social/SocialGraph.h"

namespace {
using MythicErrandStudy::FErrandStudy;
using MythicErrandStudy::FThinker;

constexpr int32 CrowdSize = 100;

const UMythicRelationsAndLawSettings& Policy() { return UMythicRelationsAndLawSettings::Get(); }

/** A crowd that decides with the numbers of the game. */
struct FCrowdStudy : FErrandStudy {
    explicit FCrowdStudy(FMythicNpcTestWorld& InFixture)
        : FErrandStudy(InFixture), World(*InFixture.World), Living(*InFixture.Living), Manager(*InFixture.Manager),
          Fights(NewObject<UMythicNpcFightProcessor>(&World)), Grid(NewObject<UMassNavigationObstacleGridProcessor>(&World)) {
        const int32 Unhurried = Tuning.SearchMicroseconds;
        Tuning = Restore.GetOriginalValue();
        Tuning.SearchMicroseconds = Unhurried;
        for (UMassProcessor* Step : {static_cast<UMassProcessor*>(Fights.Get()), static_cast<UMassProcessor*>(Grid.Get())}) {
            Step->CallInitialize(&World, Manager.AsShared());
        }
    }

    double Now() const { return UMythicClockSubsystem::Now(World); }

    /** Somebody at this place who looks at Toward. */
    TOptional<FThinker> Put(FGameplayTag Role, FMythicFactionId Side, const FVector& Place, const FVector& Toward) {
        const auto Npc = Spawn(Role, Side, Place);
        if (Npc) Read<FTransformFragment>(*Npc).GetMutableTransform().SetRotation((Toward - Place).GetSafeNormal2D().ToOrientationQuat());
        return Npc;
    }

    void SetVent(const FThinker& Npc, EMythicVentChannel Vent, float Value) const {
        Read<FMythicPersonalityFragment>(Npc).VentWeights[static_cast<int32>(Vent)] = Value;
    }

    void SetHealth(const FThinker& Npc, float Share) const {
        auto& Values = Read<FMythicConditionFragment>(Npc).Values;
        Values.Health.Value = Values.MaxHealth * Share;
    }

    /** First attacks Second and will not be talked out of it. */
    void Attack(const FThinker& First, const FMythicEntityId& Second) const {
        auto& Fight = Read<FMythicNpcFightFragment>(First);
        Fight.Opponent = Second;
        Fight.Order(Second, Now());
    }

    void Run(UMassProcessor& Step) const {
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
        UE::Mass::Executor::Run(Step, Context);
        Manager.FlushCommands();
    }

    /** Those whom something just happened to do what they think best about it. */
    void React(TConstArrayView<FThinker> Who) const {
        auto& Clock = *World.GetSubsystemChecked<UMythicClockSubsystem>();
        Run(*Grid);
        for (const auto& Npc : Who) Brain.LookInto(Npc.Entity, Npc.Id, Now());
        // They look, choose, and then act.
        for (int32 Update = 0; Update < 3; ++Update) {
            Clock.Restore(Clock.GetWorldTime() + .1);
            FMythicErrandTestAccess::Think(Brain);
            FMythicErrandTestAccess::Choose(Brain);
            FMythicNpcTestWorld::FinishSightLines(World);
        }
    }

    /** Everybody looks around once and makes up their mind about it. */
    void Decide() const {
        auto& Clock = *World.GetSubsystemChecked<UMythicClockSubsystem>();
        Run(*Grid);
        Clock.Restore(Clock.GetWorldTime() + 1.);
        for (int32 Update = 0; Update < 3; ++Update) {
            Run(*Fights);
            FMythicNpcTestWorld::FinishSightLines(World);
        }
    }

    void Learn(const FMythicEntityId& Who, FGameplayTag Act, const FMythicEntityId& Culprit, const FMythicEntityId& Subject) const {
        FMythicBelief Fact;
        Fact.EventTag = Act;
        Fact.Subject = Subject;
        Fact.Culprit = Culprit;
        Living.GetMinds()->Learn(Who, Fact, Now());
    }

    UWorld& World;
    UMythicLivingWorldSubsystem& Living;
    FMassEntityManager& Manager;
    TStrongObjectPtr<UMythicNpcFightProcessor> Fights;
    TStrongObjectPtr<UMassNavigationObstacleGridProcessor> Grid;
};

/** Who tells the law about a deed of the player. */
struct FTestimonyStudy : FCrowdStudy {
    FTestimonyStudy(FMythicNpcTestWorld& InFixture) : FCrowdStudy(InFixture), Culprit(InFixture.Player->GetPersistentEntityId()) {}

    FMythicVerdict Accuse(FGameplayTag Act) const {
        const auto* Crime = Policy().FindCrimeFor(Act);
        FMythicVerdict Case;
        Case.Culprit = Culprit;
        Case.Subject = Victim.Id;
        Case.Faction = Faction;
        Case.Act = Act;
        Case.Crime = Crime->Crime;
        Case.Price = Crime->Price;
        return Case;
    }

    int32 CountTellers(FGameplayTag Act, bool bPaid = false) const {
        const auto Case = Accuse(Act);
        const int32 Offer = bPaid ? FMath::CeilToInt32(Case.Price * Policy().People.HushShare) : 0;
        int32 Count = 0;
        for (const auto& Witness : Crowd) Count += FMythicTestimony::Weigh(Living, Witness.Id, Case, Offer).IsWilling();
        return Count;
    }

    /** Somebody who tells the law what they see. */
    TOptional<FThinker> PutTeller(FGameplayTag Role, const FVector& Place, const FVector& Toward) {
        for (int32 Try = 0; Try < CrowdSize; ++Try) {
            const auto Npc = Put(Role, Faction, Place, Toward);
            if (!Npc || MythicTestIdentity::SpeaksUp(Living, Npc->Id)) return Npc;
            Read<FTransformFragment>(*Npc).GetMutableTransform().SetLocation(FVector(500000., 500000., 0.));
        }
        return {};
    }

    bool Gather(FGameplayTag Role) {
        Crowd.Reset();
        for (int32 I = 0; I < CrowdSize; ++I) {
            const auto Witness = Spawn(Role);
            if (!Witness) return false;
            Crowd.Add(*Witness);
        }
        return true;
    }

    FMythicEntityId Culprit;
    FThinker Victim;
    TArray<FThinker> Crowd;
};

bool ExerciseTelling(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FTestimonyStudy Study(Fixture);
    const auto Victim = Study.Spawn(MythicTestIdentity::MerchantRole());
    if (!Test.TestTrue(TEXT("A hundred people and a merchant"), Victim && Study.Gather(MythicTestIdentity::CivilianRole()))) return false;
    Study.Victim = *Victim;
    const FGameplayTag Theft = TAG_LIVINGWORLD_ACTION_THEFT_STEAL, Murder = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL,
        Trespass = TAG_LIVINGWORLD_ACTION_PROPERTY_TRESPASS;
    const auto* Threat = Algo::MaxElementBy(Policy().Approaches, [](const auto& Row) { return Row.Frightens; });
    if (!Test.TestTrue(TEXT("People can frighten each other"), Threat && Threat->Frightens > 0.f)) return false;
    const auto Report = [&](const TCHAR* When) {
        Test.AddInfo(FString::Printf(TEXT("%s: theft %d, paid %d, trespass %d, murder %d, paid %d; %s"), When, Study.CountTellers(Theft),
            Study.CountTellers(Theft, true), Study.CountTellers(Trespass), Study.CountTellers(Murder), Study.CountTellers(Murder, true),
            *FMythicTestimony::Weigh(Study.Living, Study.Crowd[0].Id, Study.Accuse(Theft)).Describe()));
    };
    Report(TEXT("strangers"));
    const int32 Usual = Study.CountTellers(Theft);
    Test.TestTrue(TEXT("Most people tell on a thief, but not everybody"), Usual > CrowdSize / 2 && Usual < CrowdSize);
    Test.TestTrue(TEXT("Few bother the law with a trespasser"), Study.CountTellers(Trespass) < CrowdSize / 2);
    Test.TestTrue(TEXT("A murder leaves fewer silent than a theft"), Study.CountTellers(Murder) >= Usual);
    const int32 Bought = Study.CountTellers(Theft, true);
    Test.TestTrue(TEXT("Money buys the silence of some"), Bought > 0 && Bought < Usual);

    for (const auto& Witness : Study.Crowd) Study.Learn(Witness.Id, Threat->Act, Study.Culprit, Witness.Id);
    Report(TEXT("threatened"));
    const int32 Afraid = Study.CountTellers(Theft);
    Test.TestTrue(TEXT("Threats silence most, but not everybody"), Afraid < Usual / 2);
    Test.TestTrue(TEXT("Murder is harder to keep to oneself"), Study.CountTellers(Murder) > Afraid);

    if (!Study.Gather(MythicTestIdentity::GuardRole())) return false;
    Report(TEXT("officers"));
    Test.TestTrue(TEXT("Hardly any officer looks away"), Study.CountTellers(Theft) > CrowdSize * 9 / 10);

    if (!Study.Gather(MythicTestIdentity::CivilianRole())) return false;
    auto& Graph = *Study.Living.GetSocialGraph();
    for (const auto& Friend : Study.Crowd) Graph.AddOrStrengthenEdge(Friend.Id, Study.Culprit, EMythicSocialRelation::Friend, .5f, Study.Now());
    Report(TEXT("friends"));
    Test.TestEqual(TEXT("Nobody tells on a friend for a theft"), Study.CountTellers(Theft), 0);

    // They live among the people of the victim and serve somebody else.
    if (!Study.Gather(MythicTestIdentity::CivilianRole())) return false;
    FMythicFactionId Guild;
    auto& Factions = *Study.Living.GetFactionDatabase();
    Factions.ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Data) {
        if (Id != Study.Faction && Data.FactionTag != Study.Living.GetRoleCatalog().EnemyFaction) Guild = Id;
    });
    if (!Test.TestTrue(TEXT("There is a guild"), Guild.IsValid())) return false;
    Factions.SetRelationship(Guild, Study.Faction, EMythicFactionRelation::Unfriendly);
    Factions.CommitWrites();
    for (const auto& Member : Study.Crowd) MythicTestIdentity::Edit(Study.Read<FMythicIdentityFragment>(Member)).TrueFaction = Guild;
    Report(TEXT("guild members"));
    return Test.TestEqual(TEXT("Whoever serves another side has no reason to help this one"), Study.CountTellers(Theft), 0);
}

bool ExerciseSilence(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FTestimonyStudy Study(Fixture);
    auto& Justice = *Study.World.GetSubsystemChecked<UMythicJusticeSubsystem>();
    const auto Victim = Study.Spawn(MythicTestIdentity::MerchantRole());
    if (!Test.TestTrue(TEXT("A hundred people and a merchant"), Victim && Study.Gather(MythicTestIdentity::CivilianRole()))) return false;
    Study.Victim = *Victim;
    const FGameplayTag Theft = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    const auto Case = Study.Accuse(Theft);
    const int32 Price = FMath::CeilToInt32(Case.Price * Policy().People.HushShare);
    const FThinker* Greedy = nullptr;
    const FThinker* Honest = nullptr;
    for (const auto& Witness : Study.Crowd) {
        if (!FMythicTestimony::Weigh(Study.Living, Witness.Id, Case).IsWilling()) continue;
        (FMythicTestimony::Weigh(Study.Living, Witness.Id, Case, Price).IsWilling() ? Honest : Greedy) = &Witness;
    }
    if (!Test.TestTrue(TEXT("Somebody who can be bought and somebody who cannot"), Greedy && Honest)) return false;
    const auto Steal = [&](const FThinker& Witness) {
        Fixture.Pawn->SetActorLocation(Study.FindFeet(Witness) + FVector(100., 0., 90.));
        FMythicActionEvent Act;
        Act.ActionTag = Theft;
        Act.PerpetratorId = Study.Culprit;
        Act.SubjectEntityId = Study.Victim.Id;
        Act.VictimFactionOverride = Study.Faction;
        Act.IncidentLocation = Fixture.Pawn->GetActorLocation();
        Act.IncidentId = FGuid::NewGuid();
        Study.Learn(Witness.Id, Theft, Study.Culprit, Study.Victim.Id);
        const FMythicEyewitness Seen{Witness.Id, Study.Faction, false};
        MythicTestIdentity::Witnessed(Study.World, Act, MakeArrayView(&Seen, 1));
    };
    const auto* Hush = Policy().People.Hush.LoadSynchronous();
    auto* Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    FMythicActionStudy Thief(*Fixture.Controller);
    const auto Wait = [&](double Seconds) {
        auto& Clock = *Study.World.GetSubsystemChecked<UMythicClockSubsystem>();
        Clock.Restore(Clock.GetWorldTime() + Seconds, true);
        Justice.Step();
    };
    const auto IsKnown = [&] {
        const auto* Row = Study.Living.GetReputation()->Find(Study.Culprit, Study.Faction);
        return Row && Row->Bounty > 0;
    };

    Test.TestFalse(TEXT("Nobody is paid for having seen nothing"), Thief.Find(Greedy->Id, Hush->ActionTag).IsSet());
    auto& Talk = *Fixture.Player->GetDialogueComponent();
    const auto Greet = [&] { return Talk.TryStartDialogue(Greedy->Id, {}, {}, {}, {}, [] { return INVTEXT("Hello."); }); };
    if (!Test.TestTrue(TEXT("The thief talks with the witness"), Greet())) return false;
    const auto Quoted = [&]() {
        return Talk.GetCurrentNode().Choices.FindByPredicate([&](const auto& Reply) { return Reply.Text.EqualTo(Hush->DisplayName); });
    };
    const auto Original = Talk.GetCurrentNode();
    const int32 Unchanged = Original.Revision;
    Talk.Refresh();
    Test.TestEqual(TEXT("The replies stay while nothing changes"), Talk.GetCurrentNode().Revision, Unchanged);
    Test.TestFalse(TEXT("The witness has nothing to sell yet"), Quoted() != nullptr);
    Steal(*Greedy);
    Talk.Refresh();
    const auto& Changed = Talk.GetCurrentNode();
    Test.TestTrue(TEXT("The price comes up while they talk"), Changed.LineRevision == Original.LineRevision && Quoted() && Quoted()->Price == Price);
    Test.TestTrue(TEXT("The price is visible before the thief can afford it"), Quoted() && !Quoted()->bAvailable);
    TSet<uint32> Keys;
    for (const auto& Choice : Changed.Choices) {
        Test.TestTrue(TEXT("Every reply has its own key"), Choice.FocusKey && !Keys.Contains(Choice.FocusKey));
        Keys.Add(Choice.FocusKey);
        const auto* Old = Original.Choices.FindByPredicate([&](const auto& Other) { return Other.FocusKey == Choice.FocusKey; });
        if (Old) Test.TestTrue(TEXT("A new offer cannot take another reply's place"), Choice.Text.EqualTo(Old->Text) && Choice.Price == Old->Price);
    }
    const auto Kept = Original.Choices.ContainsByPredicate([&](const auto& Choice) { return Keys.Contains(Choice.FocusKey); });
    Test.TestTrue(TEXT("Ordinary replies keep their place when a price appears"), Kept);
    const int32 Fresh = Changed.Revision;
    Talk.ServerPickChoice(0, Unchanged);
    Test.TestTrue(TEXT("An old reply cannot accept the new price"), Fresh != Unchanged && Fresh == Talk.GetCurrentNode().Revision);
    Talk.ServerEndDialogue(Original.Conversation);
    Test.TestFalse(TEXT("Back still closes this conversation after an offer changes"), Talk.IsDialogueActive());
    Test.TestTrue(TEXT("Silence has a price"), Thief.Find(Greedy->Id, Hush->ActionTag).IsSet() && !Thief.Offers(Greedy->Id, Hush));
    if (!Test.TestTrue(TEXT("The witness listens a second time"), Greet())) return false;
    Talk.ServerEndDialogue(Original.Conversation);
    Test.TestTrue(TEXT("A late Back cannot end a new conversation"), Talk.IsDialogueActive());
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, 2 * Price);
    Talk.Refresh();
    Test.TestTrue(TEXT("The same price is now affordable"), Quoted() && Quoted()->bAvailable && Quoted()->Price == Price);
    Talk.ServerEndDialogue(Talk.GetCurrentNode().Conversation);
    if (!Test.TestTrue(TEXT("The witness takes the money"), Thief.Do(Greedy->Id, Hush->ActionTag))) return false;
    Test.TestEqual(TEXT("It costs what it said"), Fixture.Controller->GetCarriedCurrency(), Price);
    Test.TestFalse(TEXT("Nobody is paid twice for the same"), Thief.Find(Greedy->Id, Hush->ActionTag).IsSet());
    Wait(Policy().Law.ReportSeconds + 1.);
    Test.TestFalse(TEXT("The law never hears of it"), IsKnown());

    Steal(*Honest);
    if (!Test.TestTrue(TEXT("An honest witness listens to an offer too"), Thief.Do(Honest->Id, Hush->ActionTag))) return false;
    Test.TestEqual(TEXT("and refuses it"), Fixture.Controller->GetCarriedCurrency(), Price);
    Wait(Policy().Law.ReportSeconds + 1.);
    return Test.TestTrue(TEXT("so the law hears of it"), IsKnown());
}

bool ExerciseGivingUp(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FCrowdStudy Study(Fixture);
    auto& People = *Study.Living.GetPeople();
    const auto Outlaws = Study.Living.GetFactionDatabase()->FindFactionId(Study.Living.GetRoleCatalog().EnemyFaction);
    struct FBeaten {
        FThinker Loser;
        FThinker Winner;
    };
    int32 Column = 0;
    /** People who each stand alone against somebody stronger. */
    const auto Meet = [&](float Health, TFunctionRef<void(const FThinker&, const FThinker&)> Prepare) {
        TArray<FBeaten> Pairs;
        for (int32 I = 0; I < CrowdSize; ++I) {
            const FVector Place(5000. * (I % 10) + 60000. * Column, 5000. * (I / 10), 0.);
            const FVector Other = Place + FVector(150., 0., 0.);
            const auto Loser = Study.Put(MythicTestIdentity::BanditRole(), Outlaws, Place, Other);
            const auto Winner = Study.Put(MythicTestIdentity::SoldierRole(), Study.Faction, Other, Place);
            if (!Loser || !Winner) return Pairs;
            Study.SetHealth(*Loser, Health);
            Study.Read<FMythicNpcFightFragment>(*Loser).Opponent = Winner->Id;
            Study.Read<FMythicNpcFightFragment>(*Loser).RememberHit(Winner->Id, Study.Now(), 1.f, 60.f);
            Study.Read<FMythicNpcFightFragment>(*Winner).Opponent = Loser->Id;
            Study.Read<FMythicNpcAgentFragment>(*Loser).bEngaged = true;
            Prepare(*Loser, *Winner);
            Pairs.Add({*Loser, *Winner});
        }
        ++Column;
        return Pairs;
    };
    const auto CountYields = [&](const TCHAR* Who, const TArray<FBeaten>& Pairs) {
        TArray<FThinker> Losers;
        for (const auto& Pair : Pairs) Losers.Add(Pair.Loser);
        Study.React(Losers);
        int32 Count = 0;
        for (const auto& Pair : Pairs) Count += People.FindTruce(Pair.Loser.Id) != nullptr;
        Test.AddInfo(FString::Printf(TEXT("%s: %d of %d gave up; danger %.2f, mercy %.2f"), Who, Count, Pairs.Num(),
            FMythicWorthRules::FindRisk(Study.Living, Pairs[0].Loser.Id, Pairs[0].Winner.Id), People.FindMercy(Pairs[0].Loser.Id, Pairs[0].Winner.Id, Study.Now())));
        return Count;
    };
    const auto Nothing = [](const FThinker&, const FThinker&) {};
    const int32 Beaten = CountYields(TEXT("beaten"), Meet(.1f, Nothing));
    const int32 Fresh = CountYields(TEXT("unhurt"), Meet(1.f, Nothing));
    const int32 Doomed = CountYields(TEXT("against a cruel winner"), Meet(.1f, [&](const FThinker& Loser, const FThinker& Winner) {
        Study.Learn(Loser.Id, TAG_LIVINGWORLD_ACTION_VIOLENCE_CRUELTY, Winner.Id, Loser.Id);
    }));
    const int32 Hopeful = CountYields(TEXT("against a merciful winner"), Meet(.1f, [&](const FThinker& Loser, const FThinker& Winner) {
        Study.Learn(Loser.Id, TAG_LIVINGWORLD_ACTION_SOCIAL_SPARE, Winner.Id, Loser.Id);
    }));
    const int32 Fanatic = CountYields(TEXT("fanatics"), Meet(.1f, [&](const FThinker& Loser, const FThinker&) {
        Study.SetVent(Loser, EMythicVentChannel::Submit, 0.f);
    }));
    Test.TestTrue(TEXT("Some of the beaten give up and some do not"), Beaten > 0 && Beaten < CrowdSize);
    Test.TestTrue(TEXT("Hardly anybody does unhurt"), Fresh < Beaten / 2);
    Test.TestTrue(TEXT("A name for cruelty costs surrenders, and a name for mercy earns them"), Doomed < Beaten / 2 && Hopeful > Beaten);
    return Test.TestEqual(TEXT("A fanatic never does"), Fanatic, 0);
}

/** Two people of a town come to blows in the middle of its market. */
bool ExerciseBrawl(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FCrowdStudy Study(Fixture);
    const FVector Center(20000., 20000., 0.);
    const auto Bully = Study.Put(MythicTestIdentity::SoldierRole(), Study.Faction, Center, Center + FVector(150., 0., 0.));
    const auto Victim = Study.Put(MythicTestIdentity::MerchantRole(), Study.Faction, Center + FVector(150., 0., 0.), Center);
    if (!Test.TestTrue(TEXT("Two people who fight"), Bully && Victim)) return false;
    TArray<FThinker> Crowd;
    const FRandomStream Places(7);
    auto& Graph = *Study.Living.GetSocialGraph();
    int32 Friends = 0;
    const auto* PickUp = GetDefault<UMythicLootSettings>()->WorldItemPickupAction.LoadSynchronous();
    for (int32 I = 0; I < CrowdSize; ++I) {
        const FVector Place = Center + FVector(Places.FRandRange(300.f, 1400.f), 0., 0.).RotateAngleAxis(Places.FRandRange(0.f, 360.f), FVector::UpVector);
        const auto Bystander = Study.Put(MythicTestIdentity::CivilianRole(), Study.Faction, Place, Center);
        if (!Test.TestTrue(TEXT("A bystander"), Bystander.IsSet())) return false;
        Crowd.Add(*Bystander);
        if (I % 5 != 0) continue;
        ++Friends;
        // Half of them have a weapon, because the game knows no fight without one.
        if (I % 10 == 0) {
            auto* Item = Study.Make(MythicErrandStudy::SwordFile, 1);
            const auto Sword = Item ? Study.Living.GetWorldItems()->Drop(*Item, Study.FindFeet(*Bystander), nullptr) : FMythicEntityId();
            if (Item) Item->Destroy();
            if (!Test.TestTrue(TEXT("A friend with a sword"), FMythicActionStudy(Study.Living, Bystander->Id).Do(Sword, PickUp->ActionTag))) return false;
        }
        Graph.AddOrStrengthenEdge(Bystander->Id, Victim->Id, EMythicSocialRelation::Friend, 1.f, Study.Now());
    }
    const auto Count = [&](const TCHAR* When) {
        TMap<EMythicEncounterMode, int32> Moods;
        for (const auto& Bystander : Crowd) ++Moods.FindOrAdd(Study.Read<FMythicNpcFightFragment>(Bystander).Reaction);
        FString Line;
        for (const auto& [Mood, Number] : Moods) Line.Appendf(TEXT(" %s %d"), *StaticEnum<EMythicEncounterMode>()->GetNameStringByValue(static_cast<int64>(Mood)), Number);
        Test.AddInfo(FString::Printf(TEXT("%s:%s"), When, *Line));
        return Moods;
    };
    // One of them gets a weapon ready each frame.
    for (int32 Frame = 0; Frame < CrowdSize * 2; ++Frame) Fixture.AdvanceTo(Study.Now());
    Study.Decide();
    const auto Quiet = Count(TEXT("before"));
    Test.TestTrue(TEXT("A quiet market leaves people to themselves"), Quiet.FindRef(EMythicEncounterMode::Watch) == 0 && Quiet.FindRef(EMythicEncounterMode::Flee) == 0);
    Study.Attack(*Bully, Victim->Id);
    Study.Decide();
    const auto Loud = Count(TEXT("brawl"));
    const int32 Runs = Loud.FindRef(EMythicEncounterMode::Flee) + Loud.FindRef(EMythicEncounterMode::Avoid);
    const int32 Joins = Loud.FindRef(EMythicEncounterMode::Defend) + Loud.FindRef(EMythicEncounterMode::Contest);
    const int32 Watches = Loud.FindRef(EMythicEncounterMode::Watch);
    int32 Loyal = 0;
    for (int32 I = 0; I < CrowdSize; I += 5) {
        Loyal += Study.Read<FMythicNpcFightFragment>(Crowd[I]).Opponent == Bully->Id;
    }
    Study.React(Crowd);
    const auto* Call = Policy().People.Call.LoadSynchronous();
    int32 FriendCalls = 0, OtherCalls = 0;
    for (int32 I = 0; I < CrowdSize; ++I) {
        const auto& Fight = Study.Read<FMythicNpcFightFragment>(Crowd[I]);
        const bool bCalled = Fight.Ward == Victim->Id && !FMythicActionStudy(Study.Living, Crowd[I].Id).Offers(Bully->Id, Call);
        (I % 5 == 0 ? FriendCalls : OtherCalls) += bCalled;
    }
    Test.AddInfo(FString::Printf(TEXT("%d of %d friends join, %d friends and %d others call"), Loyal, Friends, FriendCalls, OtherCalls));
    Test.TestTrue(TEXT("Some run"), Runs > 0);
    Test.TestTrue(TEXT("Some watch"), Watches > 0);
    return Test.TestTrue(TEXT("Some join, and they are the friends of the victim"), Joins > 0 && Joins == Loyal && Loyal < Friends);
}

/** Guards who are attacked, each in a place of their own. */
bool ExerciseGuards(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FCrowdStudy Study(Fixture);
    const auto Outlaws = Study.Living.GetFactionDatabase()->FindFactionId(Study.Living.GetRoleCatalog().EnemyFaction);
    const auto* Call = Policy().People.Call.LoadSynchronous();
    struct FPost {
        FThinker Guard;
        FThinker Foe;
    };
    TArray<FPost> Posts;
    const FRandomStream Luck(260);
    for (int32 I = 0; I < CrowdSize; ++I) {
        const FVector Place(8000. * (I % 10), 8000. * (I / 10), 0.);
        const auto Guard = Study.Put(MythicTestIdentity::GuardRole(), Study.Faction, Place, Place + FVector(1., 0., 0.));
        if (!Test.TestTrue(TEXT("A guard"), Guard.IsSet())) return false;
        TOptional<FThinker> Foe;
        for (int32 Number = 0; Number <= I % 3; ++Number) {
            Foe = Study.Put(MythicTestIdentity::BanditRole(), Outlaws, Place + FVector(200., 150. * Number, 0.), Place);
            if (!Test.TestTrue(TEXT("A bandit"), Foe.IsSet())) return false;
            Study.Attack(*Foe, Guard->Id);
            Study.Read<FMythicNpcFightFragment>(*Guard).RememberHit(Foe->Id, Study.Now(), 1.f, 60.f);
        }
        Study.SetHealth(*Guard, Luck.FRandRange(.1f, 1.f));
        Posts.Add({*Guard, *Foe});
    }
    Study.Decide();
    TArray<FThinker> Guards;
    for (const auto& Post : Posts) Guards.Add(Post.Guard);
    Study.React(Guards);
    int32 Holds = 0, FallsBack = 0, Calls = 0, Yields = 0;
    for (const auto& Post : Posts) {
        const auto Mood = Study.Read<FMythicNpcFightFragment>(Post.Guard).Reaction;
        const bool bCalled = !FMythicActionStudy(Study.Living, Post.Guard.Id).Offers(Post.Foe.Id, Call) && !Study.Living.GetPeople()->FindTruce(Post.Guard.Id);
        const bool bRuns = Mood == EMythicEncounterMode::Flee || Mood == EMythicEncounterMode::Avoid;
        Yields += Study.Living.GetPeople()->FindTruce(Post.Guard.Id) != nullptr;
        Calls += bCalled;
        FallsBack += bRuns;
        Holds += Mood == EMythicEncounterMode::Defend || Mood == EMythicEncounterMode::Contest;
    }
    Test.AddInfo(FString::Printf(TEXT("guards: %d hold, %d fall back, %d call, %d give up"), Holds, FallsBack, Calls, Yields));
    const auto Reasons = Study.Brain.ExplainErrands(Posts[0].Guard.Id);
    if (Test.TestFalse(TEXT("A designer can read why"), Reasons.IsEmpty())) Test.AddInfo(FString::Join(Reasons, TEXT("; ")));
    Test.TestTrue(TEXT("Some hold their ground"), Holds > 0);
    Test.TestTrue(TEXT("Some fall back"), FallsBack > 0);
    return Test.TestTrue(TEXT("Some raise the alarm, and not all of them"), Calls > 0 && Calls < CrowdSize);
}

/** Somebody gives up, and what both sides do with it. */
bool ExerciseTruce(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FCrowdStudy Study(Fixture);
    auto& People = *Study.Living.GetPeople();
    const auto& Rules = Policy().People;
    const auto Outlaws = Study.Living.GetFactionDatabase()->FindFactionId(Study.Living.GetRoleCatalog().EnemyFaction);
    const auto* Yield = Rules.Yield.LoadSynchronous();
    const auto* Spare = Rules.Spare.LoadSynchronous();
    const auto* Rob = Rules.Rob.LoadSynchronous();
    auto* Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    if (!Test.TestTrue(TEXT("The actions of a surrender"), Yield && Spare && Rob && Coin)) return false;
    struct FPair {
        FMythicEntityId Loser;
        FMythicEntityId Winner;
        FMassEntityHandle Body;
    };
    int32 Meetings = 0;
    const auto Meet = [&]() -> TOptional<FPair> {
        const FVector Place(5000. * Meetings++, 0., 0.);
        const FVector Other = Place + FVector(150., 0., 0.);
        const auto Loser = Study.Put(MythicTestIdentity::BanditRole(), Outlaws, Place, Other);
        const auto Winner = Study.Put(MythicTestIdentity::SoldierRole(), Study.Faction, Other, Place);
        if (!Loser || !Winner) return {};
        Study.Attack(*Loser, Winner->Id);
        Study.Attack(*Winner, Loser->Id);
        return FPair{Loser->Id, Winner->Id, Loser->Entity};
    };
    const auto Beat = [&]() -> TOptional<FPair> {
        const auto Pair = Meet();
        if (!Pair || !FMythicActionStudy(Study.Living, Pair->Loser).Do(Pair->Winner, Yield->ActionTag)) return {};
        return Pair;
    };
    const auto Wait = [&](double Seconds) {
        auto& Clock = *Study.World.GetSubsystemChecked<UMythicClockSubsystem>();
        Clock.Restore(Clock.GetWorldTime() + Seconds, true);
        People.ReadTruces(Study.Now());
    };
    const auto Trust = [&](const FPair& Pair) { return People.FindMercy(Pair.Loser, Pair.Winner, Study.Now()); };

    const auto Betrayed = Beat();
    if (!Test.TestTrue(TEXT("Somebody gives up"), Betrayed && People.IsHeld(Betrayed->Loser))) return false;
    Test.TestTrue(TEXT("The winner decides what comes of it"), FMythicActionStudy(Study.Living, Betrayed->Winner).Offers(Betrayed->Loser, Spare));
    People.NoteBlow(Betrayed->Winner, Betrayed->Loser);
    Test.TestTrue(TEXT("A blow that was already on its way is no cruelty"), People.IsHeld(Betrayed->Loser) && Trust(*Betrayed) == Rules.ExpectedMercy);
    Wait(Rules.GraceSeconds + .1);
    People.NoteBlow(Betrayed->Winner, Betrayed->Loser);
    Test.TestTrue(TEXT("The next one is, and nobody forgets it"), !People.FindTruce(Betrayed->Loser) && Trust(*Betrayed) < Rules.ExpectedMercy);

    const auto Spared = Beat();
    if (!Test.TestTrue(TEXT("Somebody is let go"), Spared
        && FMythicActionStudy(Study.Living, Spared->Winner).Do(Spared->Loser, Spare->ActionTag))) return false;
    Test.TestTrue(TEXT("They remember the mercy and are left alone"), Trust(*Spared) > Rules.ExpectedMercy
        && People.FindTruce(Spared->Loser) && !People.IsHeld(Spared->Loser));
    Wait(Rules.TruceSeconds + 1.);
    Test.TestTrue(TEXT("for a while"), People.FindTruce(Spared->Loser) == nullptr);

    const auto Liar = Beat();
    if (!Test.TestTrue(TEXT("Somebody only pretends"), Liar.IsSet())) return false;
    Wait(Rules.GraceSeconds + .1);
    People.NoteBlow(Liar->Loser, Liar->Winner);
    const auto* Broken = People.FindTruce(Liar->Loser);
    Test.TestTrue(TEXT("Whoever strikes again has broken their word"), Broken && Broken->bBroken && !People.IsHeld(Liar->Loser));
    People.NoteBlow(Liar->Winner, Liar->Loser);
    Test.TestTrue(TEXT("and can be struck without cruelty"), Trust(*Liar) == Rules.ExpectedMercy);

    const auto Robbed = Beat();
    if (!Test.TestTrue(TEXT("Somebody with coins gives up"), Robbed.IsSet())) return false;
    const auto Purse = [&](const FMythicEntityId& Who) {
        return FMythicVendorPricing::CountCoins(*FMythicParticipant::Find(Study.World, Who), *Coin);
    };
    constexpr int32 Coins = 11;
    FMythicParticipant::Find(Study.World, Robbed->Loser)->Earn(*Coin, Coins);
    const int32 Share = FMath::CeilToInt32(Coins * Rules.RobShare);
    FMythicActionStudy Robber(Study.Living, Robbed->Winner);
    Test.TestTrue(TEXT("The winner can take a part of them"), Robber.Do(Robbed->Loser, Rob->ActionTag)
        && Purse(Robbed->Winner) == Share && Purse(Robbed->Loser) == Coins - Share);
    Test.TestFalse(TEXT("but only once"), Robber.Offers(Robbed->Loser, Rob));

    const auto Stubborn = Meet(), Torn = Meet();
    if (!Test.TestTrue(TEXT("Two who have had enough"), Stubborn && Torn)) return false;
    for (const auto* Pair : {&*Stubborn, &*Torn}) {
        const FThinker Loser{Pair->Body, Pair->Loser};
        auto& Fight = Study.Read<FMythicNpcFightFragment>(Loser);
        Fight.Forgive(Pair->Winner);
        Fight.Opponent.Reset();
        Fight.RememberHit(Pair->Winner, Study.Now(), 1.f, 60.f);
        Study.SetHealth(Loser, .1f);
    }
    const auto IsBusy = [&](const FPair& Pair) {
        const auto& Agent = Study.Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Pair.Body);
        return Agent.bEngaged || Agent.bEscaping;
    };
    Study.Run(*Study.Grid);
    Study.World.GetSubsystemChecked<UMythicClockSubsystem>()->Restore(Study.Now() + 1.);
    for (int32 Update = 0; Update < 2; ++Update) {
        Study.Run(*Study.Fights);
        FMythicNpcTestWorld::FinishSightLines(Study.World);
    }
    Test.TestFalse(TEXT("They have chosen and not begun"), IsBusy(*Stubborn) || IsBusy(*Torn));
    Test.TestTrue(TEXT("One of them gives up at that moment"), FMythicActionStudy(Study.Living, Torn->Loser).Do(Torn->Winner, Yield->ActionTag));
    Study.Run(*Study.Fights);
    Test.TestTrue(TEXT("The other one runs"), IsBusy(*Stubborn));
    Test.TestFalse(TEXT("Whoever gave up stays where they are"), IsBusy(*Torn));

    const auto Ignored = Beat();
    if (!Test.TestTrue(TEXT("Somebody gives up in vain"), Ignored.IsSet())) return false;
    Wait(Rules.HoldSeconds + .1);
    return Test.TestTrue(TEXT("Nobody waits forever for an answer"), !People.IsHeld(Ignored->Loser) && People.FindTruce(Ignored->Loser));
}

/** A witness who wants to tell looks for somebody to tell it to. */
bool ExerciseReport(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FTestimonyStudy Study(Fixture);
    const FVector Center(20000., 20000., 0.);
    const FVector Post = Center + FVector(900., 0., 0.);
    const auto Witness = Study.PutTeller(MythicTestIdentity::CivilianRole(), Center, Post);
    const auto Officer = Study.PutTeller(MythicTestIdentity::GuardRole(), Post, Center);
    if (!Test.TestTrue(TEXT("A witness and an officer"), Witness && Officer)) return false;
    FMythicActionEvent Act;
    Act.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    Act.PerpetratorId = Study.Culprit;
    Act.VictimFactionOverride = Study.Faction;
    Act.IncidentLocation = Center;
    Act.IncidentId = FGuid::NewGuid();
    Study.Learn(Witness->Id, Act.ActionTag, Study.Culprit, {});
    const FMythicEyewitness Seen{Witness->Id, Study.Faction, false};
    MythicTestIdentity::Witnessed(Study.World, Act, MakeArrayView(&Seen, 1));
    auto& Justice = *Study.World.GetSubsystemChecked<UMythicJusticeSubsystem>();
    const auto IsKnown = [&] {
        const auto* Row = Study.Living.GetReputation()->Find(Study.Culprit, Study.Faction);
        return Row && Row->Bounty > 0;
    };
    Justice.Step();
    Test.TestFalse(TEXT("The law knows nothing yet"), IsKnown());
    const double Began = Study.Now();
    for (int32 Second = 0; Second < 20 && !IsKnown(); ++Second) {
        Study.Live(1.);
        Justice.Step();
    }
    if (!IsKnown()) {
        for (const auto& Line : Study.Brain.ExplainErrands(Witness->Id)) Test.AddInfo(Line);
    }
    return Test.TestTrue(TEXT("The witness goes to the officer, and the law knows long before a rumor would reach it"),
        IsKnown() && Study.Now() - Began < Policy().Law.ReportSeconds / 10.);
}

/** People finish what they start unless something better comes up. */
bool ExerciseCommitment(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FTestimonyStudy Study(Fixture);
    const FVector Center(20000., 20000., 0.);
    const auto Officer = Study.PutTeller(MythicTestIdentity::GuardRole(), Center, Center + FVector(0., 900., 0.));
    const auto Walker = Study.PutTeller(MythicTestIdentity::CivilianRole(), Center + FVector(0., 900., 0.), Center);
    if (!Test.TestTrue(TEXT("Somebody and an officer"), Officer && Walker)) return false;
    // Coins tempt them, so that somebody without a use for a sword wants it too.
    Study.Tuning.TemptingCoins = 1.f;
    Study.Tuning.WearWeight = .5f;
    Study.Tuning.SearchSeconds = 1.f;
    const auto Sword = Study.Drop(MythicErrandStudy::SwordFile, 1, FVector(600., 900., 0.));
    const auto& Actions = *Study.Living.GetWorldActions();
    const auto Wait = [&](double Seconds) { Study.Live(Seconds, [](const FThinker&) { return false; }); };
    const auto Goes = [&](const FMythicEntityId& Where) {
        const auto* Claim = Actions.FindClaim(Walker->Id);
        return Claim && *Claim == Where;
    };
    const auto Hurries = [&] { return Study.Read<FMythicNpcAgentFragment>(*Walker).bHurries; };
    Wait(3.);
    if (!Test.TestTrue(TEXT("They are on the way to something"), Goes(Sword))) {
        Test.AddInfo(FString::Join(Study.Brain.ExplainErrands(Walker->Id), TEXT("; ")));
        return false;
    }
    Test.TestFalse(TEXT("and take their time"), Hurries());
    const auto See = [&](FGameplayTag Deed) {
        FMythicActionEvent Act;
        Act.ActionTag = Deed;
        Act.PerpetratorId = Study.Culprit;
        Act.VictimFactionOverride = Study.Faction;
        Act.ViolenceDisposition = EMythicViolenceDisposition::Unlawful;
        Act.IncidentLocation = Study.FindFeet(*Walker);
        Act.IncidentId = FGuid::NewGuid();
        Study.Learn(Walker->Id, Deed, Study.Culprit, {});
        const FMythicEyewitness Seen{Walker->Id, Study.Faction, false};
        MythicTestIdentity::Witnessed(Study.World, Act, MakeArrayView(&Seen, 1));
        Study.Brain.LookInto(Walker->Entity, Walker->Id, Study.Now());
        Wait(2.);
    };
    See(TAG_LIVINGWORLD_ACTION_THEFT_STEAL);
    Test.TestTrue(TEXT("They would tell on a thief, but it can wait"), Goes(Sword));
    See(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL);
    Test.AddInfo(Study.Brain.DescribeErrand(Walker->Id));
    return Test.TestTrue(TEXT("A murder cannot, so they run"), Goes(Officer->Id) && Hurries());
}

/** What words leave behind. */
bool ExerciseWords(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FCrowdStudy Study(Fixture);
    auto& Minds = *Study.Living.GetMinds();
    const auto& Graph = *Study.Living.GetSocialGraph();
    const auto Speaker = Fixture.Player->GetPersistentEntityId();
    FMythicActionStudy Voice(*Fixture.Controller);
    int32 Place = 0;
    for (const auto& Row : Policy().Approaches) {
        const FString Name = Row.Act.ToString();
        const FVector Spot(5000. * Place++, 0., 0.);
        const auto Listener = Study.Put(MythicTestIdentity::CivilianRole(), Study.Faction, Spot, Spot + FVector(100., 0., 0.));
        if (!Test.TestTrue(TEXT("A listener"), Listener.IsSet())) return false;
        // Somebody calm, who answers with words.
        Study.SetVent(*Listener, EMythicVentChannel::Fight, 0.f);
        Study.SetVent(*Listener, EMythicVentChannel::Enforce, 0.f);
        Fixture.Pawn->SetActorLocation(Study.FindFeet(*Listener) + FVector(100., 0., 90.));
        const auto Say = [&] {
            FMythicFeelings Sorrow;
            Sorrow[EMythicPressureChannel::Grief] = 2.f;
            if (Row.Comforts > 0.f) Minds.Feel(Listener->Id, Sorrow, Study.Now());
            return Voice.Do(Listener->Id, Row.Action.LoadSynchronous()->ActionTag);
        };
        const auto Feels = [&] {
            const auto* Tie = Graph.FindEdge(Listener->Id, Speaker);
            return Tie ? Policy().BondRegard(Graph, *Tie, Study.Now()) : 0.f;
        };
        const auto Tie = [&] {
            const auto* Edge = Graph.FindEdge(Listener->Id, Speaker);
            return Edge ? Edge->Strength : 0.f;
        };
        const float Sign = Row.FindHarm() > 0.f ? -1.f : 1.f;
        if (!Test.TestTrue(Name + TEXT(" can be said"), Say())) continue;
        const float Once = Tie();
        Test.AddInfo(FString::Printf(TEXT("%s leaves %.2f"), *Name, Feels()));
        Test.TestEqual(Name + TEXT(" leaves as much as its row says"), Once, Row.Bonds, .01f);
        Test.TestTrue(Name + TEXT(" makes a friend or an enemy"), Feels() * Sign > 0.f);
        Test.TestTrue(Name + TEXT(" is not enough for a feud or a friendship for life"), Row.Bonds <= .5f);
        Say();
        Test.TestTrue(Name + TEXT(" counts once while it is news"), Tie() <= Once + UE_KINDA_SMALL_NUMBER);
        auto& Clock = *Study.World.GetSubsystemChecked<UMythicClockSubsystem>();
        const auto IsNews = [&] {
            const auto* Mind = Minds.Find(Listener->Id);
            return Mind && Mind->Beliefs.ContainsByPredicate([&](const auto& Fact) { return Fact.EventTag == Row.Act && Fact.IsNews(Study.Now()); });
        };
        for (int32 Day = 0; Day < 100 && IsNews(); ++Day) Clock.Restore(Clock.GetWorldTime() + GetDefault<UMythicClockSettings>()->DayLengthSeconds, true);
        Test.TestFalse(Name + TEXT(" is old news one day"), IsNews());
        const float Left = FMath::Abs(Feels());
        Say();
        Test.TestTrue(Name + TEXT(" counts again after that"), FMath::Abs(Feels()) > Left);
    }
    return !Test.HasAnyErrors();
}

/** A threat makes people want to leave and strict ones call for officers, but not over an insult and not before they have listened. */
bool ArmPlayer(FMythicNpcTestWorld& Fixture) {
    auto& Inventory = *Fixture.Player->GetEquipmentInventory();
    FMythicCreateItemRequest Request;
    Request.OwningActor = Fixture.Controller;
    for (const auto& Path : Fixture.Living->GetRoleCatalog().ItemAssets) {
        Request.ItemDefinition = Cast<UItemDefinition>(Path.ResolveObject());
        if (!Request.ItemDefinition || !Request.ItemDefinition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)
            || !UItemDefinition::GetFragment<UAttackFragment>(Request.ItemDefinition)) continue;
        const auto Weapon = Fixture.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
        if (!Weapon.IsSuccess()) return false;
        const int32 Slot = MythicNpcPossessionTests::FindSlot(Inventory, *Weapon.Item, EMythicInventorySlotDomain::Equipment);
        return Slot != INDEX_NONE && Inventory.TryTransferToSlot(Weapon.Item.Get(), Slot);
    }
    return false;
}

bool ExerciseThreat(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FCrowdStudy Study(Fixture);
    const auto& Rules = Policy();
    const FMythicApproach* Threat = nullptr;
    const FMythicApproach* Insult = nullptr;
    for (const auto& Row : Rules.Approaches) {
        if (Row.FindHarm() > 0.f) (Rules.FindCrimeFor(Row.Act) ? Threat : Insult) = &Row;
    }
    if (!Test.TestTrue(TEXT("Words that the law forbids and words that it does not"), Threat && Insult)) return false;
    FMythicActionStudy Voice(*Fixture.Controller);
    const auto Speaker = Fixture.Player->GetPersistentEntityId();
    const auto Say = [&](const FThinker& Npc, const FMythicApproach& Row) {
        Fixture.Pawn->SetActorLocation(Study.FindFeet(Npc) + FVector(100., 0., 90.));
        return Voice.Do(Npc.Id, Row.Action.LoadSynchronous()->ActionTag) ? Study.Living.GetPeople()->TakeAnswer(Npc.Id, Speaker) : TOptional<FMythicSaid>();
    };
    const auto FindListener = [&](FGameplayTag Role, TFunctionRef<bool(float, float)> Suits) -> TOptional<FThinker> {
        for (int32 Try = 0; Try < 200; ++Try) {
            const FVector Spot(5000. * Try, 0., 0.);
            const auto Npc = Study.Put(Role, Study.Faction, Spot, Spot + FVector(100., 0., 0.));
            if (!Npc) return {};
            const auto Person = FMythicNPCGenerator::FindPersonality(Study.Living, Npc->Id);
            if (Suits(Person.VentWeights[static_cast<int32>(EMythicVentChannel::Fight)],
                Person.VentWeights[static_cast<int32>(EMythicVentChannel::Enforce)])) return Npc;
        }
        return {};
    };
    const float Calm = FMath::Min(Threat->AngerFrom, Insult->AngerFrom);
    const auto Strict = FindListener(MythicTestIdentity::GuardRole(), [&](float Temper, float Strictness) {
        return Temper < Calm && Strictness >= FMath::Max(Temper, Rules.People.CallFrom);
    });
    const auto Meek = FindListener(MythicTestIdentity::CivilianRole(), [&](float Temper, float Strictness) {
        return Temper < Calm && Strictness < Rules.People.CallFrom;
    });
    if (!Test.TestTrue(TEXT("Somebody strict and somebody meek"), Strict && Meek)) return false;

    const auto Insulted = Say(*Strict, *Insult);
    Test.TestTrue(TEXT("Nobody calls for officers over an insult"), Insulted && !Insulted->bLeaves);
    const auto Threatened = Say(*Strict, *Threat);
    Test.TestTrue(TEXT("A strict person calls for them over a threat"), Threatened && Threatened->bLeaves && Threatened->Line.EqualTo(Rules.People.Calls));

    auto& Agent = Study.Read<FMythicNpcAgentFragment>(*Meek);
    const auto Answer = Say(*Meek, *Threat);
    if (!Test.TestTrue(TEXT("A meek person stays in the talk"), Answer && !Answer->bLeaves)) return false;
    const auto Decide = [&] {
        auto& Clock = *Study.World.GetSubsystemChecked<UMythicClockSubsystem>();
        Clock.Restore(Clock.GetWorldTime() + 1.);
        for (int32 Update = 0; Update < 3; ++Update) {
            Study.Run(*Study.Fights);
            FMythicNpcTestWorld::FinishSightLines(Study.World);
        }
    };
    // Somebody timid and wounded runs from an armed player who struck them before.
    if (!Test.TestTrue(TEXT("The player holds a weapon"), ArmPlayer(Fixture))) return false;
    Study.Read<FMythicNpcFightFragment>(*Meek).RememberHit(Speaker, Study.Now(), 1.f, 60.f);
    Study.SetVent(*Meek, EMythicVentChannel::Fight, 0.f);
    Study.SetVent(*Meek, EMythicVentChannel::Flee, 1.f);
    Study.SetHealth(*Meek, .2f);
    Study.Run(*Study.Grid);
    Agent.bConversing = true;
    Decide();
    Test.TestFalse(TEXT("They hear the speaker out"), Agent.bEscaping);
    Agent.bConversing = false;
    Decide();
    return Test.TestTrue(TEXT("and leave once the talk is over"), Agent.bEscaping);
}

/** One person looks into a noise, and everybody can answer a call. */
bool ExerciseCall(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FCrowdStudy Study(Fixture);
    auto& Signs = *Study.Living.GetSigns();
    const auto& Actions = *Study.Living.GetWorldActions();
    constexpr int32 Guards = 3;
    const auto CountGoing = [&](FGameplayTag What, const FVector& Spot, int32& Running) {
        TArray<FThinker> Watch;
        for (int32 I = 0; I < Guards; ++I) {
            const auto Guard = Study.Put(MythicTestIdentity::GuardRole(), Study.Faction, Spot + FVector(1500., 300. * I, 0.), Spot);
            if (!Guard) return 0;
            Study.SetVent(*Guard, EMythicVentChannel::Enforce, .8f);
            Watch.Add(*Guard);
        }
        for (const auto& Guard : Watch) Signs.Notice(Study.Manager, Guard.Entity, Guard.Id, MythicTestIdentity::MakePerson(5), What, Spot);
        Study.Live(5., [](const FThinker&) { return false; });
        int32 Going = 0;
        for (const auto& Guard : Watch) {
            const auto* Goal = Actions.FindClaim(Guard.Id);
            if (!Goal || !Signs.Find(*Goal)) continue;
            ++Going;
            Running += Study.Read<FMythicNpcAgentFragment>(Guard).bHurries;
        }
        return Going;
    };
    int32 Walkers = 0, Runners = 0;
    Test.TestEqual(TEXT("One guard looks into a noise"), CountGoing(TAG_Sign_Noise_Door, FVector(20000., 20000., 0.), Walkers), 1);
    Test.TestEqual(TEXT("without any hurry"), Walkers, 0);
    Test.TestEqual(TEXT("All of them answer a call for help"), CountGoing(TAG_Sign_Noise_Shout, FVector(60000., 20000., 0.), Runners), Guards);
    return Test.TestEqual(TEXT("and run"), Runners, Guards);
}

/** What a hundred winners do with somebody who gave up. */
bool ExerciseWinners(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FCrowdStudy Study(Fixture);
    auto& People = *Study.Living.GetPeople();
    auto* Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    const auto* Yield = Policy().People.Yield.LoadSynchronous();
    const auto Outlaws = Study.Living.GetFactionDatabase()->FindFactionId(Study.Living.GetRoleCatalog().EnemyFaction);
    // What a new character carries.
    constexpr int32 Coins = 175;
    int32 Column = 0;
    struct FCount {
        int32 Robs = 0;
        int32 Spares = 0;
    };
    const auto Judge = [&](const TCHAR* Who, FGameplayTag Role, FMythicFactionId Side, FGameplayTag Beaten, FMythicFactionId Other, int32 Purse) {
        TArray<FThinker> Winners, Losers;
        FCount Count;
        for (int32 I = 0; I < CrowdSize; ++I) {
            const FVector Place(5000. * (I % 10) + 60000. * Column, 5000. * (I / 10), 0.);
            const auto Winner = Study.Put(Role, Side, Place, Place + FVector(150., 0., 0.));
            const auto Loser = Study.Put(Beaten, Other, Place + FVector(150., 0., 0.), Place);
            if (!Winner || !Loser) return Count;
            if (Purse) FMythicParticipant::Find(Study.World, Loser->Id)->Earn(*Coin, Purse);
            // They are at work, which counts for a lot on any other occasion.
            Study.Read<FMythicScheduleFragment>(*Winner).Phase = EMythicSchedulePhase::Work;
            auto& Routine = Study.Read<FMythicSocialFragment>(*Winner).Intention;
            Routine.Type = EMythicDesireType::FollowSchedule;
            Routine.Utility = UMythicDecisionSettings::Get().Utility.RoutineCeiling;
            Routine.Expires = Study.Now() + 3600.;
            Study.Attack(*Winner, Loser->Id);
            Study.Attack(*Loser, Winner->Id);
            if (!FMythicActionStudy(Study.Living, Loser->Id).Do(Winner->Id, Yield->ActionTag)) return Count;
            Winners.Add(*Winner);
            Losers.Add(*Loser);
        }
        ++Column;
        Study.React(Winners);
        for (const auto& Loser : Losers) {
            const bool bPoorer = FMythicVendorPricing::CountCoins(*FMythicParticipant::Find(Study.World, Loser.Id), *Coin) < Purse;
            Count.Robs += bPoorer;
            Count.Spares += !bPoorer && !People.IsHeld(Loser.Id);
        }
        Test.AddInfo(FString::Printf(TEXT("%s: %d rob, %d let go, %d wait"), Who, Count.Robs, Count.Spares, CrowdSize - Count.Robs - Count.Spares));
        return Count;
    };
    auto& Factions = *Study.Living.GetFactionDatabase();
    Factions.SetRelationship(Outlaws, Study.Faction, EMythicFactionRelation::Hostile);
    Factions.CommitWrites();
    const auto Bandits = Judge(TEXT("bandits and a full purse"), MythicTestIdentity::BanditRole(), Outlaws, MythicTestIdentity::CivilianRole(), Study.Faction, Coins);
    const auto Poor = Judge(TEXT("bandits and an empty purse"), MythicTestIdentity::BanditRole(), Outlaws, MythicTestIdentity::CivilianRole(), Study.Faction, 0);
    const auto Guards = Judge(TEXT("guards and a full purse"), MythicTestIdentity::GuardRole(), Study.Faction, MythicTestIdentity::BanditRole(), Outlaws, Coins);
    Test.TestTrue(TEXT("Most bandits rob, and some have a heart"), Bandits.Robs > CrowdSize / 2 && Bandits.Spares > 0);
    Test.TestEqual(TEXT("Nobody robs empty pockets"), Poor.Robs, 0);
    return Test.TestTrue(TEXT("Guards rob less than bandits"), Guards.Robs < Bandits.Robs / 2);
}

/** Nobody needs a scene for a wolf in the village either. */
bool ExerciseWolf(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FCrowdStudy Study(Fixture);
    const FVector Center(20000., 20000., 0.);
    const auto Victim = Study.Put(MythicTestIdentity::CivilianRole(), Study.Faction, Center, Center + FVector(300., 0., 0.));
    const auto Wolf = Fixture.PlaceWild(TEXT("Npc.Kind.Wolf"), Center + FVector(300., 0., 0.));
    if (!Test.TestTrue(TEXT("A wolf and somebody without a weapon"), Victim && Wolf.IsSet())) return false;
    const auto WolfId = Study.Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Wolf).GetEntityId();
    Study.SetVent(*Victim, EMythicVentChannel::Fight, .1f);
    Study.SetVent(*Victim, EMythicVentChannel::Rally, .8f);
    Study.Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Wolf).Opponent = Victim->Id;
    Study.Read<FMythicNpcFightFragment>(*Victim).RememberHit(WolfId, Study.Now(), 1.f, 60.f);
    Study.Decide();
    const auto* Call = Policy().People.Call.LoadSynchronous();
    FMythicActionStudy Voice(Study.Living, Victim->Id);
    Test.TestFalse(TEXT("Nobody gives up to a wolf"), Voice.Find(WolfId, Policy().People.Yield.LoadSynchronous()->ActionTag).IsSet());
    if (!Test.TestTrue(TEXT("They can call for help"), Voice.Offers(WolfId, Call))) return false;
    Study.React(MakeArrayView(&*Victim, 1));
    return Test.TestFalse(TEXT("and they do"), Voice.Offers(WolfId, Call));
}

/** A body is food for whoever hunts its kind, until nothing is left. */
bool ExerciseScavengers(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    FCrowdStudy Study(Fixture);
    const auto& Config = FMythicCorpseConfig::Get();
    const auto Feed = Config.FeedAction.LoadSynchronous()->ActionTag;
    const auto Skin = Config.SkinAction.LoadSynchronous()->ActionTag;
    const FVector Center(20000., 20000., 0.);
    const auto Butcher = Study.Put(MythicTestIdentity::CivilianRole(), Study.Faction, Center, Center + FVector(100., 0., 0.));
    const auto Wolf = Fixture.PlaceWild(TEXT("Npc.Kind.Wolf"), Center + FVector(0., 100., 0.));
    if (!Test.TestTrue(TEXT("A wolf and a butcher"), Butcher && Wolf.IsSet())) return false;
    const auto WolfId = Study.Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Wolf).GetEntityId();
    const FThinker Hunter{Wolf, WolfId};
    Study.Living.MassCombat().Feed(Study.Manager, {Wolf, WolfId}, 0.f, 0.f, 0.f);
    const auto Lay = [&] { return Fixture.LayBody(Fixture.PlaceWild(TEXT("Npc.Kind.Deer"), Center + FVector(100., 0., 0.))); };
    FMythicActionStudy Scavenger(Study.Living, WolfId);
    FMythicActionStudy Knife(Study.Living, Butcher->Id);
    const auto Hides = [&](const FMythicEntityId& Body) {
        auto* Goods = Knife.Do(Body, Skin) ? Study.Living.GetStorage()->Open(Body) : nullptr;
        int32 Units = 0;
        for (int32 Slot = 0; Goods && Slot < Goods->GetNumSlots(); ++Slot) {
            if (const auto* Hide = Goods->GetItem(Slot)) Units += Hide->GetStacks();
        }
        if (Goods) Goods->PutAwayIfUnused();
        return Units;
    };

    const auto Whole = Lay(), Bitten = Lay(), Eaten = Lay();
    if (!Test.TestTrue(TEXT("Three dead deer"), Whole.IsValid() && Bitten.IsValid() && Eaten.IsValid())) return false;
    Test.TestFalse(TEXT("People do not eat them raw"), Knife.Find(Eaten, Feed).IsSet());
    Study.SetHunger(Hunter, .9f);
    if (!Test.TestTrue(TEXT("The wolf eats"), Scavenger.Do(Bitten, Feed))) return false;
    Test.TestTrue(TEXT("and is less hungry"), Study.FindHunger(Hunter) < .9f);
    int32 Meals = 0;
    for (; Meals < 50 && Scavenger.Find(Eaten, Feed); ++Meals) {
        Study.SetHunger(Hunter, .9f);
        if (!Scavenger.Do(Eaten, Feed)) break;
    }
    Test.TestTrue(TEXT("A deer feeds a wolf a few times and not forever"), Meals > 0 && Meals < 10);
    const int32 Most = Hides(Whole), Fewer = Hides(Bitten);
    Test.AddInfo(FString::Printf(TEXT("meals %d, hides %d and %d"), Meals, Most, Fewer));
    Test.TestTrue(TEXT("What was eaten is missing from the hide"), Most > 0 && Fewer < Most);
    return Test.TestEqual(TEXT("Nothing is left to skin on bare bones"), Hides(Eaten), 0);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOpenActsTest, "Mythic.LivingWorld.People.ActsNameNobody",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOpenActsTest::RunTest(const FString&) {
    const FString Actions = CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag().RequestDirectParent().RequestDirectParent().ToString() + TEXT(".");
    const FString Reasons = CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag().RequestDirectParent().ToString();
    const FString Named[] = {TAG_NPC_ROLE.GetTag().ToString() + TEXT("."), TAG_NPC_KIND.GetTag().ToString() + TEXT("."), TEXT("Faction."), TEXT("Settlement.")};
    const auto Read = [](const UStruct& Type, const void* Values) {
        FString Text;
        for (TFieldIterator<FProperty> Property(&Type); Property; ++Property) Property->ExportText_InContainer(0, Text, Values, nullptr, nullptr, PPF_None);
        return Text;
    };
    const auto Check = [&](const FString& Who, const FString& Text) {
        for (const auto& Name : Named) TestFalse(FString::Printf(TEXT("%s is for everybody and does not name %s"), *Who, *Name), Text.Contains(Name));
    };

    const auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByClass(UMythicContextActionDefinition::StaticClass()->GetClassPathName(), Assets);
    TestTrue(TEXT("The game has actions"), Assets.Num() > 0);
    for (const auto& Asset : Assets) {
        const auto* Action = Cast<UMythicContextActionDefinition>(Asset.GetAsset());
        if (!TestNotNull(TEXT("An action loads"), Action)) continue;
        const FString Text = Read(*Action->GetClass(), Action).Replace(*Reasons, TEXT("")).Replace(*Action->ActionTag.ToString(), TEXT(""));
        Check(Action->GetName(), Text);
        TestFalse(FString::Printf(TEXT("%s does not name another action"), *Action->GetName()), Text.Contains(Actions));
    }
    for (const auto& Row : Policy().Approaches) Check(Row.Act.ToString(), Read(*FMythicApproach::StaticStruct(), &Row));
    Check(TEXT("Giving up and calling"), Read(*FMythicPeopleTuning::StaticStruct(), &Policy().People));
    Check(TEXT("Telling the law"), Read(*FMythicTestimonyTuning::StaticStruct(), &Policy().Testimony));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTestimonyTest, "Mythic.LivingWorld.People.TellingIsAChoice",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTestimonyTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseTelling);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSilenceTest, "Mythic.LivingWorld.People.SilenceHasAPrice",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSilenceTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseSilence);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGivingUpTest, "Mythic.LivingWorld.People.WhoGivesUp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGivingUpTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseGivingUp);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBrawlTest, "Mythic.LivingWorld.People.CrowdAroundABrawl",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBrawlTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseBrawl);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPostTest, "Mythic.LivingWorld.People.GuardsUnderAttack",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPostTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseGuards);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTruceTest, "Mythic.LivingWorld.People.Truce",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTruceTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseTruce);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicReportTest, "Mythic.LivingWorld.People.WitnessFindsAnOfficer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReportTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseReport);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCommitmentTest, "Mythic.LivingWorld.People.FinishWhatTheyStart",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCommitmentTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseCommitment);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWolfAlarmTest, "Mythic.LivingWorld.People.WolfInTheVillage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWolfAlarmTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseWolf);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicScavengerTest, "Mythic.LivingWorld.People.Scavengers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicScavengerTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseScavengers);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWordsTest, "Mythic.LivingWorld.People.WordsLeaveATrace",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWordsTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseWords);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicThreatTest, "Mythic.LivingWorld.People.ThreatsAreHeardOut",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicThreatTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseThreat);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCallTest, "Mythic.LivingWorld.People.EverybodyHearsACall",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCallTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseCall);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWinnersTest, "Mythic.LivingWorld.People.WhatWinnersDo",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWinnersTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseWinners);
}
#endif
