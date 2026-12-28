#include "Tests/LivingWorld/MythicDeathFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Party/PartySubsystem.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Itemization/MythicLootSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Relations/MythicRegard.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
const UMythicRelationsAndLawSettings& LawBook() { return UMythicRelationsAndLawSettings::Get(); }

/** A populated world, and somebody in it whom no faction knows yet. */
struct FCourtFixture : FMythicDeathFixture {
    UMythicJusticeSubsystem* Justice = nullptr;
    const UMythicReputation* Record = nullptr;
    FMythicEntityId Culprit = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());

    bool OpenCourt(FAutomationTestBase& Test) {
        if (!Open(Test)) return false;
        Victim = Spawn(MythicTestIdentity::CivilianRole());
        Justice = World->GetSubsystem<UMythicJusticeSubsystem>();
        Record = Living->GetReputation();
        return Test.TestTrue(TEXT("The world has a law"), Justice && Record);
    }

    /** Somebody who tells what they saw. */
    FMythicEyewitness Eyes() const {
        FMythicEntityId Who;
        for (int32 Try = 0; Try < 100 && !(Who.IsValid() && MythicTestIdentity::SpeaksUp(*Living, Who)); ++Try) {
            Who = Spawn(MythicTestIdentity::CivilianRole());
        }
        return {Who, Faction, false};
    }

    /** Somebody who acts on what they saw in the name of Side. */
    FMythicEyewitness Officer(FMythicFactionId Side) const {
        const auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
        const auto Entity = MythicTestIdentity::SpawnOfficer(*Living, Side);
        return {Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId(), Side, true};
    }

    FGuid Commit(FGameplayTag Deed, TConstArrayView<FMythicEyewitness> Seen, const FGuid& Incident = FGuid::NewGuid(),
        EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None, FMythicCellCoord Cell = {}) const {
        FMythicActionEvent Act;
        Act.ActionTag = Deed;
        Act.PerpetratorId = Culprit;
        Act.SubjectEntityId = Victim;
        Act.VictimFactionOverride = Faction;
        Act.ViolenceDisposition = Disposition;
        Act.OverrideCell = Cell;
        Act.IncidentId = Incident;
        MythicTestIdentity::Witnessed(*World, Act, Seen);
        return Incident;
    }

    void Wait(double Seconds) const {
        Clock->Restore(Clock->GetWorldTime() + Seconds, true);
        Justice->Step();
    }

    FMythicReputationRow Read() const {
        const auto* Row = Record->Find(Culprit, Faction);
        return Row ? *Row : FMythicReputationRow();
    }

    EMythicReportOutcome Outcome() const { return Justice->GetReviews().Last().Reports.Last().Outcome; }

    FMythicEntityId Victim;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJusticeWordTest, "Mythic.Crime.Justice.WordGetsAround",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJusticeWordTest::RunTest(const FString&) {
    FCourtFixture Court;
    if (!Court.OpenCourt(*this)) return false;
    const auto* Theft = LawBook().FindCrimeFor(TAG_LIVINGWORLD_ACTION_THEFT_STEAL);
    if (!TestTrue(TEXT("Theft costs standing and coin"), Theft && Theft->StandingLoss > 0.f && Theft->Price > 0)) return false;

    Court.Commit(TAG_LIVINGWORLD_ACTION_THEFT_STEAL, {});
    Court.Wait(LawBook().Law.ReportSeconds);
    TestTrue(TEXT("What nobody saw changes nothing"), Court.Record->GetPeople().IsEmpty() && Court.Record->GetReports().IsEmpty()
        && Court.Outcome() == EMythicReportOutcome::Unseen);

    const auto Neighbor = Court.Eyes();
    Court.Commit(TAG_LIVINGWORLD_ACTION_THEFT_STEAL, MakeArrayView(&Neighbor, 1));
    TestTrue(TEXT("A neighbor has to tell somebody first"), Court.Record->GetPeople().IsEmpty() && Court.Outcome() == EMythicReportOutcome::OnItsWay);
    Court.Kill(Neighbor.Id, MythicTestIdentity::CivilianRole());
    Court.Step();
    Court.Wait(LawBook().Law.ReportSeconds);
    TestTrue(TEXT("The dead tell nobody"), Court.Record->GetPeople().IsEmpty() && Court.Outcome() == EMythicReportOutcome::Silenced);

    const FMythicEyewitness Crowd[] = {Court.Eyes(), Court.Eyes(), Court.Eyes()};
    const auto Incident = Court.Commit(TAG_LIVINGWORLD_ACTION_THEFT_STEAL, Crowd);
    Court.Wait(LawBook().Law.ReportSeconds * .5);
    TestTrue(TEXT("Word is still on its way"), Court.Record->GetPeople().IsEmpty());
    Court.Wait(LawBook().Law.ReportSeconds);
    const auto Known = Court.Read();
    TestTrue(TEXT("A crowd counts one theft once"), Known.Standing == -Theft->StandingLoss && Known.Bounty == Theft->Price && Known.Deeds.Num() == 1);
    TestEqual(TEXT("All of them saw it"), Court.Justice->GetReviews().Last().Reports.Last().Witnesses, 3);
    TestEqual(TEXT("Only the owner's faction minds"), Court.Record->Read(Court.Culprit).Num(), 1);
    TestTrue(TEXT("The deed has a name to read"), !LawBook().NameDeed(Known.Deeds[0]).IsEmpty());
    Court.Step();
    int32 News = 0;
    for (const auto& Event : Court.Fabric->GetRecentEvents(64)) News += Event.EventTag == Theft->News && Event.IncidentId == Incident;
    TestEqual(TEXT("The world hears of it once"), News, 1);

    const auto Officer = Court.Officer(Court.Faction);
    Court.Commit(TAG_LIVINGWORLD_ACTION_THEFT_STEAL, MakeArrayView(&Officer, 1));
    TestTrue(TEXT("An officer who sees it needs no report"), Court.Outcome() == EMythicReportOutcome::Convicted && Court.Read().Bounty == 2 * Theft->Price);

    Court.Factions->GetFactionMutableByIndex(Court.Faction.Index)->bAlive = false;
    Court.Factions->CommitWrites();
    Court.Wait(1.);
    TestTrue(TEXT("Nobody owes a faction that is gone"), Court.Record->Read(Court.Culprit).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJusticeChargeTest, "Mythic.Crime.Justice.OneVerdictPerIncident",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJusticeChargeTest::RunTest(const FString&) {
    FCourtFixture Court;
    if (!Court.OpenCourt(*this)) return false;
    const auto* Assault = LawBook().FindCrimeFor(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK);
    const auto* Murder = LawBook().FindCrimeFor(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL);
    if (!TestTrue(TEXT("Murder is worse than assault"), Assault && Murder && Murder->Price > Assault->Price)) return false;
    const auto Officer = Court.Officer(Court.Faction);
    const auto Seen = MakeArrayView(&Officer, 1);

    Court.Commit(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL, Seen, FGuid::NewGuid(), EMythicViolenceDisposition::SelfDefense);
    TestTrue(TEXT("Self-defense is no crime"), Court.Record->GetPeople().IsEmpty());

    const auto Incident = Court.Commit(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK, Seen, FGuid::NewGuid(), EMythicViolenceDisposition::Unlawful);
    TestTrue(TEXT("The assault is charged"), Court.Read().Bounty == Assault->Price && Court.Read().Standing == -Assault->StandingLoss);
    for (int32 Telling = 0; Telling < 2; ++Telling) {
        Court.Commit(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL, Seen, Incident, EMythicViolenceDisposition::Unlawful);
        TestTrue(TEXT("A death only adds the difference, and only once"),
            Court.Read().Bounty == Murder->Price && Court.Read().Standing == -Murder->StandingLoss);
    }
    TestTrue(TEXT("The second telling is old news"), Court.Outcome() == EMythicReportOutcome::AlreadyCharged);
    Court.Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData&) {
        if (Id == Court.Faction) return;
        const float Share = LawBook().StandingSpill.ShareFor(Court.Factions->GetRelationship(Court.Faction, Id));
        TestNearlyEqual(TEXT("Friends resent the murder and enemies welcome it"), Court.Record->GetStanding(Court.Culprit, Id),
            -Murder->StandingLoss * Murder->Spill * Share, .01f);
        const auto* Row = Court.Record->Find(Court.Culprit, Id);
        TestTrue(TEXT("Neither puts a price on it"), !Row || Row->Bounty == 0);
    });

    FCourtFixture Abroad;
    if (!Abroad.OpenCourt(*this)) return false;
    FMythicFactionId Land;
    Abroad.Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData&) {
        if (Id != Abroad.Faction) Land = Id;
    });
    if (!TestTrue(TEXT("There is another faction"), Land.IsValid())) return false;
    const FMythicCellCoord Foreign(1, 1);
    auto& Grid = *Abroad.Living->GetTerritoryGrid();
    Grid.SetCellInfluence(Foreign, Land, 1.f);
    Grid.CommitWrites();
    if (!TestTrue(TEXT("and it holds land"), Grid.GetDominantFaction(Foreign) == Land)) return false;
    const FMythicEyewitness Both[] = {Abroad.Officer(Abroad.Faction), Abroad.Officer(Land)};
    Abroad.Commit(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL, Both, FGuid::NewGuid(), EMythicViolenceDisposition::Unlawful, Foreign);
    const auto& Reports = Abroad.Justice->GetReviews().Last().Reports;
    TestTrue(TEXT("The land and the victim's side each judge once"), Reports.Num() == 2 && Reports[0].Verdict.Faction != Reports[1].Verdict.Faction);
    for (const auto Judge : {Land, Abroad.Faction}) {
        const auto* Row = Abroad.Record->Find(Abroad.Culprit, Judge);
        TestTrue(TEXT("Each wants the full price"), Row && Row->Bounty == Murder->Price && Row->Deeds.Num() == 1);
    }

    Abroad.Factions->SetRelationship(Abroad.Faction, Land, EMythicFactionRelation::Allied);
    Abroad.Factions->CommitWrites();
    Abroad.Culprit = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    const auto Ashore = Abroad.Commit(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL, MakeArrayView(Both, 1), FGuid::NewGuid(),
        EMythicViolenceDisposition::Unlawful, Foreign);
    const float Heard = Abroad.Record->GetStanding(Abroad.Culprit, Land);
    TestTrue(TEXT("An ally hears of it"), Heard < 0.f && Heard > -Murder->StandingLoss);
    Abroad.Commit(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL, MakeArrayView(Both + 1, 1), Ashore, EMythicViolenceDisposition::Unlawful, Foreign);
    const auto* Told = Abroad.Record->Find(Abroad.Culprit, Land);
    TestTrue(TEXT("What it heard counts toward its own verdict"), Told && FMath::IsNearlyEqual(Told->Standing, -Murder->StandingLoss, .01f)
        && Told->Bounty == Murder->Price && Told->Deeds.Num() == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicReputationSaveTest, "Mythic.Crime.Justice.SavedWithTheWorld",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReputationSaveTest::RunTest(const FString&) {
    TArray<uint8> Bytes;
    FMythicEntityId Culprit;
    FMythicReputationRow Before;
    const auto* Theft = LawBook().FindCrimeFor(TAG_LIVINGWORLD_ACTION_THEFT_STEAL);
    {
        FCourtFixture Server;
        if (!Server.OpenCourt(*this)) return false;
        const auto Officer = Server.Officer(Server.Faction);
        const auto Neighbor = Server.Eyes();
        Server.Commit(TAG_LIVINGWORLD_ACTION_THEFT_STEAL, MakeArrayView(&Officer, 1));
        Server.Commit(TAG_LIVINGWORLD_ACTION_THEFT_STEAL, MakeArrayView(&Neighbor, 1));
        Culprit = Server.Culprit;
        Before = Server.Read();
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("The world saves"), Writer.IsError())) return false;
    }
    FCourtFixture Server;
    if (!Server.OpenCourt(*this)) return false;
    Server.Culprit = Culprit;
    FMemoryReader Reader(Bytes);
    Server.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("The world loads"), Reader.IsError())) return false;
    const auto After = Server.Read();
    TestTrue(TEXT("Standing, bounty and deeds come back"), After.Standing == Before.Standing && After.Bounty == Before.Bounty
        && After.Deeds.Num() == 1 && After.Deeds[0].Incident == Before.Deeds[0].Incident && After.Suspicion.Offences == Before.Suspicion.Offences);
    TestEqual(TEXT("So does the word on its way"), Server.Record->GetReports().Num(), 1);
    Server.Wait(LawBook().Law.ReportSeconds);
    TestTrue(TEXT("It still arrives"), Server.Read().Bounty == Before.Bounty + Theft->Price && Server.Record->GetReports().IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJusticeRoundTest, "Mythic.Crime.Justice.EverybodyGetsATurn",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJusticeRoundTest::RunTest(const FString&) {
    FCourtFixture Court;
    if (!Court.OpenCourt(*this)) return false;
    constexpr int32 Crowd = 20;
    const auto& Law = LawBook().Law;
    const auto Hunted = [&Court] {
        int32 Count = 0;
        for (const auto& Person : Court.Record->GetPeople()) Count += Person.Value[0].bWanted;
        return Count;
    };
    Court.Wait(Law.WantedSeconds + 1.);
    UMythicReputation::FCheckpoint Outlaws;
    for (int32 I = 0; I < Crowd; ++I) {
        auto& Row = Outlaws.People.Add(MythicTestIdentity::MakePerson(I + 1)).AddDefaulted_GetRef();
        Row.Faction = Court.Faction;
        Row.bWanted = true;
    }
    Court.Living->GetReputation()->InstallCheckpoint(MoveTemp(Outlaws));
    constexpr int32 Slices = 10;
    bool bSpread = false;
    // The round that is under way knows nobody, so it takes two.
    for (int32 I = 0; I <= 2 * Slices; ++I) {
        Court.Wait(Law.SeekSeconds / Slices);
        bSpread |= Hunted() > 0 && Hunted() < Crowd;
    }
    TestTrue(TEXT("The work is spread over the round"), bSpread);
    TestEqual(TEXT("Everybody has had their turn at the end of it"), Hunted(), 0);
    return true;
}

namespace {
bool ExerciseLadder(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    auto& Living = *Fixture.Living;
    auto& World = *Fixture.World;
    auto& Clock = *World.GetSubsystem<UMythicClockSubsystem>();
    auto& Justice = *World.GetSubsystem<UMythicJusticeSubsystem>();
    const auto Faction = MythicTestIdentity::CivicFaction(Living);
    const auto PlayerId = Fixture.Player->GetPersistentEntityId();
    const FVector Place = Fixture.Pawn ? Fixture.Pawn->GetActorLocation() : FVector::ZeroVector;
    const auto Guard = MythicTestIdentity::SpawnOfficer(Living, Faction, Place + FVector(150., 0., 0.));
    if (!Test.TestTrue(TEXT("a guard and a player"), Guard.IsSet() && PlayerId.IsValid() && Fixture.Pawn)) return false;
    Fixture.Entities.Add(Guard);
    auto& Manager = *Fixture.Manager;
    Manager.GetFragmentDataChecked<FTransformFragment>(Guard).GetMutableTransform().SetRotation(FQuat(FVector::UpVector, UE_PI));
    const auto OfficerId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId();
    const FMythicEyewitness Seen{OfficerId, Faction, true};
    const auto* Theft = LawBook().FindCrimeFor(TAG_LIVINGWORLD_ACTION_THEFT_STEAL);
    const auto Commit = [&](const FMythicEntityId& Culprit, const FGameplayTag& What) {
        FMythicActionEvent Act;
        Act.ActionTag = What;
        Act.PerpetratorId = Culprit;
        Act.VictimFactionOverride = Faction;
        Act.IncidentLocation = Place;
        Act.IncidentId = FGuid::NewGuid();
        MythicTestIdentity::Witnessed(World, Act, MakeArrayView(&Seen, 1));
    };
    const auto Steal = [&](const FMythicEntityId& Thief) { Commit(Thief, TAG_LIVINGWORLD_ACTION_THEFT_STEAL); };
    const auto FindRung = [](EMythicSanction Answer) {
        const auto* Rung = LawBook().Sanctions.FindByPredicate([Answer](const auto& Row) { return Row.Answer == Answer; });
        return Rung ? Rung->Action.LoadSynchronous() : nullptr;
    };
    const auto* Warn = FindRung(EMythicSanction::Warn);
    const auto* Arrest = FindRung(EMythicSanction::Arrest);
    if (!Test.TestTrue(TEXT("the ladder has its actions"), Warn && Arrest && LawBook().FindMistakes().IsEmpty())) return false;
    const auto Verb = [](const TSoftObjectPtr<UMythicContextActionDefinition>& Action) {
        const auto* Definition = Action.LoadSynchronous();
        return Definition ? Definition->ActionTag : FGameplayTag();
    };
    const auto Pay = Verb(LawBook().Law.Pay), Bribe = Verb(LawBook().Law.Bribe);
    const auto GiveUp = Verb(LawBook().Law.GiveUp), AskPardon = Verb(LawBook().Law.AskPardon);
    if (!Test.TestTrue(TEXT("the suspect has theirs"), Pay.IsValid() && Bribe.IsValid() && GiveUp.IsValid() && AskPardon.IsValid())) return false;
    auto* Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    FMythicActionStudy Officer(Living, OfficerId);
    FMythicActionStudy Suspect(*Fixture.Controller);
    const auto Known = [&] { return *Living.GetReputation()->Find(PlayerId, Faction); };
    const auto Wait = [&](double Seconds) {
        Clock.Restore(Clock.GetWorldTime() + Seconds, true);
        Fixture.IndexTargets();
        Justice.Step();
        Fixture.FinishSightLines(World);
        Justice.Step();
    };

    Test.TestFalse(TEXT("the law has nothing to say to a stranger"), Officer.Offers(PlayerId, Warn));
    Steal(PlayerId);
    Test.TestTrue(TEXT("a first petty theft earns a warning"), Officer.Offers(PlayerId, Warn) && !Officer.Offers(PlayerId, Arrest));
    if (!Test.TestTrue(TEXT("the guard gives it"), Officer.Do(PlayerId, Warn->ActionTag))) return false;
    Test.TestFalse(TEXT("and leaves them time to answer"), Officer.Offers(PlayerId, Warn));
    Test.TestFalse(TEXT("an empty purse pays nothing"), Suspect.Do(OfficerId, Pay));
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, Theft->Price);
    Test.TestTrue(TEXT("paying clears the bounty and leaves the standing"), Suspect.Do(OfficerId, Pay)
        && Known().Bounty == 0 && Known().Standing == -Theft->StandingLoss && Fixture.Controller->GetCarriedCurrency() == 0);
    Test.TestEqual(TEXT("the player reads the same"), Fixture.Player->GetReputation()->GetStanding(Faction), Known().Standing);

    Steal(PlayerId);
    if (!Test.TestTrue(TEXT("the second one is an arrest"), Officer.Offers(PlayerId, Arrest) && Officer.Do(PlayerId, Arrest->ActionTag))) return false;
    Test.TestTrue(TEXT("somebody without money can give themselves up"), Suspect.Do(OfficerId, GiveUp)
        && Known().Bounty == Theft->Price && !Known().bWanted);
    Test.TestFalse(TEXT("and gets time to earn it"), Officer.Offers(PlayerId, Arrest));
    Wait(LawBook().Law.ParoleSeconds);
    Test.TestTrue(TEXT("but not forever"), Officer.Offers(PlayerId, Arrest) && Officer.Do(PlayerId, Arrest->ActionTag));

    Wait(LawBook().Sanctions[Known().Suspicion.Rung].Seconds);
    const auto& Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Guard);
    Test.TestTrue(TEXT("whoever ignores an arrest is hunted, and owes more"), Known().bWanted && Fight.bOrdered
        && Known().Bounty == Theft->Price + LawBook().FindCrime(LawBook().Law.ResistCrime)->Price);
    Wait(MythicEncounter::GetTuning().Utility.OrderMemorySeconds + 1.);
    Test.TestTrue(TEXT("for as long as a guard sees them"), Known().bWanted && Fight.RememberUntil > Clock.GetWorldTime());
    const auto Colleague = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::GuardRole(), Faction, Place + FVector(0., 50000., 0.));
    if (!Test.TestTrue(TEXT("a guard in another place"), Colleague.IsSet())) return false;
    Fixture.Entities.Add(Colleague);
    const auto Opinion = MythicRegard::Between(World, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Colleague).GetEntityId(), PlayerId);
    Test.TestTrue(TEXT("every guard is after them, and says why"), Opinion.Stance == EMythicStance::Hostile
        && Opinion.Reasons.ContainsByPredicate([](const auto& Reason) { return Reason.Why == EMythicRegardReason::Wanted; }));
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, Known().Bounty);
    Test.TestTrue(TEXT("paying ends the hunt"), Suspect.Do(OfficerId, Pay) && !Known().bWanted && !Fight.bOrdered);

    // A bribe depends on who is asked.
    auto& Law = GetMutableDefault<UMythicRelationsAndLawSettings>()->Law;
    Steal(PlayerId);
    const int32 Debt = Known().Bounty;
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, Debt);
    {
        TGuardValue<float> Honest(Law.BribeGreed, 2.f);
        Test.TestTrue(TEXT("an honest guard refuses"), Suspect.Do(OfficerId, Bribe)
            && Known().Bounty == Debt && Fixture.Controller->GetCarriedCurrency() == Debt);
        const auto& Reports = Justice.GetReviews().Last().Reports;
        Test.TestTrue(TEXT("and it is a crime of its own"), !Reports.IsEmpty() && Reports.Last().Verdict.Act == TAG_LIVINGWORLD_ACTION_LAW_BRIBE);
    }
    {
        TGuardValue<float> Greedy(Law.BribeGreed, 0.f);
        Test.TestTrue(TEXT("a greedy one takes a part of it and forgets the rest"), Suspect.Do(OfficerId, Bribe)
            && Known().Bounty == 0 && Fixture.Controller->GetCarriedCurrency() == Debt - FMath::CeilToInt32(Debt * Law.BribeShare));
    }

    const auto* Trusted = LawBook().StandingWords.FindByPredicate([&](const auto& Word) { return Word.Pardons >= Theft->Price; });
    if (!Test.TestNotNull(TEXT("some standing earns a pardon"), Trusted)) return false;
    Steal(PlayerId);
    Test.TestFalse(TEXT("nobody pardons a stranger"), Suspect.Find(OfficerId, AskPardon).IsSet());
    // Good deeds pay off bounty as well, so the friend is made first.
    MythicTestIdentity::SetStanding(Living, PlayerId, Faction, Trusted->From + Theft->StandingLoss);
    Steal(PlayerId);
    const float Friend = Known().Standing;
    Test.TestTrue(TEXT("a friend is let off for the price of some goodwill"), Suspect.Do(OfficerId, AskPardon)
        && Known().Bounty == 0 && Known().Standing == Friend - Law.PardonCost);

    const auto Companion = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::CivilianRole(), Faction, Place + FVector(0., 150., 0.));
    if (!Test.TestTrue(TEXT("a companion"), Companion.IsSet())) return false;
    Fixture.Entities.Add(Companion);
    const auto CompanionId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Companion).GetEntityId();
    if (!Test.TestTrue(TEXT("travels along"), World.GetSubsystem<UMythicPartySubsystem>()->AddCompanion(PlayerId, CompanionId))) return false;
    Steal(CompanionId);
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, Theft->Price);
    const auto Owes = [&] {
        const auto* Row = Living.GetReputation()->Find(CompanionId, Faction);
        return Row ? Row->Bounty : 0;
    };
    Test.TestEqual(TEXT("a companion answers for what they take"), Owes(), Theft->Price);
    Test.TestTrue(TEXT("anybody can pay for the people they travel with"), Suspect.Do(OfficerId, Pay));
    Test.TestEqual(TEXT("and then nothing is owed"), Owes(), 0);

    auto& Factions = *Living.GetFactionDatabase();
    const auto Name = [&](const FGameplayTag& Tag) {
        Factions.GetFactionMutableByIndex(Faction.Index)->FactionTag = Tag;
        Factions.CommitWrites();
    };
    const auto OldName = Factions.FindTag(Faction);
    Name({});
    Steal(PlayerId);
    const int32 Fine = Known().Bounty;
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, Fine);
    const int32 Purse = Fixture.Controller->GetCarriedCurrency();
    Test.TestTrue(TEXT("rebels without a name take what is owed and nothing else"), Fine > 0 && Suspect.Do(OfficerId, GiveUp)
        && Known().Bounty == 0 && Fixture.Controller->GetCarriedCurrency() == Purse - Fine);
    Name(OldName);

    // Whoever likes a trespasser looks away.
    MythicTestIdentity::SetStanding(Living, PlayerId, Faction, 0.f);
    const auto* Watch = FindRung(EMythicSanction::Watch);
    Commit(PlayerId, TAG_LIVINGWORLD_ACTION_PROPERTY_TRESPASS);
    Test.TestTrue(TEXT("a crime without a price is worth a word"), Watch && Officer.Do(PlayerId, Watch->ActionTag) && Known().Suspicion.Rung != INDEX_NONE);
    Wait(LawBook().Sanctions[Known().Suspicion.Rung].Seconds);
    Test.TestTrue(TEXT("and forgotten when nothing is owed"), Known().Suspicion.Rung == INDEX_NONE && !Known().bWanted);

    Steal(PlayerId);
    Test.TestTrue(TEXT("an officer names the debt before anything else"), Justice.FindDemand(PlayerId, OfficerId).ToString().Contains(
        FText::AsNumber(Known().Bounty).ToString()) && Justice.FindDemand(PlayerId, CompanionId).IsEmpty());
    Fixture.Controller->TryChargeCurrency(Fixture.Controller->GetCarriedCurrency());
    Fixture.Controller->GrantCurrencyOfDefinition(Coin, Theft->Price - 1);
    MythicMassHit::NpcHitsPlayer(Living, Guard, *Fixture.Pawn, 1000000.f);
    const auto* Life = Fixture.Pawn->FindComponentByClass<UMythicLifeComponent>();
    Test.TestTrue(TEXT("the guard brings the thief down"), Life && (Life->IsDowned() || Life->IsDead()));
    Test.TestTrue(TEXT("which is an arrest"), Known().Bounty == 1 && !Known().bWanted && Fixture.Controller->GetCarriedCurrency() == 0
        && Known().Suspicion.ParoleUntil > Clock.GetWorldTime());
    return true;
}

bool ExerciseRegard(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    auto& Living = *Fixture.Living;
    const auto Faction = MythicTestIdentity::CivicFaction(Living);
    const auto PlayerId = Fixture.Player->GetPersistentEntityId();
    FMythicEntityId People[2];
    for (auto& Id : People) {
        const auto Entity = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::GuardRole(), Faction);
        if (!Test.TestTrue(TEXT("a guard"), Entity.IsSet())) return false;
        Fixture.Entities.Add(Entity);
        Id = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    }
    const auto Ask = [&](const FMythicEntityId& Observer, const FMythicEntityId& Other) { return MythicRegard::Between(*Fixture.World, Observer, Other); };
    const auto Says = [](const FMythicOpinion& Opinion, EMythicRegardReason Why) {
        return Opinion.Reasons.ContainsByPredicate([Why](const auto& Reason) { return Reason.Why == Why; });
    };
    Test.TestTrue(TEXT("everybody is their own friend"), Says(Ask(People[0], People[0]), EMythicRegardReason::Self)
        && Ask(People[0], People[0]).Stance == EMythicStance::Friendly);
    Test.TestTrue(TEXT("two guards stand together for their faction"), Ask(People[0], People[1]).Stance == EMythicStance::Friendly
        && Says(Ask(People[0], People[1]), EMythicRegardReason::Faction));
    Test.TestTrue(TEXT("a stranger is no enemy"), Ask(People[0], PlayerId).Stance == EMythicStance::Neutral);
    MythicTestIdentity::MakeEnemy(Living, PlayerId, Faction);
    for (const auto& Opinion : {Ask(People[0], PlayerId), Ask(PlayerId, People[0])}) {
        Test.TestTrue(TEXT("a bad name makes enemies, and both sides give the reason"), Opinion.Stance == EMythicStance::Hostile
            && Opinion.Score < 0.f && Says(Opinion, EMythicRegardReason::Standing));
        Test.TestTrue(TEXT("the inspector prints it"), Opinion.Describe().Contains(TEXT("Standing")));
    }
    if (!Test.TestTrue(TEXT("one of them joins anyway"), Fixture.World->GetSubsystem<UMythicPartySubsystem>()->AddCompanion(PlayerId, People[0]))) return false;
    Test.TestTrue(TEXT("who travels together stays together"), Ask(People[0], PlayerId).Stance == EMythicStance::Friendly
        && Says(Ask(People[0], PlayerId), EMythicRegardReason::Party) && Ask(People[1], PlayerId).Stance == EMythicStance::Hostile);
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJusticeLadderTest, "Mythic.Crime.Justice.LadderAndSettling",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJusticeLadderTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseLadder);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRegardReasonsTest, "Mythic.Relations.RegardGivesReasons",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRegardReasonsTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseRegard);
}

#endif
