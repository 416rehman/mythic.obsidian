#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "World/Entity/MythicEntityPresentationComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEntityPublicVitalityQuantizationTest,
    "Mythic.World.Entity.Presentation.PublicVitality",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicEntityPublicVitalityQuantizationTest::RunTest(
    const FString &Parameters) {
    TestEqual(TEXT("empty health clamps to zero"),
              UMythicEntityPresentationComponent::QuantizePublicHealthFraction(
                  -1.0f),
              static_cast<uint8>(0));
    TestEqual(TEXT("full health maps to the transport maximum"),
              UMythicEntityPresentationComponent::QuantizePublicHealthFraction(
                  1.0f),
              static_cast<uint8>(255));
    TestEqual(TEXT("overheal clamps without exposing the raw value"),
              UMythicEntityPresentationComponent::QuantizePublicHealthFraction(
                  3.0f),
              static_cast<uint8>(255));

    const uint8 QuantizedHalf =
        UMythicEntityPresentationComponent::QuantizePublicHealthFraction(0.5f);
    TestTrue(TEXT("round-trip error stays below one transport step"),
             FMath::Abs(
                 UMythicEntityPresentationComponent::
                     DequantizePublicHealthFraction(QuantizedHalf)
                 - 0.5f)
                 <= (1.0f / 255.0f));

    FMythicPublicVitalitySnapshot Snapshot;
    TestFalse(TEXT("an unbound snapshot never presents vitality"),
              Snapshot.IsCurrentFor(FMythicEntityPresentationInstance()));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
