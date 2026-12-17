
#include "Misc/AutomationTest.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "UI/WarMap/MythicCompass.h"
#include "UI/WarMap/MythicWarMapTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerCompassTest,
    "Mythic.World.DangerCompass",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerCompassTest::RunTest(const FString& Parameters) {
    TestEqual(TEXT("Safe tier adds 0 members"),
              MythicEncounters::DangerScaledEntityCount(3, EMythicDangerTier::Safe), 3);
    TestEqual(TEXT("Extreme tier adds 4 members"),
              MythicEncounters::DangerScaledEntityCount(3, EMythicDangerTier::Extreme), 7);
    TestEqual(TEXT("Danger adds to the full template count"),
              MythicEncounters::DangerScaledEntityCount(19, EMythicDangerTier::Extreme), 23);
    TestEqual(TEXT("An authored ambush limit still applies"),
              MythicEncounters::DangerScaledEntityCount(19, EMythicDangerTier::Extreme, 20), 20);
    TestEqual(TEXT("Result is never below 1"),
              MythicEncounters::DangerScaledEntityCount(0, EMythicDangerTier::Safe), 1);

    const FVector Eye(0.0f, 0.0f, 0.0f);
    TestTrue(TEXT("Target dead ahead ~ 0 deg"),
             FMath::Abs(FMythicCompass::CompassBearingDegrees(0.0f, Eye, FVector(100.0f, 0.0f, 0.0f))) < 1.0f);
    TestTrue(TEXT("Target behind ~ +/-180 deg"),
             FMath::Abs(FMath::Abs(FMythicCompass::CompassBearingDegrees(0.0f, Eye, FVector(-100.0f, 0.0f, 0.0f))) - 180.0f) < 1.0f);
    TestTrue(TEXT("Target to the right is > 0"),
             FMythicCompass::CompassBearingDegrees(0.0f, Eye, FVector(0.0f, 100.0f, 0.0f)) > 0.0f);
    TestTrue(TEXT("Target to the left is < 0"),
             FMythicCompass::CompassBearingDegrees(0.0f, Eye, FVector(0.0f, -100.0f, 0.0f)) < 0.0f);
    TestTrue(TEXT("Bearing is relative to view yaw (facing target -> ~0)"),
             FMath::Abs(FMythicCompass::CompassBearingDegrees(90.0f, Eye, FVector(0.0f, 100.0f, 0.0f))) < 1.0f);
    {
        const float B = FMythicCompass::CompassBearingDegrees(170.0f, Eye, FVector(-100.0f, -1.0f, 0.0f));
        TestTrue(TEXT("Bearing stays within [-180,180]"), B >= -180.0f && B <= 180.0f);
    }
    TestEqual(TEXT("Coincident points -> 0 bearing"),
              FMythicCompass::CompassBearingDegrees(37.0f, Eye, Eye), 0.0f);

    TestEqual(TEXT("Bearing 0 -> strip center"),
              FMythicCompass::CompassStripX(0.0f, 45.0f, 200.0f), 100.0f, 0.01f);
    TestEqual(TEXT("Bearing +HalfFov -> right edge"),
              FMythicCompass::CompassStripX(45.0f, 45.0f, 200.0f), 200.0f, 0.01f);
    TestEqual(TEXT("Bearing -HalfFov -> left edge (0)"),
              FMythicCompass::CompassStripX(-45.0f, 45.0f, 200.0f), 0.0f, 0.01f);
    TestTrue(TEXT("Bearing just beyond HalfFov is culled (negative)"),
             FMythicCompass::CompassStripX(46.0f, 45.0f, 200.0f) < 0.0f);
    TestTrue(TEXT("Bearing well beyond HalfFov is culled (negative)"),
             FMythicCompass::CompassStripX(120.0f, 45.0f, 200.0f) < 0.0f);
    TestTrue(TEXT("Within-arc result stays in [0, width]"),
             [] {
                 const float X = FMythicCompass::CompassStripX(20.0f, 45.0f, 200.0f);
                 return X >= 0.0f && X <= 200.0f;
             }());
    TestTrue(TEXT("Degenerate HalfFov is culled (negative)"),
             FMythicCompass::CompassStripX(0.0f, 0.0f, 200.0f) < 0.0f);
    TestTrue(TEXT("Degenerate strip width is culled (negative)"),
             FMythicCompass::CompassStripX(0.0f, 45.0f, 0.0f) < 0.0f);

    TestTrue(TEXT("Objective marker kind precedes COUNT"),
             static_cast<uint8>(EMythicWarMapMarkerKind::Objective) < static_cast<uint8>(EMythicWarMapMarkerKind::COUNT));
    TestTrue(TEXT("Waypoint marker kind precedes COUNT"),
             static_cast<uint8>(EMythicWarMapMarkerKind::Waypoint) < static_cast<uint8>(EMythicWarMapMarkerKind::COUNT));
    TestEqual(TEXT("FMythicCompassMarker defaults to Waypoint kind"),
              FMythicCompassMarker().Kind, EMythicWarMapMarkerKind::Waypoint);

    return true;
}
