#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MassEntityManager.h"
#include "Player/MythicPlayerController.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDirectorSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Hunting/MythicSpoor.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

/** Leaves tracks at a chosen place, because a test world has no ground to walk on. */
struct FMythicSpoorTestAccess {
    static FMythicEntityId Leave(UMythicSpoor& Spoor, FMassEntityHandle Quarry, const FVector& Tracks) {
        const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
        auto& Trail = Spoor.Trails.Add(Id);
        Trail.Quarry = Quarry;
        Spoor.Show(Id, Trail, Tracks);
        return Id;
    }
};

namespace {
/** The look of a grave stands in until there is art for tracks. */
const TSoftObjectPtr<UMythicEntityIdentityDefinition> TestTracks(FSoftObjectPath(TEXT("/Game/Mythic/World/Entity/Identity/DA_Identity_Grave.DA_Identity_Grave")));

bool ExerciseTrail(FAutomationTestBase& Test, FMythicNpcTestWorld& Fixture) {
    auto& Rules = GetMutableDefault<UMythicDirectorSettings>()->Spoor;
    TGuardValue<FMythicSpoorConfig> Restore(Rules, Rules);
    Rules.Tracks = TestTracks;
    if (!Fixture.SpawnPlayer()) return false;
    auto& Spoor = *Fixture.Living->GetSpoor();
    auto& Sites = *Fixture.Living->GetSites();
    Spoor.Initialize(*Fixture.Living);
    const TStrongObjectPtr<UMythicCurrencyWalletNoticeListener> Notices(NewObject<UMythicCurrencyWalletNoticeListener>(Fixture.Game.Get()));
    Notices->Bind(Fixture.Controller);
    const auto Read = [&](const FMythicEntityId& Trail) {
        if (!Sites.Show(*Fixture.Manager, Trail)) return false;
        const auto* View = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Sites.FindView(Trail));
        TArray<FMythicContextActionOffer> Offers;
        if (View) IMythicContextActionProvider::Execute_GatherContextActions(&Spoor, Fixture.Controller, View->Frame.Instance, Offers);
        FGameplayTag Failure;
        return Offers.Num() == 1 && IMythicContextActionProvider::Execute_ExecuteContextAction(
            &Spoor, Fixture.Controller, View->Frame.Instance, Offers[0].GetActionTag(), 0, Failure);
    };

    const auto Quarry = Fixture.Place(MythicTestIdentity::CivilianRole(), EMythicEntityIdentityProvenance::Runtime, FVector(1000., 0., 0.));
    const auto Near = FMythicSpoorTestAccess::Leave(Spoor, Quarry, FVector(300., 0., 0.));
    Test.TestTrue(TEXT("The tracks point at the quarry"), Sites.Find(Near)
        && Sites.Find(Near)->Pose.GetRotation().GetForwardVector().Equals(FVector::ForwardVector, .01));
    Test.TestTrue(TEXT("The last tracks can be read"), Read(Near));
    Test.TestTrue(TEXT("The hunter reads that the quarry is close"), Notices->LastNotice.Text.EqualTo(Rules.QuarryClose));
    Test.TestTrue(TEXT("A trail ends at the last tracks"), !Spoor.Find(Near) && !Sites.Find(Near));

    const auto Lost = FMythicSpoorTestAccess::Leave(Spoor, Quarry, FVector(300., 0., 0.));
    Fixture.Manager->DestroyEntity(Quarry);
    Test.TestTrue(TEXT("The tracks of a quarry that is gone can be read"), Read(Lost));
    Test.TestTrue(TEXT("The hunter reads that the trail went cold"), Notices->LastNotice.Text.EqualTo(Rules.GoneCold));

    const auto Unread = FMythicSpoorTestAccess::Leave(Spoor, Quarry, FVector(300., 0., 0.));
    Fixture.Step(Rules.Lifetime / 2.);
    const auto Later = FMythicSpoorTestAccess::Leave(Spoor, Quarry, FVector(300., 400., 0.));
    Fixture.Step(Rules.Lifetime / 2. + 1.);
    return Test.TestTrue(TEXT("Each trail fades after its own time"), !Spoor.Find(Unread) && !Sites.Find(Unread) && Spoor.Find(Later));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpoorTrailTest, "Mythic.Hunting.Spoor.Trail",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpoorTrailTest::RunTest(const FString&) {
    return RunNpcTest(*this, ExerciseTrail);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpoorStepTest, "Mythic.Hunting.Spoor.Step",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpoorStepTest::RunTest(const FString&) {
    const FVector From(0., 0., 100.);
    const FVector Quarry(10000., 0., 0.);
    TestTrue(TEXT("A middle roll walks straight at the quarry"), FMythicSpoorRules::NextStep(From, Quarry, 2500., 25., .5).Equals(FVector(2500., 0., 100.), .01));
    const FVector Bent = FMythicSpoorRules::NextStep(From, Quarry, 2500., 25., 1.);
    TestTrue(TEXT("A bent step is as long as a straight one"), FMath::IsNearlyEqual(FVector::Dist2D(From, Bent), 2500., .01));
    TestTrue(TEXT("It bends by the authored angle"), FMath::IsNearlyEqual((Bent - From).Rotation().Yaw, 25., .01));
    const FVector Near(9000., 0., 50.);
    TestTrue(TEXT("The last step ends at the quarry"), FMythicSpoorRules::NextStep(Near, Quarry, 2500., 25., 0.).Equals(FVector(10000., 0., 50.), .01));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpoorSettingsTest, "Mythic.Hunting.Spoor.Settings",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSpoorSettingsTest::RunTest(const FString&) {
    const auto& Settings = UMythicDirectorSettings::Get();
    TestTrue(TEXT("Hunts are on only when there are tracks to follow"), !Settings.bEnableApexHunts || !Settings.Spoor.Tracks.IsNull());
#if WITH_EDITOR
    auto Rules = Settings.Spoor;
    if (Rules.Tracks.IsNull()) Rules.Tracks = TestTracks;
    TArray<FText> Problems;
    Rules.FindProblems(Problems);
    for (const auto& Problem : Problems) AddError(Problem.ToString());
#endif
    return true;
}
#endif
