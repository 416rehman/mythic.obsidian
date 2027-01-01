// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "UI/Menu/MythicJournalPageWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJournalReadingTest, "Mythic.UI.Journal.DisclosedSteps",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJournalReadingTest::RunTest(const FString &Parameters) {
    const auto NewTask = [] (const TCHAR *Name) {
        auto *Task = NewObject<UObjectiveDefinition>();
        Task->DisplayText = FText::AsCultureInvariant(Name);
        return Task;
    };
    auto *Quest = NewObject<UMythicQuestDefinition>();
    Quest->JournalTitle = FText::AsCultureInvariant(TEXT("The crossing"));
    auto *Ready = NewTask(TEXT("Mend the ferry"));
    Ready->RequiredCount = 5;
    Ready->TriggerEventTag = GAS_EVENT_ITEM_ACQUIRED;
    auto *Undisclosed = NewTask(TEXT("Do not disclose this step"));
    auto *Extra = NewTask(TEXT("Leave a lantern"));
    Extra->bOptional = true;
    Quest->Tasks = {Ready, Extra, Undisclosed};
    TArray<FMythicQuestJournalEntry> Journal;
    auto &Entry = Journal.AddDefaulted_GetRef();
    Entry.Quest = Quest;
    TestTrue(TEXT("An unopened quest has no page"), MythicJournal::Read(Journal, {}).IsEmpty());
    Entry.State = EMythicQuestState::Active;
    TArray<FObjectiveProgress> Tasks;
    auto Add = [&Tasks](UObjectiveDefinition *Task) {
        auto &Progress = Tasks.AddDefaulted_GetRef();
        Progress.TrackingId = Tasks.Num();
        Progress.Definition = Task;
        Progress.CurrentCount = 1;
    };
    Add(Extra);
    Add(NewTask(TEXT("Mend the ferry")));
    Add(Ready);
    Add(NewTask(TEXT("   ")));
    Add(nullptr);
    auto Pages = MythicJournal::Read(Journal, Tasks);
    if (!TestEqual(TEXT("One page for work outside the quest"), Pages.Num(), 2)) return false;
    if (!TestEqual(TEXT("Steps match confirmed grants"), Pages[1].Lines.Num(), 2)
        || !TestEqual(TEXT("Unnamed and unresolved grants take no space"), Pages[0].Lines.Num(), 1)) return false;
    TestTrue(TEXT("Authored order with independent counts and optional status"),
        Pages[1].Lines[0].Task == 3 && !Pages[1].Lines[0].DetailText().IsEmpty()
        && Pages[1].Lines[1].Task == 1 && Pages[1].Lines[1].bOptional);
    TestEqual(TEXT("Equal wording outside the quest keeps its tracking id"), Pages[0].Lines[0].Task, 2u);
    const auto &OpenLine = Pages[1].Lines[0];
    TestTrue(TEXT("Equal words may describe different actions"),
        OpenLine.Activity == GAS_EVENT_ITEM_ACQUIRED && Pages[0].Lines[0].Activity == GAS_EVENT_KILL);
    TestTrue(TEXT("A separate goal only accompanies a quantity"),
        OpenLine.DetailText().EqualTo(FText::AsNumber(1)) && OpenLine.GoalText().ToString().Contains(FText::AsNumber(5).ToString())
        && Pages[1].Lines[1].GoalText().IsEmpty());
    Tasks[1].bCompleted = true;
    Entry.State = EMythicQuestState::Failed;
    Pages = MythicJournal::Read(Journal, Tasks);
    for (const auto &Page : Pages) {
        for (const auto &Line : Page.Lines) {
            TestEqual(TEXT("Closed work has no action"), Line.Task, 0u);
            TestTrue(TEXT("The result replaces the old symbol and count"), !Line.Activity.IsValid() && Line.GoalText().IsEmpty());
        }
    }
    for (const int32 Count : {10, 100, 1000}) {
        Tasks.Reset();
        for (int32 I = 0; I < Count; ++I) {
            auto *Parcel = NewTask(TEXT("Collect a parcel"));
            Parcel->RequiredCount = I + 2;
            Add(Parcel);
        }
        Pages = MythicJournal::Read({}, Tasks);
        MythicJournal::Paginate(Pages, 6);
        if (!TestEqual(TEXT("Only as many leaves as needed"), Pages.Num(), (Count + 5) / 6)) return false;
        int32 Seen = 0;
        TSet<MythicJournal::FSubject> Subjects;
        for (const auto &Page : Pages) {
            Subjects.Add(Page.Subject);
            if (!TestTrue(TEXT("Each leaf fits the pool and has its place in the book"),
                !Page.Lines.IsEmpty() && Page.Lines.Num() <= 6 && !Page.Range.IsEmpty())) return false;
            for (const auto &Line : Page.Lines) {
                if (Line.Task != static_cast<uint32>(++Seen)) {
                    AddError(TEXT("Equal captions must not change grant order or identity"));
                    return false;
                }
            }
        }
        const auto &Last = Pages.Last();
        TestTrue(TEXT("The last page only lists its remaining tasks"), Last.Range.Total == Count && Last.Range.Last == Count
            && Last.Range.First == Count - Last.Lines.Num() + 1 && !Last.Range.Text().IsEmpty());
        TestTrue(TEXT("The last step keeps its own count and target through pagination"),
            Last.Lines.Last().Current == 1 && Last.Lines.Last().Required == Count + 1
            && Last.Lines.Last().GoalText().ToString().Contains(FText::AsNumber(Count + 1).ToString()));
        TestEqual(TEXT("The index keys are unique"), Subjects.Num(), Pages.Num());
        TestEqual(TEXT("No grant falls off the end"), Seen, Count);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJournalSearchTest, "Mythic.UI.Journal.FindStep",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJournalSearchTest::RunTest(const FString &) {
    MythicJournal::FPage Sheet;
    Sheet.Title.Caption = FText::AsCultureInvariant(TEXT("Tasks"));
    Sheet.Range = {1, 3, 5};
    auto *Leaf = NewObject<UMythicJournalLeaf>();
    for (const TCHAR *Text : {TEXT("Deliver the wax"), TEXT("Find the crossing"), TEXT("Gather blue wax")}) {
        Sheet.Lines.AddDefaulted_GetRef().Caption = FText::AsCultureInvariant(Text);
    }
    const TArray<FString> Query{TEXT("wax"), TEXT("BLUE")};
    const TArray<FString> Split{TEXT("gather"), TEXT("crossing")};
    const TArray<FString> WithHeading{TEXT("tasks"), TEXT("crossing")};
    TestTrue(TEXT("The exact task supplies the index caption and first focus target"),
        Leaf->Match(Sheet, Query) && Leaf->MatchingLine == 2 && Leaf->Heading.Caption.EqualTo(Sheet.Lines[2].Caption));
    TestFalse(TEXT("Unrelated tasks cannot supply half of the phrase each"), Leaf->Match(Sheet, Split));
    TestTrue(TEXT("A heading can qualify the task"), Leaf->Match(Sheet, WithHeading) && Leaf->MatchingLine == 1);
    Sheet.Lines.RemoveAt(1);
    TestFalse(TEXT("Withdrawing a step while searching removes the result"), Leaf->Match(Sheet, WithHeading));
    TestTrue(TEXT("A surviving match follows the task"), Leaf->Match(Sheet, Query) && Leaf->MatchingLine == 1);
    TestTrue(TEXT("Clearing restores the page without a forced destination"), Leaf->Match(Sheet, {})
        && Leaf->MatchingLine == INDEX_NONE && Leaf->Heading.Caption.EqualTo(Sheet.Lines[0].Caption));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicJournalPressTest, "Mythic.UI.Journal.FollowAfterUpdate",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicJournalPressTest::RunTest(const FString &) {
    MythicJournal::FTaskPress Button;
    Button.Display(55);
    TestEqual(TEXT("Reading alone cannot follow a task"), Button.Take(), 0u);
    Button.Begin();
    Button.Display(55);
    TestEqual(TEXT("A count change keeps the original task"), Button.Take(), 55u);
    TestEqual(TEXT("The same press cannot clear it again"), Button.Take(), 0u);
    Button.Begin();
    Button.Display(56);
    TestEqual(TEXT("The next grant cannot inherit a press"), Button.Take(), 0u);
    Button.Begin();
    Button.Display(0);
    Button.Display(56);
    TestEqual(TEXT("Reopening an entry never completes an old gesture"), Button.Take(), 0u);
    return true;
}

#endif
