#include "Misc/AutomationTest.h"

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/SkeletalMesh.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Death/MythicCorpseConfig.h"
#include "World/Death/MythicCorpseFallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCorpseMotionTest, "Mythic.Combat.CorpseMotion.DirectionalLethalImpact",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCorpseMotionTest::RunTest(const FString& Parameters) {
    const auto& Settings = FMythicCorpseConfig::Get().Throw;
    FMythicLethalBodyImpact Hit;
    Hit.Source = EMythicCorpseImpactSource::HitContact;
    Hit.Direction = FVector::RightVector;
    Hit.Contact = FVector2D(.45, -.6);
    Hit.DamageFraction = .55f;
    Hit.WeaponImpactScale = .6f;

    const auto Resolve = [&Settings, &Hit](float Mass, uint32 Seed, const FVector& Velocity = FVector::ZeroVector) {
        return FMythicCorpseMotion::Resolve(Hit, Velocity, FVector::ForwardVector, Mass, Seed, Settings);
    };
    const FMythicCorpseMotion Light = Resolve(85.f, 13);
    TestTrue(TEXT("a side impact chooses a lateral fall"), FVector::DotProduct(Light.FallDirection, FVector::RightVector) > .95);
    TestEqual(TEXT("contact side is retained"), static_cast<int32>(Light.ContactSide), 45);
    TestEqual(TEXT("low hit is retained"), static_cast<int32>(Light.ContactHeight), -60);
    TestTrue(TEXT("same authority seed repeats the direction"), Light.FallDirection.Equals(Resolve(85.f, 13).FallDirection));

    Hit.WeaponImpactScale = 1.35f;
    const FMythicCorpseMotion Heavy = Resolve(85.f, 13);
    TestTrue(TEXT("authored heavier attack transfers more speed"), Heavy.ImpactVelocity.Size() > Light.ImpactVelocity.Size());
    TestTrue(TEXT("higher victim mass absorbs more of the same hit"), Resolve(160.f, 13).ImpactVelocity.Size() < Heavy.ImpactVelocity.Size());
    const FMythicCorpsePresentation LightPresentation = Light.ResolvePresentation(Settings);
    const FMythicCorpsePresentation HeavyPresentation = Heavy.ResolvePresentation(Settings);
    TestTrue(TEXT("a heavy strike launches the whole body faster"),
        HeavyPresentation.LaunchVelocity.Size2D() > 350.f && HeavyPresentation.LaunchVelocity.Size2D() > LightPresentation.LaunchVelocity.Size2D());
    TestTrue(TEXT("a heavy strike adds little lift compared with its horizontal motion"),
        HeavyPresentation.LaunchVelocity.Z < HeavyPresentation.LaunchVelocity.Size2D() * .25f);
    TestTrue(TEXT("identical kills generate repeatable client spin"),
        HeavyPresentation.AngularVelocity.Equals(Resolve(85.f, 13).ResolvePresentation(Settings).AngularVelocity));
    TestFalse(TEXT("a different death varies bank and twist"),
        HeavyPresentation.AngularVelocity.Equals(Resolve(85.f, 22).ResolvePresentation(Settings).AngularVelocity));
    TestTrue(TEXT("grounded slide follows impact strength without leaving the interaction area"),
        HeavyPresentation.GroundSlide > LightPresentation.GroundSlide && HeavyPresentation.GroundSlide < Settings.MaxTravel);
    const FMythicCorpseMotion Runner = Resolve(85.f, 13, FVector::ForwardVector * 400.f);
    TestTrue(TEXT("running momentum turns the fall forward compared with the same hit at rest"),
        Runner.FallDirection.X - Heavy.FallDirection.X > .35);
    TestTrue(TEXT("running adds forward speed to the physical launch"), Runner.ResolvePresentation(Settings).LaunchVelocity.X > 230.f);
    TestTrue(TEXT("running velocity is bounded"), Runner.CarriedVelocity.Size() <= Settings.MaxCarriedSpeed + .1);

    Hit.Direction = -FVector::RightVector;
    const FMythicCorpseMotion Opposite = Resolve(85.f, 13);
    TestTrue(TEXT("opposite hits send bodies in opposite directions"), FVector::DotProduct(Heavy.FallDirection, Opposite.FallDirection) < -.95);
    Hit.Source = EMythicCorpseImpactSource::None;
    const FMythicCorpseMotion Unattributed = Resolve(85.f, 13);
    TestTrue(TEXT("an unattributed death inherits no strike impulse"), Unattributed.ImpactVelocity.IsNearlyZero());
    TestFalse(TEXT("unattributed stationary falls vary with the authority seed"), Unattributed.FallDirection.Equals(Resolve(85.f, 22).FallDirection));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCorpseBuildTest, "Mythic.Combat.CorpseMotion.KeepsTheBuild",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicCorpseBuildTest::RunTest(const FString& Parameters) {
    const auto& Config = FMythicCorpseConfig::Get();
    const auto& Throw = Config.Throw;
    TestEqual(TEXT("a person without a weight of their own counts as normal"), Throw.MassOf(1.f, 0.f), Throw.ReferenceMassKg);
    TestTrue(TEXT("heavy people weigh more"), Throw.MassOf(1.f, 40.f) > Throw.MassOf(1.f, 20.f) && Throw.MassOf(1.1f, 20.f) > Throw.MassOf(1.f, 20.f));

    const auto* Catalog = UMythicAppearanceCatalog::Get();
    const auto& Settings = UMythicPopulationSettings::Get();
    if (!TestNotNull(TEXT("appearance catalog"), Catalog)) return false;
    for (const auto& [FrameName, Model] : Config.Rigs) {
        const FString Name = FrameName.ToString() + TEXT(": ");
        TestTrue(Name + TEXT("the rig has a build"), Model.BodyMassIndex > 0.f);
        auto* Mesh = Model.Mesh.LoadSynchronous();
        const auto* Part = Catalog->Parts.FindByPredicate([&](const auto& Entry) { return Entry.Frame == FrameName && Settings.PartProviders.Contains(Entry.Mesh); });
        if (!TestTrue(Name + TEXT("has a rig and a crowd part"), Mesh && Part)) return false;
        TStrongObjectPtr<UObject> Provider(Settings.PartProviders.FindChecked(Part->Mesh).LoadSynchronous());

        const auto SizeOf = [&](const FMythicBodyShape& Body, FName Bone, double* Turn = nullptr) {
            FMythicNpcFrame Frame;
            Frame.Outfit.Frame = FrameName;
            Frame.Outfit.Parts.AddDefaulted_GetRef().Part = Part->Id;
            Frame.Outfit.Body = Body;
            const auto Fits = FMythicFallFit::For(Frame, *Mesh);
            const auto* Fit = Fits.FindByPredicate([&](const auto& Entry) { return Entry.Bone == Mesh->GetRefSkeleton().FindBoneIndex(Bone); });
            for (const auto& Entry : Fits) TestNearlyEqual(Name + Mesh->GetRefSkeleton().GetBoneName(Entry.Bone).ToString() + TEXT(" does not shrink away"), Entry.Size.X, 1., .2);
            if (Turn) *Turn = Fit ? Fit->Turn.GetAngle() : 0.;
            return Fit ? Fit->Size.X : 1.;
        };
        TestTrue(Name + TEXT("the rig has the bones of the layer"), SizeOf({.BodyMassIndex = 20.f, .Legs = 1.f}, TEXT("upperarm_r")) > 1.05);
        const FName Back = TEXT("spine_01"), Neck = TEXT("neck_01");
        const FMythicBodyShape Long{.BodyMassIndex = 20.f, .Legs = 1.f}, Half{.BodyMassIndex = 20.f, .Legs = .5f}, Short{.BodyMassIndex = 20.f, .Legs = -1.f};
        TestTrue(Name + TEXT("long legs go with a short back"), SizeOf(Long, Back) < .95 && SizeOf(Short, Back) > 1.05);
        TestTrue(Name + TEXT("half the legs change half as much"), FMath::IsNearlyEqual(1. - SizeOf(Half, Back), (1. - SizeOf(Long, Back)) / 2., .02));
        TestTrue(Name + TEXT("the head keeps its size"), FMath::IsNearlyEqual(SizeOf(Long, Back) * SizeOf(Long, Neck), 1., .02));
        TestTrue(Name + TEXT("average legs change nothing"), FMath::IsNearlyEqual(SizeOf({.BodyMassIndex = 20.f}, Back), 1., .02));
        double Slim = 0., Heavy = 0.;
        SizeOf({.BodyMassIndex = Settings.BodyShapes.TypicalWeight}, TEXT("upperarm_l"), &Slim);
        SizeOf({.BodyMassIndex = Settings.BodyShapes.WeightRange.Y}, TEXT("upperarm_l"), &Heavy);
        TestTrue(Name + TEXT("heavy people keep their arms clear of the body"), Heavy > Slim + .05);
    }
    return true;
}
