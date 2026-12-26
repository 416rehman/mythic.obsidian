#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineUtils.h"
#include "Player/MythicPlayerController.h"
#include "Replication/MythicNpcReplication.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "World/Death/MythicGraves.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
UMythicGraves::FRecord MakeDeath(const FVector& Place) {
    UMythicGraves::FRecord Record;
    Record.Name = TEXT("Aldric");
    Record.DiedAt = 1.;
    Record.Place = Place;
    return Record;
}

bool ExerciseBurial(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    const auto CountActors = [&Fixture] {
        int32 Count = 0;
        for (TActorIterator<AActor> It(Fixture.World); It; ++It) ++Count;
        return Count;
    };
    auto& Graves = *Fixture.Living->GetGraves();
    auto& Sites = *Fixture.Living->GetSites();
    const FVector Place(400., 300., 20.);
    const auto Id = Fixture.LayBody(Place);
    if (!Test.TestTrue(TEXT("A body lies in the world"), Id.IsValid())) return false;
    const int32 Actors = CountActors();
    Graves.Bury(Id, MakeDeath(Place), Fixture.Living->GetTerritoryGrid()->WorldToCell(Place));
    UMythicCorpses::FCheckpoint Bodies;
    UMythicGraves::FCheckpoint Buried;
    if (!Fixture.Living->GetCorpses()->CaptureCheckpoint(Bodies) || !Graves.CaptureCheckpoint(Buried)) return false;
    Test.TestTrue(TEXT("The site is still the body"), Graves.Find(Id) && Sites.Find(Id) && Sites.Find(Id)->Provider == Fixture.Living->GetCorpses());

    Fixture.Living->GetCorpses()->Remove(Id);
    const auto* Stone = Sites.Find(Id);
    if (!Test.TestTrue(TEXT("A stone stands once the body is gone"), Stone && Stone->Provider == &Graves)) return false;
    Test.TestTrue(TEXT("Far from any town it stands where the dead fell"), Stone->Pose.GetLocation().Equals(Place)
        && Graves.Find(Id)->Cemetery.IsNone());
    Test.TestEqual(TEXT("A grave adds no actor"), CountActors(), Actors);

    if (!Test.TestTrue(TEXT("The stone gets a row"), Sites.Show(*Fixture.Manager, Id))) return false;
    if (!Test.TestNotNull(TEXT("A player nearby sees the stone"),
        Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(Id)))) return false;
    Fixture.Pawn->SetActorLocation(Stone->Anchor);
    Test.TestTrue(TEXT("Anyone can read it"), FMythicActionStudy(*Fixture.Controller).DoOnly(Id));

    Fixture.Living->GetCorpses()->InstallCheckpoint(MoveTemp(Bodies));
    Graves.InstallCheckpoint(MoveTemp(Buried));
    return Test.TestTrue(TEXT("An earlier save brings the body back in place of the stone"), Fixture.Living->GetCorpses()->Find(Id)
        && Sites.Find(Id) && Sites.Find(Id)->Provider == Fixture.Living->GetCorpses());
}

bool ExerciseMissed(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Living = *Fixture.Living;
    const auto Killer = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto Bury = [&](EMythicSocialRelation Relation) {
        const auto Victim = Fixture.Place(MythicTestIdentity::CivilianRole());
        const auto Neighbor = Fixture.Place(MythicTestIdentity::CivilianRole());
        const auto Id = MythicMassHit::Subject(Living, Victim).Id;
        Living.GetSocialGraph()->AddOrStrengthenEdge(MythicMassHit::Subject(Living, Neighbor).Id, Id, Relation, 1.f,
            UMythicClockSubsystem::Now(*Fixture.World));
        return Test.TestTrue(TEXT("The bandit kills a civilian"), MythicMassHit::NpcHitsNpc(Living, Killer, Victim, 1.e6f).bKilled)
            && Living.GetGraves()->Find(Id);
    };
    Test.TestTrue(TEXT("Whoever had a friend gets a grave"), Bury(EMythicSocialRelation::Friend));
    return Test.TestFalse(TEXT("Whoever had only a rival does not"), Bury(EMythicSocialRelation::Rival));
}

bool ExerciseGraveReload(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Graves = *Fixture.Living->GetGraves();
    auto& Sites = *Fixture.Living->GetSites();
    const FVector Place(400., 300., 20.);
    const auto Bury = [&](const FMythicEntityId& Id) {
        Graves.Bury(Id, MakeDeath(Place), Fixture.Living->GetTerritoryGrid()->WorldToCell(Place));
    };
    const auto Kept = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid(1, 2, 3, 4));
    const auto Later = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid(5, 6, 7, 8));
    Bury(Kept);

    TArray<uint8> Bytes;
    UMythicGraves::FCheckpoint Saved;
    FMemoryWriter Writer(Bytes, true);
    if (!Graves.CaptureCheckpoint(Saved)) return false;
    UMythicGraves::SerializeCheckpoint(Writer, Saved);
    Bury(Later);

    UMythicGraves::FCheckpoint Loaded;
    FMemoryReader Reader(Bytes, true);
    UMythicGraves::SerializeCheckpoint(Reader, Loaded);
    if (!Test.TestTrue(TEXT("The records read back whole"), !Writer.IsError() && !Reader.IsError() && Reader.AtEnd())) return false;
    Graves.InstallCheckpoint(MoveTemp(Loaded));
    const auto* Record = Graves.Find(Kept);
    Test.TestTrue(TEXT("The saved grave is back with its stone"), Record && Record->Name == TEXT("Aldric") && Record->DiedAt == 1.
        && Record->Place == Place && Sites.Find(Kept));
    Test.TestTrue(TEXT("A grave from after the save is gone"), !Graves.Find(Later) && !Sites.Find(Later));

    FMemoryReader Cut(Bytes, true);
    Bytes.SetNum(Bytes.Num() - 1);
    UMythicGraves::FCheckpoint Broken;
    UMythicGraves::SerializeCheckpoint(Cut, Broken);
    return Test.TestTrue(TEXT("A cut save is refused"), Cut.IsError());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGraveBurialTest, "Mythic.Death.Grave.Burial",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGraveBurialTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseBurial);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGraveMissedTest, "Mythic.Death.Grave.Missed",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGraveMissedTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseMissed);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGraveReloadTest, "Mythic.Death.Grave.Reload",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGraveReloadTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseGraveReload);
}
#endif
