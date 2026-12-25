#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Death/MythicCemeteryRules.h"
#include "World/Death/MythicGraves.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCemeteryAuthoredSettingsTest,
    "Mythic.Death.CemeterySettings",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCemeteryAuthoredSettingsTest::RunTest(const FString &) {
    const UMythicWorldSimulationSettings *SimSettings = GetDefault<UMythicWorldSimulationSettings>();
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    if (!TestNotNull(TEXT("world simulation settings available"), SimSettings)
        || !TestNotNull(TEXT("clock settings available"), ClockSettings)) {
        return false;
    }

    const FMythicCemeteryConfig &Authored = SimSettings->Cemetery;
    TestEqual(TEXT("authored NotabilityGate"), Authored.NotabilityGate, 3.0f);
    TestEqual(TEXT("authored GraveSpacing"), Authored.GraveSpacing, 150.0f);
    TestEqual(TEXT("authored GravesPerRow"), Authored.GravesPerRow, 5);
    TestEqual(TEXT("authored CemeteryAnchorOffset"), Authored.CemeteryAnchorOffset, FVector(2000.0, 2000.0, 0.0));
    TestTrue(TEXT("authored NotableRoleTags include Noble, Merchant, Socialite"),
             Authored.NotableRoleTags.HasTagExact(MythicTestIdentity::NobleRole())
             && Authored.NotableRoleTags.HasTagExact(MythicTestIdentity::MerchantRole())
             && Authored.NotableRoleTags.HasTagExact(MythicTestIdentity::SocialiteRole()));

    TestEqual(TEXT("authored EpitaphTemplates count"), SimSettings->EpitaphTemplates.Num(), 5);
    for (int32 Index = 0; Index < SimSettings->EpitaphTemplates.Num(); ++Index) {
        TestFalse(TEXT("authored epitaph BodyFormat is non-empty"),
                  SimSettings->EpitaphTemplates[Index].BodyFormat.IsEmpty());
    }

#if WITH_EDITOR
    TArray<FText> Problems;
    Authored.FindProblems(Problems);
    for (const FText &Problem : Problems) AddError(Problem.ToString());
#endif

    UMythicGraves::FRecord Record;
    Record.Name = TEXT("Aldric");
    Record.Role = MythicTestIdentity::NobleRole();
    Record.Faction = MythicTestIdentity::GuardRole();

    const double DayLength = ClockSettings->DayLengthSeconds;
    TestTrue(TEXT("clock DayLengthSeconds is positive"), DayLength > 0.0);

    Record.DiedAt = FMath::Max(0.0, DayLength - 1.0);
    const FString Day1Epitaph = UMythicGraves::Inscribe(Record, FString()).ToString();
    TestTrue(TEXT("death before first day turnover inscribes day 1"), Day1Epitaph.Contains(TEXT("day 1")));
    TestFalse(TEXT("composed epitaph leaves no unfilled braces"), Day1Epitaph.Contains(TEXT("{")));

    Record.DiedAt = DayLength;
    TestTrue(TEXT("death at clock DayLengthSeconds inscribes day 2"), UMythicGraves::Inscribe(Record, FString()).ToString().Contains(TEXT("day 2")));

    Record.Name.Reset();
    TestTrue(TEXT("a grave without a name uses the authored words"),
             UMythicGraves::Inscribe(Record, FString()).ToString().Contains(Authored.Nameless.ToString()));

    return true;
}

#endif
