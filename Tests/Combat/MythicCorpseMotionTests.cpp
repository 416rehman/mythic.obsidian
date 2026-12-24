#include "Misc/AutomationTest.h"

#include "World/Death/MythicCorpseConfig.h"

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
