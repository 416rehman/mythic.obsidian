
#include "Misc/AutomationTest.h"
#include "AI/Party/PartySubsystem.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPartyCompanionOrdersTest,
    "Mythic.Party.CompanionOrders",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPartyCompanionOrdersTest::RunTest(const FString &Parameters) {
    constexpr float TriggerDelta = -0.1f;
    constexpr float BaseMultiplier = 2.0f;
    constexpr float ForcedScale = 2.0f;

    const float BadDelta = -0.20f;
    const float OrganicGain = UMythicPartySubsystem::ComputeBetrayalPressureGain(BadDelta, TriggerDelta, BaseMultiplier);
    const float ForcedGain = UMythicPartySubsystem::ComputeForcedComplianceGain(BadDelta, TriggerDelta, BaseMultiplier, ForcedScale);

    TestTrue(TEXT("Organic betrayal gain is non-zero for a conflicting act"), OrganicGain > 0.0f);
    TestTrue(TEXT("Forced-compliance gain >= organic gain for a conflicting order"), ForcedGain >= OrganicGain);
    TestTrue(TEXT("Forced-compliance gain strictly exceeds organic gain when scale > 1"), ForcedGain > OrganicGain);
    TestEqual(TEXT("Forced gain equals organic gain scaled by ForcedComplianceScale"), ForcedGain, OrganicGain * ForcedScale);

    TestEqual(TEXT("Forced gain == organic gain at scale 1.0"),
              UMythicPartySubsystem::ComputeForcedComplianceGain(BadDelta, TriggerDelta, BaseMultiplier, 1.0f), OrganicGain);

    const float BenignDelta = 0.02f;
    TestEqual(TEXT("Non-conflicting order builds no organic pressure"),
              UMythicPartySubsystem::ComputeBetrayalPressureGain(BenignDelta, TriggerDelta, BaseMultiplier), 0.0f);
    TestEqual(TEXT("Non-conflicting order builds no forced pressure"),
              UMythicPartySubsystem::ComputeForcedComplianceGain(BenignDelta, TriggerDelta, BaseMultiplier, ForcedScale), 0.0f);

    return true;
}
