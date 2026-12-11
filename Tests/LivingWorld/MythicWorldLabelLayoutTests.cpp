#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicLivingWorldInspection.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldLabelLayoutTest, "Mythic.LivingWorld.Debugger.WorldLabelPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicWorldLabelLayoutTest::RunTest(const FString&) {
    using MythicLivingWorldInspection::PlaceWorldLabel;
    const FBox2D View({0, 45}, {640, 480});
    const FVector2D Anchor(450, 214);
    const FVector2D CaptionSize(120, 18);
    const FBox2D Dot(Anchor - FVector2D(3, 3), Anchor + FVector2D(3, 3));
    const FBox2D Panel({10, 50}, {312, 478});
    TArray<FBox2D> Occupied{Panel, Dot};
    const FBox2D First = PlaceWorldLabel(Anchor, CaptionSize, View, Occupied);
    if (!TestTrue(TEXT("a visible anchor gets a caption"), First.bIsValid)) return false;
    TestFalse(TEXT("caption leaves its selection dot visible"), First.Intersect(Dot));
    Occupied.Add(First);
    const FBox2D Second = PlaceWorldLabel(Anchor, CaptionSize, View, Occupied);
    if (!TestTrue(TEXT("another marker at the same screen point gets a free slot"), Second.bIsValid)) return false;
    TestFalse(TEXT("captions do not intersect"), Second.Intersect(First));

    const FBox2D AtEdge = PlaceWorldLabel({632, 190}, CaptionSize, View, Occupied);
    TestTrue(TEXT("an edge caption moves inside the viewport"), AtEdge.bIsValid && AtEdge.Max.X < 632);
    const FBox2D AtPanel = PlaceWorldLabel({315, 150}, CaptionSize, View, Occupied);
    TestTrue(TEXT("a near-panel caption stays clear of the panel"), AtPanel.bIsValid && !AtPanel.Intersect(Panel));
    TestFalse(TEXT("an offscreen anchor produces no caption"), PlaceWorldLabel({-50, 180}, CaptionSize, View, Occupied).bIsValid);
    Occupied.Add(View);
    TestFalse(TEXT("a full view suppresses additional captions"), PlaceWorldLabel(Anchor, CaptionSize, View, Occupied).bIsValid);
    return true;
}
#endif
