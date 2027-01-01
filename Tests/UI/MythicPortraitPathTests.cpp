// Copyright Stellar Games. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Player/MythicPortraitPath.h"
#include "UI/MythicUIStyle.h"

#if WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPostVolumeUserFlagTest.h"
#include "Materials/MaterialParameterCollection.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPortraitPathTest, "Mythic.UI.Gear.PortraitPath",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPortraitPathTest::RunTest(const FString &) {
    const auto &Timing = FMythicUIStyle::Get();
    const auto Fade = [&](float Start, bool bClosing) {
        return FMythicPortraitPath::StillProgress(Start, 1.f, bClosing, Timing.ReducedFadeSeconds, Timing.MinimumFadeSteps);
    };
    const float FirstStep = Fade(0.f, false);
    TestTrue(TEXT("a hitch cannot skip the reduced motion page fade"), FirstStep > 0.f && FirstStep < 1.f);
    TestEqual(TEXT("a quick Back reverses that fade"), Fade(FirstStep, true), 0.f);
    TestTrue(TEXT("a still page fades before the camera returns"), Fade(1.f, true) > 0.f);
    FMythicPortraitPath Path;
    Path.Shoulder = 38.;
    Path.Clearance = 15.;
    constexpr double Reach = 700.;
    Path.HalfHeight = 93.;
    const double Pitch = 9.;

    const FVector Body(21807., -4139., 582.);
    const FVector Ground = Body - FVector::UpVector * Path.HalfHeight;
    const FPlane Incline(Ground, FVector(-.2, 0., 1.).GetSafeNormal());
    const FLinearColor Foot = FMythicPortraitPath::FootContact(Body, Path.HalfHeight, Incline, Ground + FVector(20., 3., 10.));
    TestTrue(TEXT("the contact mark follows the foot up the hill"), FMath::IsNearlyEqual(Foot.B * Path.HalfHeight, -89., .001));
    TestEqual(TEXT("a wall cannot receive a foot mark"),
        FMythicPortraitPath::FootContact(Body, Path.HalfHeight, FPlane(Ground, FVector::ForwardVector), Ground),
        FLinearColor::Transparent);

    const FBox Stand(FVector(-53., -105., -32.), FVector(66., 105., 234.));
    const FMatrix Across = FTransform(FRotator(0., -161., 0.), FVector(115., 55., -162.)).ToMatrixWithScale();
    const FMythicPortraitSight FromField{{-431., 70., 124.}, FVector::ZeroVector, {Path.Shoulder, Path.Shoulder, Path.HalfHeight}};
    TestTrue(TEXT("the stall's world bounds reach the shoulders"), FromField.Intersects(Stand.TransformBy(Across)));
    TestFalse(TEXT("the actual awning stays behind the shoulders"), FromField.IntersectsLocal(Stand, Across));
    const FMythicPortraitSight FromRoad{{530., 162., 74.}, FromField.Centre, FromField.Extent};
    TestTrue(TEXT("the same awning in front must clear the view"), FromRoad.IntersectsLocal(Stand, Across));
    TestTrue(TEXT("the camera inside a post sees the player"), FromRoad.IntersectsLocal(Stand,
        FTransform(FromRoad.Origin).ToMatrixWithScale()));

    const FVector Keeper(75., 207., -56.);
    const FMatrix Corner = FTransform(FRotator(0., -161., 0.), FVector(115., 55., -102.)).ToMatrixWithScale();
    const FMythicPortraitSight FromCounter{{-162., 1171., 21.}, FVector::ZeroVector, {34., 34., 89.}};
    TestFalse(TEXT("The stand outside the round shoulders stays in view"), FromCounter.IntersectsLocal(Stand, Corner));
    const FMythicPortraitSight Closer{{-44., 988., 17.}, FromCounter.Centre, FromCounter.Extent};
    TestTrue(TEXT("A post crossing even one shoulder needs the cutaway"), Closer.IntersectsLocal(Stand, Corner));
    const double Separation = 102.;
    const double ReachWithKeeper = Reach + FMythicPortraitPath::ConversationDepth(Keeper, Pitch, Separation);
    const double YawWithKeeper = FMythicPortraitPath::SpeakerYaws(Keeper, Pitch, ReachWithKeeper, Separation / Reach).X;
    const double KeeperDepth = ReachWithKeeper - (Keeper | FRotator(Pitch, YawWithKeeper, 0.).Vector());
    TestTrue(TEXT("The nearer person fits the same height as a solo portrait"), FMath::IsNearlyEqual(KeeperDepth, Reach));
    TestEqual(TEXT("Two people already side by side need no extra distance"),
        FMythicPortraitPath::ConversationDepth({0., Separation, 0.}, Pitch, Separation), 0.);

    for (const auto Offset : {FVector(150., 110., -38.), FVector(-140., -90., 64.)}) {
        constexpr double Slope = .18;
        const auto Angles = FMythicPortraitPath::SpeakerYaws(Offset, Pitch, Reach, Slope);
        for (const double Yaw : {Angles.X, Angles.Y}) {
            const FRotator Orbit(Pitch, Yaw, 0.);
            const double Depth = Reach - FVector::DotProduct(Orbit.Vector(), Offset);
            const double Right = -FVector::DotProduct(Orbit.RotateVector(FVector::RightVector), Offset);
            TestTrue(TEXT("both conversation angles leave the same room before the goods"), FMath::IsNearlyEqual(Right / Depth, Slope));
        }
    }
    TestEqual(TEXT("resizing across the yaw seam keeps the same side of the keeper"),
        FMythicPortraitPath::NearestAngle(179., {-178., 32.}), 182.);
    TestEqual(TEXT("moving the window back follows the same arc"),
        FMythicPortraitPath::NearestAngle(-181., {55., 176.}), -184.);
    const auto &VisitStyle = FMythicUIStyle::Get();
    const double Clear = Path.BodyClearance(Path.HalfHeight, Path.Shoulder);
    TestEqual(TEXT("the hidden shoulder cannot pull focus"), Path.FocusWeight(Clear), 0.);
    TestEqual(TEXT("focus eases in as the shoulder comes into view"), Path.FocusWeight(Clear + Path.HalfHeight * .5), .5);
    TestEqual(TEXT("the settled portrait reaches full focus"), Path.FocusWeight(Reach), 1.);
    for (const FVector Eye : {FVector(96., 0., 29.), FVector(60., 0., 81.), FVector(45., 0., 90.)}) {
        TestEqual(TEXT("The retreat starts at the eyes"), Path.Retreat(Eye, 0., 0.), Eye);
        TestEqual(TEXT("The final portrait stays at the pivot"), Path.Retreat(Eye, Reach, 1.), FVector::ZeroVector);
        const double Pullback = Eye.Size2D() + Path.Shoulder;
        const FVector Overhead = Path.Retreat(Eye, Pullback, Pullback / Reach);
        TestTrue(TEXT("The lens clears the crown before framing the shoulders"), Overhead.Z > Clear);
    }
    const auto ReadLens = [&](double Distance, double Travel = 1.) {
        return Path.Focus(Reach, Distance, VisitStyle.SubjectFStop, VisitStyle.PortraitRestFStop, Travel);
    };
    for (const double Depth : {0., -Reach, Reach}) {
        TestEqual(TEXT("a solo view or two people side by side keep the player in focus"), ReadLens(Depth).Depth, Reach);
        TestEqual(TEXT("the background keeps its solo softness"), ReadLens(Depth).FStop, double(VisitStyle.SubjectFStop));
    }
    for (const double Depth : {Reach - 200., Reach + 200.}) {
        const auto Pair = ReadLens(Depth);
        const double Player = FMath::Abs(1. / Pair.Depth - 1. / Reach);
        const double Speaker = FMath::Abs(1. / Pair.Depth - 1. / Depth);
        TestTrue(TEXT("the keeper and player are equally sharp"), FMath::IsNearlyEqual(Player, Speaker));
        TestTrue(TEXT("the pair keeps the shoulder detail of a solo view"),
            Player / Pair.FStop <= (1. / (Reach - Path.Shoulder) - 1. / Reach) / VisitStyle.SubjectFStop + UE_SMALL_NUMBER);
        TestTrue(TEXT("the background still softens"), Pair.FStop > VisitStyle.SubjectFStop && Pair.FStop < VisitStyle.PortraitRestFStop);
        TestEqual(TEXT("the orbit starts on the player"), ReadLens(Depth, 0.).Depth, Reach);
        TestTrue(TEXT("focus eases on the way in and out"), FMath::IsNearlyEqual(ReadLens(Depth, .5).Depth, (Pair.Depth + Reach) * .5));
    }
    TestTrue(TEXT("a speaker crossing the lens cannot close the aperture past its rest stop"),
        ReadLens(Path.Shoulder + 1.).FStop <= VisitStyle.PortraitRestFStop);
    const double VisitHalf = FMath::Tan(FMath::DegreesToRadians(VisitStyle.VisitViewFOV * .5));
    const double Span = (VisitStyle.VisitSubjectX - VisitStyle.PackSubjectX) * 2. * VisitHalf;
    const FVector Seller(110., 236., -57.);
    TOptional<double> NearSide;
    for (const double Ratio : {16./9., 32./9., 4./3., 21./9., 16./9.}) {
        const double Distance = Path.HalfHeight * FMath::Max(Ratio, double(VisitStyle.ReadingAspect)) / (VisitHalf * VisitStyle.PackBodyFraction);
        const double Aim = Span * FMythicUIStyle::ReadingFraction(Ratio);
        const auto Pair = FMythicPortraitPath::SpeakerYaws(Seller, VisitStyle.VisitViewPitch, Distance, Aim);
        const double Yaw = FMythicPortraitPath::NearestAngle(NearSide.Get(Pair.X), Pair);
        const FRotator Orbit(VisitStyle.VisitViewPitch, Yaw, 0.);
        const double Forward = FVector::DotProduct(Orbit.Vector(), Seller);
        const double Side = -FVector::DotProduct(Orbit.RotateVector(FVector::RightVector), Seller);
        TestTrue(TEXT("resize keeps the keeper between gear and stock at the same depth ordering"),
            Forward > 0. && FMath::IsNearlyEqual(Side / (Distance - Forward), Aim, 1.e-6));
        NearSide = Yaw;
    }
    const auto Close = FMythicPortraitPath::SpeakerYaws(FVector::ForwardVector, Pitch, Reach, .2);
    TestTrue(TEXT("a nearby face stays on the open side even when the target gap is impossible"),
        FMath::IsNearlyEqual(Close.X, Close.Y));
    const auto FacingPair = [&](const FVector &Lens) {
        return FMythicPortraitPath::Faces(Lens, FVector::ForwardVector, FVector(0., 130., 0.), FVector::RightVector);
    };
    const auto Both = FacingPair({410., 330., 0.});
    const auto OnlyPlayer = FacingPair({490., 30., 0.});
    const auto Behind = FacingPair({-410., 330., 0.});
    TestTrue(TEXT("a clear view of both faces wins over a head-on player portrait"), Both.PreferTo(OnlyPlayer));
    TestTrue(TEXT("the front shoulder wins over a player's back"), OnlyPlayer.PreferTo(Behind));
    TestTrue(TEXT("a keeper's own bearing is measured at their face"), !OnlyPlayer.ShowsBoth() && Both.ShowsBoth());
    TestTrue(TEXT("an empty room permits either side"), Path.CanSweep(150., -80., Reach));
    TestEqual(TEXT("no change in empty space"), Path.Lift(0., Pitch, Reach), Pitch);

    Path.People.Add({FVector(-230., 0., 10.), 34., 88.});
    TestFalse(TEXT("the shortest arc crosses a bystander at the yaw seam"), Path.CanSweep(150., -80., Reach));
    TestFalse(TEXT("returning through that seam is blocked too"), Path.CanSweep(-80., 150., Reach));
    TestTrue(TEXT("the other shoulder is clear"), Path.CanSweep(150., 90., Reach));
    TestEqual(TEXT("the person behind the player stays in the scene"), Path.Lift(0., Pitch, Reach), Pitch);

    auto &Walker = Path.People[0];
    Walker.Offset = FVector(280., 0., 0.);
    const double Raised = Path.Lift(0., Pitch, Reach);
    TestTrue(TEXT("camera passes above an approaching head"), Raised > Pitch && Raised < 90.);
    const double Slope = FMath::DegreesToRadians(Raised);
    const double Near = Walker.Offset.X - Walker.Radius - Path.Clearance;
    const double AtHead = Near * (FMath::Tan(Slope) + Path.HalfHeight / (Reach * FMath::Cos(Slope))) - Path.HalfHeight;
    TestTrue(TEXT("even the foot ray clears the head"), AtHead > Walker.HalfHeight);
    Walker.Offset.Y = 80.;
    const double Passing = Path.Lift(0., Pitch, Reach);
    TestTrue(TEXT("the return is feathered beyond the shoulder"), Passing > Pitch && Passing < Raised);
    Walker.Offset.Y = 210.;
    TestEqual(TEXT("a clear view restores the normal angle"), Path.Lift(0., Pitch, Reach), Pitch);
    Walker.Offset = FVector(1030., 0., 0.);
    TestTrue(TEXT("a person beyond the lens leaves the arc clear"), Path.CanSweep(90., 0., Reach));
    TestEqual(TEXT("no change to a first person eye"), Path.Lift(0., Pitch, 0.), Pitch);

    const auto Flat = [](double) -> TOptional<double> { return 0.; };
    TestEqual(TEXT("the ground under the boots does not lift a level view"), Path.OverGround(0., Reach, Path.HalfHeight, Flat), 0.);
    TestEqual(TEXT("a short pull stays at eye level"), Path.OverGround(-12., 12., 150., Flat), -12.);
    const auto Hill = [](double Run) -> TOptional<double> { return Run * .3; };
    const double Uphill = Path.OverGround(0., 360., 92., Hill);
    const auto Lens = FRotator(Uphill, 0., 0.).Vector() * 360.;
    TestTrue(TEXT("an orbit formerly 16 cm below the hill clears the meadow"), Lens.Z + 92. - *Hill(Lens.X) >= Path.HalfHeight - .1);
    const auto Ridge = [](double Run) -> TOptional<double> { return Run == 180. ? 96. : 0.; };
    const double Rise = Path.OverGround(0., 360., 92., Ridge);
    const auto High = FRotator(Rise, 0., 0.).Vector() * 360.;
    TestTrue(TEXT("a crest between the lens and the boots cannot hide them"), 180. * (High.Z + 92.) / High.X > 96.);
    TestEqual(TEXT("unloaded tiles preserve the chosen angle"),
        Path.OverGround(Pitch, Reach, Path.HalfHeight, [](double) { return TOptional<double>(); }), Pitch);
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPortraitMaterialTest, "Mythic.Arch.UI.Gear.PortraitMaterials",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPortraitMaterialTest::RunTest(const FString &) {
    const auto &Style = FMythicUIStyle::Get();
    auto *Grade = Style.SubjectMaterial.LoadSynchronous();
    auto *Positions = Style.PortraitPositions.LoadSynchronous();
    auto *Mesh = Style.PortraitGrass.LoadSynchronous();
    if (!TestNotNull(TEXT("portrait lighting"), Grade) || !TestNotNull(TEXT("local foot positions"), Positions)
        || !TestNotNull(TEXT("foreground grass"), Mesh)) return false;
    float Depth = 0.f;
    for (const FName Parameter : {Style.PortraitMaskParameter, Style.PortraitAmountParameter}) {
        TestTrue(Parameter.ToString(), Grade->GetScalarParameterValue(Parameter, Depth));
    }
    float BootFill = 0.f;
    TestTrue(TEXT("Reflected light reaches the boots without lighting the whole floor"),
        Grade->GetScalarParameterValue(FName(TEXT("BootFill")), BootFill) && BootFill > 0.f && BootFill < 1.f);
    FLinearColor Vector;
    for (const FName Parameter : {Style.PortraitAnchorParameter, Style.PortraitCompanionParameter,
            Style.PortraitLightParameter, Style.PortraitRimParameter,
            Style.PortraitLeftFootParameter, Style.PortraitRightFootParameter}) {
        TestTrue(Parameter.ToString(), Grade->GetVectorParameterValue(Parameter, Vector));
    }
    auto *Surface = Mesh->GetMaterial(0);
    if (!TestNotNull(TEXT("grass material"), Surface)) return false;

    // A renamed collection entry can work, but reordering entries must also move the corresponding view gates.
    TArray<UMaterialExpressionMultiply *> Products;
    Surface->GetMaterial()->GetAllExpressionsInMaterialAndFunctionsOfType(Products);
    TestFalse(TEXT("at least one local view"), Positions->VectorParameters.IsEmpty());
    for (int32 Index = 0; Index < Positions->VectorParameters.Num(); ++Index) {
        const auto &Position = Positions->VectorParameters[Index];
        TestEqual(TEXT("no clearing at rest"), Position.DefaultValue.A, 0.f);
        const auto Paired = [&](const FExpressionInput &Point, const FExpressionInput &Gate) {
            const auto *Foot = Cast<UMaterialExpressionCollectionParameter>(Point.Expression);
            const auto *Flag = Cast<UMaterialExpressionPostVolumeUserFlagTest>(Gate.Expression);
            return Foot && Foot->Collection == Positions && Foot->ParameterName == Position.ParameterName
                && Flag && !Flag->BitIndex.Expression && Flag->ConstBitIndex == Index + Style.PortraitFirstViewBit;
        };
        TestTrue(Position.ParameterName.ToString(), Products.ContainsByPredicate([&](const auto *Node) {
            return Paired(Node->A, Node->B) || Paired(Node->B, Node->A);
        }));
    }
    return true;
}
#endif

#endif
