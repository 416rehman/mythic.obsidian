#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSharedObjectiveNoticeTest, "Mythic.Objectives.ObjectiveNotification.SharedTask",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSharedObjectiveNoticeTest::RunTest(const FString &Parameters) {
    FMythicNpcTestWorld Study;
    if (!Study.Open(*this) || !TestTrue(TEXT("Player present"), Study.SpawnPlayer())) return false;
    auto *Tracker = Study.Controller->GetObjectiveTracker();
    if (!TestNotNull(TEXT("Tracker present"), Tracker)) return false;

    auto *Task = NewObject<UObjectiveDefinition>(Tracker);
    Task->DisplayText = FText::FromString(TEXT("Bring wood"));
    Task->CompletedText = FText::FromString(TEXT("The fire is lit"));
    Task->RequiredCount = 3;
    auto *Feed = NewObject<UMythicCurrencyWalletNoticeListener>(Study.Controller);
    Feed->Bind(Study.Controller);
    Tracker->ShowSharedObjective(*Task, 1);
    Tracker->ShowSharedObjective(*Task, 1);
    const auto First = Feed->LastNotice;
    TestEqual(TEXT("Duplicate progress is silent"), Feed->NoticeCount, 1);
    FObjectiveProgress Row;
    TestTrue(TEXT("Shared objective has a replicated identity"), Tracker->FindObjectiveProgress(Task, Row) && Row.TrackingId);
    Tracker->ShowSharedObjective(*Task, 4);
    Tracker->ShowSharedObjective(*Task, 5);
    const auto Last = Feed->LastNotice;

    if (!TestEqual(TEXT("One update and one completion"), Feed->NoticeCount, 2)) return false;
    TestTrue(TEXT("Progress and completion target the same HUD entry"),
        First.Kind == EMythicNoticeKind::Objective && First.ObjectiveId == Row.TrackingId && Last.ObjectiveId == Row.TrackingId);
    TestTrue(TEXT("Only the last event completes and the count stops at the target"),
        !First.bTerminal && First.Count == 1 && Last.bTerminal && Last.Count == 3);

    auto *Other = DuplicateObject<UObjectiveDefinition>(Task, Tracker);
    Tracker->ShowSharedObjective(*Other, 1);
    FObjectiveProgress Second;
    TestTrue(TEXT("Identical wording keeps a separate identity"),
        Tracker->FindObjectiveProgress(Other, Second) && Second.TrackingId != Row.TrackingId);
    Tracker->DropSharedObjective(*Other);
    TestFalse(TEXT("An expired shared task is removed"), Tracker->FindObjectiveProgress(Other, Second));
    TestTrue(TEXT("The completed task is preserved"), Tracker->FindObjectiveProgress(Task, Row) && Row.bCompleted);
    return true;
}

#endif
