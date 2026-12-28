#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"

#if WITH_EDITOR
namespace {
void ShowTestTask(const TArray<FString> &Args, UWorld *World) {
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() == NM_Client || Args.Num() != 4) return;
    const FName Name(*Args[0]);
    int32 Count = 0, Goal = 0;
    if (Name.IsNone() || !LexTryParseString(Count, *Args[1]) || !LexTryParseString(Goal, *Args[2]) || Goal <= 0) return;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        const auto *Player = Cast<AMythicPlayerController>(It->Get());
        auto *Tracker = Player ? Player->GetObjectiveTracker() : nullptr;
        if (!Tracker) continue;
        auto *Task = FindObjectFast<UObjectiveDefinition>(Tracker, Name);
        if (!Task && Count >= 0) {
            Task = NewObject<UObjectiveDefinition>(Tracker, Name, RF_Transient);
            Task->DisplayText = FText::FromString(Args[3]);
            Task->RequiredCount = Goal;
        }
        if (!Task || !Task->HasAnyFlags(RF_Transient)) continue;
        if (Count < 0) Tracker->DropSharedObjective(*Task);
        else Tracker->ShowSharedObjective(*Task, Count);
    }
}

FAutoConsoleCommandWithWorldAndArgs GMythicSharedTask(
    TEXT("Mythic.Test.SharedTask"),
    TEXT("PIE server only. Supply task name, count, goal and caption. A negative count withdraws the task."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ShowTestTask), ECVF_Cheat);
}
#endif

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
    TestTrue(TEXT("Returning players read the same progress without another notification"),
        !Tracker->GetActiveObjectives().IsEmpty() && Tracker->DescribeTask(Tracker->GetActiveObjectives()[0]).Text.EqualTo(First.Text));
    FObjectiveProgress Row;
    TestTrue(TEXT("Shared objective has a replicated identity"), Tracker->FindObjectiveProgress(Task, Row) && Row.TrackingId);
    Tracker->ShowSharedObjective(*Task, 4);
    Tracker->ShowSharedObjective(*Task, 5);
    const auto Last = Feed->LastNotice;
    TestTrue(TEXT("The completion mark lets the task speak for itself"), Last.Text.EqualTo(Task->CompletedText));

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
