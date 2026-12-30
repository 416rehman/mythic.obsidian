// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Character/Appearance/MythicStance.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPortraitStanceTest, "Mythic.UI.Camera.StationaryOutfit",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPortraitStanceTest::RunTest(const FString &) {
    FMythicPortraitStance::FLeg Leg;
    Leg.Hip = 0;
    Leg.Knee = 1;
    Leg.Ankle = 2;
    Leg.Sole = FVector(0., 0., 11.);
    Leg.Toes.Add(3);
    Leg.ThighBranches.Add(4);
    Leg.ShinBranches.Add(5);
    const TArray<FTransform> Rest{
        FTransform(FVector(0., 0., 91.)), FTransform(FVector(6., 0., 51.)),
        FTransform(FVector(0., 0., 11.)), FTransform(FVector(19., 0., 4.)),
        FTransform(FVector(3., 0., 71.)), FTransform(FVector(3., 0., 31.))};
    const auto Length = [](const TArray<FTransform> &Pose, int32 Start) {
        return FVector::Distance(Pose[Start].GetLocation(), Pose[Start + 1].GetLocation());
    };
    const FTransform Toe = Rest[3].GetRelativeTransform(Rest[2]);
    for (const double Side : {-1., 1.}) {
        const FVector Up = FVector(-.23, .46 * Side, .86).GetSafeNormal();
        const FPlane Slope(FVector(0., 0., 6.), Up);
        double Previous = Rest[2].GetLocation().Z;
        TArray<FTransform> Pose;
        for (const double Weight : {0., .25, .5, .75, 1.}) {
            Pose = Rest;
            Leg.Fit(Pose, Slope, FVector::ForwardVector, Weight);
            TestTrue(TEXT("The shoe rises as the menu opens"), Pose[2].GetLocation().Z >= Previous);
            TestTrue(TEXT("Both bones keep their length"),
                FMath::IsNearlyEqual(Length(Pose, 0), Length(Rest, 0), .001) && FMath::IsNearlyEqual(Length(Pose, 1), Length(Rest, 1), .001));
            TestTrue(TEXT("The toe follows the ankle"), Pose[3].GetRelativeTransform(Pose[2]).Equals(Toe, .001));
            for (int32 Segment : {0, 1}) {
                const FTransform Twist = Rest[Segment + 4].GetRelativeTransform(Rest[Segment]);
                TestTrue(TEXT("Twist bones follow the thigh and shin"), Pose[Segment + 4].GetRelativeTransform(Pose[Segment]).Equals(Twist, .001));
            }
            Previous = Pose[2].GetLocation().Z;
        }
        TestTrue(TEXT("The sole meets the slope"), FMath::IsNearlyZero(Slope.PlaneDot(Pose[2].TransformPosition(-Leg.Sole)), .001));
        TestTrue(TEXT("Ankle tilt matches both sides of the slope"), Pose[2].GetRotation().GetUpVector().Equals(Up, .001));
        TestTrue(TEXT("The toe clears the ground"), Slope.PlaneDot(Pose[3].GetLocation()) > 0.);
        Pose = Rest;
        const FPlane ToeHill(FVector(0., 0., -4.), FVector(-.6, 0., .8));
        TestTrue(TEXT("The heel clears a slope that cuts the toe"), ToeHill.PlaneDot(Rest[2].GetLocation()) > Leg.Sole.Size()
            && ToeHill.PlaneDot(Rest[3].GetLocation()) < 0.);
        Leg.Fit(Pose, ToeHill, FVector::ForwardVector, 1.);
        TestTrue(TEXT("Tilt clears the toe without pulling the leg down"), ToeHill.PlaneDot(Pose[3].GetLocation()) > 0.
            && Pose[2].GetLocation().Equals(Rest[2].GetLocation(), .001));
        Pose = Rest;
        Leg.Fit(Pose, FPlane(FVector(0., 0., -31.), Up), FVector::ForwardVector, 1.);
        TestTrue(TEXT("The solver never stretches for a missing step"), Pose[2].Equals(Rest[2]));
    }
    return true;
}

#endif
