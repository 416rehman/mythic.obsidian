
#include "Misc/AutomationTest.h"
#include "Settings/MythicDirectorSettings.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Rewards/LootReward.h"
#include "GAS/MythicTags_GAS.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEncounterRewardTest,
    "Mythic.World.EncounterReward",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEncounterRewardTest::RunTest(const FString &Parameters) {
    const auto* Def = UMythicDirectorSettings::Get().EncounterClearObjective.LoadSynchronous();
    if (!TestNotNull(TEXT("The Director has an authored encounter objective"), Def)) return false;
    TestTrue(TEXT("The objective listens to kills"), Def->TriggerEventTag == GAS_EVENT_KILL);
    TestTrue(TEXT("Completing the objective requires a positive number of kills"),
        Def->RequiredCount > 0 && !Def->bCountByEventMagnitude);
    TestTrue(TEXT("The objective grants real loot"), IsValid(Def->Rewards.LootReward));
    return true;
}
