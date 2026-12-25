
#include "Misc/AutomationTest.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/LivingWorld/EmergentQuests/MythicApexHuntRules.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicApexHuntTest,
    "Mythic.World.ApexHunts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicApexHuntTest::RunTest(const FString &Parameters) {
    using Rules = FMythicApexHuntRules;

    const auto &Hunts = UMythicDirectorSettings::Get().ApexHunts;
    TestTrue(TEXT("an unknown kind feeds shared hunting pressure"), Rules::PressureChannel(nullptr) == TAG_Pressure_Hunt);
    TSet<FGameplayTag> Pages;
    for (const auto &HuntTarget : Hunts.Targets) {
        const auto *Kind = MythicNpcSpawner::GetKinds().Find(HuntTarget.Kind);
        if (!TestTrue(TEXT("each hunt has a wild kind"), Kind && Kind->Profile.Habitat == EMythicNpcHabitat::Wild)) return false;
        TestTrue(TEXT("each hunt resolves one distinct bestiary page"),
                 Kind->Body.Bestiary.IsValid() && !Pages.Contains(Kind->Body.Bestiary));
        Pages.Add(Kind->Body.Bestiary);
        TestTrue(TEXT("kill and offer resolve a hunting pressure channel"),
            Rules::PressureChannel(&HuntTarget).MatchesTag(TAG_Pressure_Hunt));
    }

    {
        TestFalse(TEXT("master OFF → never offers"), Rules::ShouldOfferApexHunt(false, true, 0.0f, 5.0f, false, -1.0, 0.0f));
        TestTrue(TEXT("master ON + all gates pass → offers"), Rules::ShouldOfferApexHunt(true, true, 0.0f, 5.0f, false, -1.0, 0.0f));
    }

    {
        TestFalse(TEXT("below Full tier → no offer"), Rules::ShouldOfferApexHunt(true, false, 0.0f, 5.0f, false, -1.0, 0.0f));
        TestTrue(TEXT("Full tier → offer"), Rules::ShouldOfferApexHunt(true, true, 0.0f, 5.0f, false, -1.0, 0.0f));
    }

    {
        TestTrue(TEXT("healthy population (pressure below threshold) → offer"),
                 Rules::ShouldOfferApexHunt(true, true, 4.9f, 5.0f, false, -1.0, 0.0f));
        TestFalse(TEXT("pressure AT the threshold → no offer"),
                  Rules::ShouldOfferApexHunt(true, true, 5.0f, 5.0f, false, -1.0, 0.0f));
        TestFalse(TEXT("over-hunted → no offer"),
                  Rules::ShouldOfferApexHunt(true, true, 50.0f, 5.0f, false, -1.0, 0.0f));
        TestTrue(TEXT("threshold <= 0 disables the population gate"),
                 Rules::ShouldOfferApexHunt(true, true, 999.0f, 0.0f, false, -1.0, 0.0f));
    }

    {
        TestFalse(TEXT("a live offer for the same kind blocks a second (idempotence)"),
                  Rules::ShouldOfferApexHunt(true, true, 0.0f, 5.0f, true, -1.0, 0.0f));
        TestFalse(TEXT("inside the cooldown → no re-offer"),
                  Rules::ShouldOfferApexHunt(true, true, 0.0f, 5.0f, false, 100.0, 1800.0f));
        TestTrue(TEXT("cooldown elapsed → re-offer"),
                 Rules::ShouldOfferApexHunt(true, true, 0.0f, 5.0f, false, 1800.0, 1800.0f));
        TestTrue(TEXT("never offered (negative sentinel) passes the cooldown"),
                 Rules::ShouldOfferApexHunt(true, true, 0.0f, 5.0f, false, -1.0, 1800.0f));
    }

    return true;
}
