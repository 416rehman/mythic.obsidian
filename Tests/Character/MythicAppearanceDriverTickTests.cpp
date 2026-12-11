#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Character/Appearance/MythicAppearanceRenderer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHiddenDriverTickTest, "Mythic.Character.Appearance.HiddenDriverTick",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicHiddenDriverTickTest::RunTest(const FString&) {
    using EOption = EVisibilityBasedAnimTickOption;
    const auto Option = &UMythicAppearanceRenderer::GetHiddenDriverTickOption;
    TestEqual(TEXT("A dedicated server evaluates montages only"),
        Option(NM_DedicatedServer, false), EOption::OnlyTickMontagesAndRefreshBonesWhenPlayingMontages);
    TestEqual(TEXT("A dedicated server ignores Mass replacement"),
        Option(NM_DedicatedServer, true), EOption::OnlyTickMontagesAndRefreshBonesWhenPlayingMontages);
    for (const ENetMode Mode : {NM_Standalone, NM_ListenServer, NM_Client}) {
        TestEqual(FString::Printf(TEXT("Net mode %d animates fully while its parts copy the pose"), Mode),
            Option(Mode, false), EOption::AlwaysTickPoseAndRefreshBones);
    }
    TestEqual(TEXT("A listen host behind Mass rows keeps montage bones for gameplay"),
        Option(NM_ListenServer, true), EOption::OnlyTickMontagesAndRefreshBonesWhenPlayingMontages);
    TestEqual(TEXT("Solo play behind Mass rows keeps montage bones for gameplay"),
        Option(NM_Standalone, true), EOption::OnlyTickMontagesAndRefreshBonesWhenPlayingMontages);
    TestEqual(TEXT("A client behind Mass rows needs no bones"),
        Option(NM_Client, true), EOption::OnlyTickMontagesWhenNotRendered);
    return true;
}
#endif
