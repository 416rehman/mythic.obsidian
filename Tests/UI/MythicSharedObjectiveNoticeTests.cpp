#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "GAS/MythicEventComponent.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicCurrencyWalletTestTypes.h"

#if WITH_EDITOR
namespace {
void ShowTestTask(const TArray<FString> &Args, UWorld *World) {
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() == NM_Client || Args.Num() < 4 || Args.Num() > 5) return;
    const FName Name(*Args[0]);
    const FGameplayTag Activity = Args.Num() == 5
        ? FGameplayTag::RequestGameplayTag(FName(*Args[4]), false) : GAS_EVENT_KILL.GetTag();
    if (!Activity.IsValid()) return;
    int32 Count = 0, Goal = 0;
    if (Name.IsNone() || !LexTryParseString(Count, *Args[1]) || !LexTryParseString(Goal, *Args[2]) || Goal <= 0) return;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It) {
        const auto *Player = Cast<AMythicPlayerController>(It->Get());
        auto *Tracker = Player ? Player->GetObjectiveTracker() : nullptr;
        if (!Tracker) continue;
        auto *Task = FindObjectFast<UObjectiveDefinition>(Tracker, Name);
        if (!Task && Count >= 0) Task = NewObject<UObjectiveDefinition>(Tracker, Name, RF_Transient);
        if (!Task || !Task->HasAnyFlags(RF_Transient)) continue;
        if (Count < 0) {
            Tracker->DropSharedObjective(*Task);
        } else {
            Task->DisplayText = FText::FromString(Args[3]);
            Task->RequiredCount = Goal;
            Task->TriggerEventTag = Activity;
            Tracker->ShowSharedObjective(*Task, Count);
        }
    }
}

FAutoConsoleCommandWithWorldAndArgs GMythicSharedTask(
    TEXT("Mythic.Test.SharedTask"),
    TEXT("PIE server only. Supply name, count, goal, caption and an optional event tag. A negative count withdraws the task."),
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
    auto *Pending = NewObject<UObjectiveDefinition>(Tracker);
    Pending->DisplayText = FText::FromString(TEXT(" \t  "));
    Pending->RequiredCount = 5;
    Tracker->ShowSharedObjective(*Pending, 0);
    FObjectiveProgress PendingRow;
    TestTrue(TEXT("An unnamed task can replicate without a number floating on its own"),
        Tracker->FindObjectiveProgress(Pending, PendingRow) && PendingRow.TrackingId
        && Tracker->DescribeTask(PendingRow).Text.IsEmpty() && Feed->NoticeCount == 0);
    const uint32 WaitingForName = PendingRow.TrackingId;
    Pending->DisplayText = Task->DisplayText;
    Pending->TriggerEventTag = GAS_EVENT_ITEM_ACQUIRED;
    Tracker->ShowSharedObjective(*Pending, 0);
    Tracker->ShowSharedObjective(*Pending, 0);
    TestTrue(TEXT("The guest gets the new caption and activity under the original id"),
        Tracker->FindObjectiveProgress(Pending, PendingRow) && PendingRow.TrackingId == WaitingForName
        && PendingRow.RuntimeDisplay.Activity == GAS_EVENT_ITEM_ACQUIRED
        && PendingRow.RuntimeDisplay.DisplayText.EqualTo(Task->DisplayText));
    TestEqual(TEXT("The delayed disclosure gets one notice"), Feed->NoticeCount, 1);
    Pending->CompletedText = FText::FromString(TEXT("   "));
    TestTrue(TEXT("Resolved text fills the same task and supplies a fallback for a blank ending"),
        Tracker->DescribeTask(PendingRow).ObjectiveId == PendingRow.TrackingId
        && !Tracker->DescribeTask(PendingRow).Text.IsEmpty() && Pending->GetCalloutText(true).EqualTo(Pending->DisplayText));
    Tracker->DropSharedObjective(*Pending);
    Tracker->ShowSharedObjective(*Task, 1);
    Tracker->ShowSharedObjective(*Task, 1);
    const auto First = Feed->LastNotice;
    TestEqual(TEXT("Duplicate progress is silent"), Feed->NoticeCount, 2);
    TestTrue(TEXT("Returning players read the same progress without another notification"),
        !Tracker->GetActiveObjectives().IsEmpty() && Tracker->DescribeTask(Tracker->GetActiveObjectives()[0]).Text.EqualTo(First.Text));
    FObjectiveProgress Row;
    TestTrue(TEXT("Shared objective has a replicated identity"), Tracker->FindObjectiveProgress(Task, Row) && Row.TrackingId);
    TestFalse(TEXT("A player cannot follow an undisclosed task"), Tracker->FollowTask(Row.TrackingId + 1));
    TestTrue(TEXT("A shared task can be followed without a location"),
        Tracker->FollowTask(Row.TrackingId) && Tracker->GetFollowedTask() &&
        Tracker->GetFollowedTask()->TrackingId == Row.TrackingId);
    Tracker->ShowSharedObjective(*Task, 4);
    TestNull(TEXT("A completed task leaves the bearing"), Tracker->GetFollowedTask());
    TestFalse(TEXT("A completed task cannot be followed"), Tracker->FollowTask(Row.TrackingId));
    Tracker->ShowSharedObjective(*Task, 5);
    const auto Last = Feed->LastNotice;
    TestTrue(TEXT("The completion mark lets the task speak for itself"), Last.Text.EqualTo(Task->CompletedText));

    if (!TestEqual(TEXT("A delayed disclosure, one update and one completion"), Feed->NoticeCount, 3)) return false;
    TestTrue(TEXT("Progress and completion target the same HUD entry"),
        First.Kind == EMythicNoticeKind::Objective && First.ObjectiveId == Row.TrackingId && Last.ObjectiveId == Row.TrackingId);
    TestTrue(TEXT("Only the last event completes and the count stops at the target"),
        !First.bTerminal && First.Count == 1 && Last.bTerminal && Last.Count == 3);

    auto *Other = DuplicateObject<UObjectiveDefinition>(Task, Tracker);
    Tracker->ShowSharedObjective(*Other, 1);
    FObjectiveProgress Second;
    TestTrue(TEXT("Identical wording keeps a separate identity"),
        Tracker->FindObjectiveProgress(Other, Second) && Second.TrackingId != Row.TrackingId);
    TestTrue(TEXT("Identical wording still selects the new task"), Tracker->FollowTask(Second.TrackingId));
    TestTrue(TEXT("Clearing a mark leaves the objective alone"), Tracker->FollowTask(0)
        && !Tracker->GetFollowedTask() && Tracker->FindObjectiveProgress(Other, Second));
    Tracker->FollowTask(Second.TrackingId);
    const uint32 Withdrawn = Second.TrackingId;
    Tracker->DropSharedObjective(*Other);
    TestNull(TEXT("Withdrawal removes the bearing"), Tracker->GetFollowedTask());
    TestFalse(TEXT("A withdrawn shared task is removed"), Tracker->FindObjectiveProgress(Other, Second));
    Tracker->ShowSharedObjective(*Other, 0);
    TestTrue(TEXT("A new offer starts without the old pin or progress"),
             Tracker->FindObjectiveProgress(Other, Second) && Second.TrackingId != Withdrawn && !Second.CurrentCount
             && !Tracker->GetFollowedTask() && !Tracker->FollowTask(Withdrawn));
    TestTrue(TEXT("The completed task is preserved"), Tracker->FindObjectiveProgress(Task, Row) && Row.bCompleted);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSharedCountTest, "Mythic.Objectives.ObjectiveNotification.SharedCount",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSharedCountTest::RunTest(const FString &) {
    FMythicNpcTestWorld Study;
    if (!Study.Open(*this) || !TestTrue(TEXT("Player present"), Study.SpawnPlayer())) return false;
    auto *Tracker = Study.Controller->GetObjectiveTracker();
    if (!TestNotNull(TEXT("Tracker present"), Tracker)) return false;
    if (!Tracker->HasBegunPlay()) {
        Tracker->RegisterAllComponentTickFunctions(true);
        static_cast<UActorComponent *>(Tracker)->BeginPlay();
    }

    auto *Personal = NewObject<UObjectiveDefinition>(Tracker);
    Personal->DisplayText = FText::FromString(TEXT("Gather herbs"));
    Personal->RequiredCount = 4;
    Personal->TriggerEventTag = GAS_EVENT_ITEM_ACQUIRED;
    auto *Shared = DuplicateObject<UObjectiveDefinition>(Personal, Tracker);
    Tracker->ServerAddObjective(Personal);
    Tracker->ShowSharedObjective(*Shared, 3);
    UMythicEventComponent::SendToActor(Study.Controller, GAS_EVENT_ITEM_ACQUIRED, {});
    FObjectiveProgress Row;
    TestTrue(TEXT("A personal pickup advances the matching personal task"),
             Tracker->FindObjectiveProgress(Personal, Row) && Row.CurrentCount == 1);
    TestTrue(TEXT("The same pickup cannot complete a shared offer"),
             Tracker->FindObjectiveProgress(Shared, Row) && Row.CurrentCount == 3 && !Row.bCompleted);
    Tracker->ShowSharedObjective(*Shared, 4);
    TestTrue(TEXT("Only the offer can confirm completion"),
             Tracker->FindObjectiveProgress(Shared, Row) && Row.bCompleted);
    return true;
}

#endif
