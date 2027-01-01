// Copyright Stellar Games. All Rights Reserved.

#include "MythicJournalPageWidget.h"

#include "CommonActionWidget.h"
#include "CommonInputSettings.h"
#include "CommonTextBlock.h"
#include "Components/ListView.h"
#include "Components/OverlaySlot.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Framework/Application/SlateApplication.h"
#include "ICommonInputModule.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicCollectionBar.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "World/LivingWorld/LivingWorldReplication.h"

#define LOCTEXT_NAMESPACE "MythicJournal"

namespace MythicJournal {
    // Only visible steps and index rows need localised numbers.
    FText FLine::DetailText() const {
        return Required > 1 ? FText::AsNumber(Current) : Detail;
    }

    FText FLine::GoalText() const {
        return Required > 1 ? FText::Format(LOCTEXT("Goal", "/ {0}"), FText::AsNumber(Required)) : FText::GetEmpty();
    }

    FText FPageRange::Text() const {
        if (IsEmpty()) return FText::GetEmpty();
        return FText::Format(LOCTEXT("Range", "{0}–{1} / {2}"),
            FText::AsNumber(First), FText::AsNumber(Last), FText::AsNumber(Total));
    }

    static void AddTask(FPage &Page, const FObjectiveProgress &Progress, bool bActive) {
        const auto &Task = *Progress.Definition;
        const auto Text = Task.GetCalloutText(Progress.bCompleted);
        if (Text.IsEmptyOrWhitespace()) return;

        auto &Line = Page.Lines.AddDefaulted_GetRef();
        Line.Caption = Text;
        Line.bOptional = Task.bOptional;
        if (Progress.bCompleted) {
            Line.Mark = EMark::Complete;
        } else if (bActive) {
            Line.Task = Progress.TrackingId;
            Line.Activity = Task.GetActivityTag();
            if (Task.bOptional) Line.Mark = EMark::Optional;
            Line.Current = Progress.CurrentCount;
            Line.Required = Task.RequiredCount;
        } else {
            Line.Mark = EMark::Lost;
        }
    }

    void Paginate(TArray<FPage> &Book, int32 PerSheet) {
        const int32 Limit = FMath::Clamp(PerSheet, 1, 12);
        TArray<FPage> Sheets;
        Sheets.Reserve(Book.Num());
        for (FPage &Source : Book) {
            const int32 Total = Source.Lines.Num();
            if (Total <= Limit) {
                Sheets.Add(MoveTemp(Source));
                continue;
            }
            for (int32 First = 0; First < Total; First += Limit) {
                const int32 Last = FMath::Min(First + Limit, Total);
                FPage &Page = Sheets.AddDefaulted_GetRef();
                Page.Subject = Source.Subject;
                Page.Subject.Sheet = First / Limit;
                Page.Title = Source.Title;
                Page.Story = Source.Story;
                Page.Range = {First + 1, Last, Total};
                Page.Lines.Reserve(Last - First);
                for (int32 I = First; I < Last; ++I) Page.Lines.Add(MoveTemp(Source.Lines[I]));
            }
        }
        Book = MoveTemp(Sheets);
    }

    TArray<FPage> Read(TConstArrayView<FMythicQuestJournalEntry> Journal, TConstArrayView<FObjectiveProgress> Tasks) {
        TMap<const UObjectiveDefinition *, const FObjectiveProgress *> Granted;
        for (const auto &Task : Tasks) {
            if (Task.Definition && Task.TrackingId) Granted.Add(Task.Definition, &Task);
        }

        TArray<FPage> Result;
        TSet<const UObjectiveDefinition *> InQuest;
        for (const auto &Entry : Journal) {
            const auto *Quest = Entry.Quest.Get();
            if (!Quest || Entry.State == EMythicQuestState::NotStarted) continue;
            FPage Page;
            Page.Subject.Quest = Entry.Quest;
            Page.Title.Caption = Quest->JournalTitle;
            Page.Story = Quest->JournalText;
            const bool bActive = Entry.State == EMythicQuestState::Active;
            // The authored order includes steps the server may not have given to this player.
            for (const auto &Task : Quest->Tasks) {
                if (const auto *Progress = Granted.FindRef(Task)) {
                    InQuest.Add(Task);
                    AddTask(Page, *Progress, bActive);
                }
            }
            if (Page.Title.Caption.IsEmptyOrWhitespace()) {
                if (Page.Lines.IsEmpty() && Page.Story.IsEmptyOrWhitespace()) continue;
                Page.Title.Caption = Page.Lines.IsEmpty() ? LOCTEXT("Unnamed", "Notes") : Page.Lines[0].Caption;
            }
            if (!bActive) {
                const bool bDone = Entry.State == EMythicQuestState::Completed;
                Page.Title.Mark = bDone ? EMark::Complete : EMark::Lost;
                Page.Title.Detail = bDone ? LOCTEXT("Completed", "Completed") : LOCTEXT("Failed", "Failed");
            }
            Result.Add(MoveTemp(Page));
        }

        Result.StableSort([](const FPage &A, const FPage &B) {
            if (A.Title.Mark != B.Title.Mark) return A.Title.Mark < B.Title.Mark;
            return A.Title.Caption.CompareTo(B.Title.Caption) < 0;
        });

        FPage Separate;
        for (const auto &Task : Tasks) {
            if (Task.Definition && Task.TrackingId && !InQuest.Contains(Task.Definition)) AddTask(Separate, Task, true);
        }
        if (!Separate.Lines.IsEmpty()) {
            Separate.Lines.StableSort([](const FLine &A, const FLine &B) {
                return A.Task && !B.Task;
            });
            Separate.Title.Caption = LOCTEXT("Tasks", "Tasks");
            const bool bFinished = Separate.Lines[0].Task == 0;
            if (bFinished) Separate.Title.Mark = EMark::Complete;
            Result.Insert(MoveTemp(Separate), bFinished ? Result.Num() : 0);
        }
        return Result;
    }
}

using MythicJournal::EMark;
using MythicJournal::FPage;
using MythicJournal::FLine;
using MythicJournal::FSubject;

namespace {
    // CommonUI can leave focus on the button inside the row.
    bool Reading(const UWidget &Widget, APlayerController *Player) {
        return Widget.HasUserFocus(Player) || Widget.HasUserFocusedDescendants(Player);
    }

    void Note(UCommonTextBlock &Block, const FText &Text) {
        Block.SetText(Text);
        Block.SetVisibility(Text.IsEmptyOrWhitespace() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }
}

bool UMythicJournalLeaf::Match(const FPage &Source, TConstArrayView<FString> Words) {
    MatchingLine = INDEX_NONE;
    Heading = Source.Title;
    Range = Source.Range;
    if (!Range.IsEmpty() && !Subject.Quest.IsValid() && !Subject.Faction.IsValid()) {
        Heading.Caption = Source.Lines[0].Caption;
    }
    if (Words.IsEmpty()) return true;

    // The quest name can qualify a step. Adjacent steps may have nothing to do with each other.
    const auto &Title = Source.Title;
    TArray<FStringView, TInlineAllocator<4>> Required;
    for (const FString &Word : Words) {
        if (!Title.Caption.ToString().Contains(Word) && !Title.Detail.ToString().Contains(Word)
            && !Source.Story.ToString().Contains(Word)) Required.Add(Word);
    }
    if (Required.IsEmpty()) return true;

    MatchingLine = Source.Lines.IndexOfByPredicate([&Required](const FLine &Line) {
        const FStringView Text(Line.Caption.ToString());
        for (FStringView Word : Required) {
            if (!Text.Contains(Word, ESearchCase::IgnoreCase)) return false;
        }
        return true;
    });
    if (MatchingLine == INDEX_NONE) return false;
    const FText &Caption = Source.Lines[MatchingLine].Caption;
    if (Subject.Quest.IsValid() || Subject.Faction.IsValid()) {
        Heading.Detail = Caption;
        Range = {};
    } else {
        Heading.Caption = Caption;
    }
    return true;
}

void UMythicJournalIndexRow::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    Write(*CastChecked<UMythicJournalLeaf>(Object));
}

void UMythicJournalIndexRow::Write(const UMythicJournalLeaf &Leaf) {
    Caption->SetText(Leaf.Heading.Caption);
    Note(*Detail, Leaf.Range.IsEmpty() ? Leaf.Heading.Detail : Leaf.Range.Text());
    StandingHeading->SetVisibility(Leaf.bStartsStanding ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (auto *Ink = Mark->GetDynamicMaterial()) {
        Ink->SetScalarParameterValue(TEXT("Sign"), static_cast<float>(Leaf.Heading.Mark));
    }
}

void UMythicJournalLine::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (!Glyph) return;
    FMythicActionRim::Attach(*Glyph);
    Glyph->SetEnhancedInputAction(ICommonInputModule::GetSettings().GetEnhancedInputClickAction());
    OnFocusReceived().AddUObject(this, &ThisClass::RefreshCommand, true);
    OnFocusLost().AddUObject(this, &ThisClass::RefreshCommand, false);
}

void UMythicJournalLine::NativeOnPressed() {
    Press.Begin();
    Super::NativeOnPressed();
}

void UMythicJournalLine::Retire() {
    Press.Display(0);
    SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicJournalLine::RefreshCommand(bool bFocused) {
    UMythicUIManagerSubsystem::Transition(Command, TaskId() && bFocused
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicJournalLine::Write(const FLine &Line) {
    Press.Display(Line.Task);
    Caption->SetText(Line.Caption);
    Note(*Detail, Line.DetailText());
    Note(*Goal, Line.GoalText());
    if (Optional) Optional->SetVisibility(Line.bOptional ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (CoinGroup) {
        CoinGroup->SetVisibility(Line.Coins > 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        if (Line.Coins > 0) Coins->SetText(FText::AsNumber(Line.Coins));
    }
    if (KeyRoom) KeyRoom->SetVisibility(TaskId() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Verb) {
        Verb->SetText(Line.Mark == EMark::Pin ? LOCTEXT("Unfollow", "Unfollow") : LOCTEXT("Follow", "Follow"));
        RefreshCommand(Reading(*this, GetOwningPlayer()));
    }
    if (auto *Ink = Mark->GetDynamicMaterial()) {
        const auto *Cell = ActivityCells.Find(Line.Activity);
        Ink->SetScalarParameterValue(TEXT("Activity"), Cell ? static_cast<float>(*Cell) : -1.f);
        Ink->SetScalarParameterValue(TEXT("Sign"), static_cast<float>(Line.Mark));
    }
    SetVisibility(ESlateVisibility::Visible);
}

void UMythicJournalPageWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Find->Connect(*Index);
    Find->MatchEntry.BindWeakLambda(this, [this](UObject *Item, TConstArrayView<FString> Words) {
        auto &Leaf = *CastChecked<UMythicJournalLeaf>(Item);
        return Pages.IsValidIndex(Leaf.Page) && Leaf.Match(Pages[Leaf.Page], Words);
    });
    Find->OnFilterChanged.BindUObject(this, &ThisClass::RefreshMatches, false);
    Find->PageSource.BindWeakLambda(this, [this]() -> UListView * {
        return IsActivated() && Find->IsVisible() ? Index.Get() : nullptr;
    });
    Index->OnItemSelectionChanged().AddUObject(this, &ThisClass::OnPageSelected);
    Index->OnItemClicked().AddUObject(this, &ThisClass::OpenSubject);
}

FReply UMythicJournalPageWidget::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (Find->IsVisible()) {
        if (Find->PreviewShortcut(Event)) return FReply::Handled();
        if (Find->IsSearching() && FSlateApplication::Get().GetNavigationActionFromKey(Event) == EUINavigationAction::Back) {
            if (!Event.IsRepeat()) Find->HandleBack();
            return FReply::Handled();
        }
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

bool UMythicJournalPageWidget::TryHandleNestedBackAction() {
    return Find->IsVisible() && Find->HandleBack();
}

void UMythicJournalPageWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    const auto *PC = Cast<AMythicPlayerController>(GetOwningPlayer());
    auto *PS = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    Journal = PS ? PS->GetQuestJournal() : nullptr;
    Reputation = PS ? PS->GetReputation() : nullptr;
    Tracker = PC ? PC->GetObjectiveTracker() : nullptr;
    if (Journal.IsValid()) Journal->OnQuestsChanged.AddDynamic(this, &ThisClass::HandleJournalChanged);
    if (Reputation.IsValid()) Reputation->OnChanged.AddUObject(this, &ThisClass::HandleJournalChanged);
    if (Tracker.IsValid()) {
        Tracker->OnObjectivesChanged.AddDynamic(this, &ThisClass::HandleJournalChanged);
        Tracker->OnFollowedTaskChanged.AddUObject(this, &ThisClass::HandleJournalChanged);
    }
    ReadJournal();
}

void UMythicJournalPageWidget::Unbind() {
    bReadPending = false;
    if (Journal.IsValid()) Journal->OnQuestsChanged.RemoveDynamic(this, &ThisClass::HandleJournalChanged);
    if (Reputation.IsValid()) Reputation->OnChanged.RemoveAll(this);
    if (Tracker.IsValid()) {
        Tracker->OnObjectivesChanged.RemoveDynamic(this, &ThisClass::HandleJournalChanged);
        Tracker->OnFollowedTaskChanged.RemoveAll(this);
    }
    for (const auto &Step : Steps) Step->Retire();
    Find->Reset();
    Journal.Reset();
    Tracker.Reset();
    Reputation.Reset();
    Current = INDEX_NONE;
}

void UMythicJournalPageWidget::NativeOnDeactivated() {
    Unbind();
    Super::NativeOnDeactivated();
}

void UMythicJournalPageWidget::NativeDestruct() {
    Unbind();
    Super::NativeDestruct();
}

void UMythicJournalPageWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    LinePool.ReleaseAllSlateResources();
}

void UMythicJournalPageWidget::AppendStanding() {
    if (!Reputation.IsValid()) return;
    const auto *World = AMythicLivingWorldReplicator::ForWorld(GetWorld());
    FNumberFormattingOptions Signed;
    Signed.SetAlwaysSign(true).SetMaximumFractionalDigits(0);
    for (const auto &Known : Reputation->GetRows()) {
        if (!Known.Faction.IsValid()) continue;
        auto &Page = Pages.AddDefaulted_GetRef();
        Page.Subject.Faction = Known.Faction;
        const auto *People = World ? World->GetFactionProxy(Known.Faction) : nullptr;
        Page.Title.Caption = People && !People->DisplayName.IsEmptyOrWhitespace()
            ? People->DisplayName : LOCTEXT("Unknown", "Unknown people");
        Page.Title.Mark = Known.bWanted ? EMark::Lost : EMark::Faction;
        Page.Title.Detail = Reputation->GetWord(Known.Faction).Name;
        Page.Title.Coins = Known.Bounty;
        if (Known.bWanted) {
            Page.Title.Detail = FText::Format(LOCTEXT("Wanted", "Wanted · {0}"), Page.Title.Detail);
            Page.Story = LOCTEXT("Hunted", "Their guards are looking for you. Surrender to a guard or stay out of sight.");
        } else if (Known.Bounty > 0) {
            Page.Story = LOCTEXT("Debt", "Pay a guard before they come to collect.");
        }
        for (const auto &Deed : Known.Deeds) {
            const auto Name = UMythicRelationsAndLawSettings::Get().NameDeed(Deed);
            if (Name.IsEmptyOrWhitespace()) continue;
            auto &Line = Page.Lines.AddDefaulted_GetRef();
            Line.Caption = Name;
            Line.Detail = FText::AsNumber(Deed.Standing, &Signed);
            Line.Mark = Deed.Standing < 0.f ? EMark::Lost : EMark::Gain;
            Line.Coins = Deed.Coins;
        }
    }
}

UMythicJournalLine &UMythicJournalPageWidget::LineAt(int32 Position) {
    if (Steps.IsValidIndex(Position)) return *Steps[Position];
    auto *Row = LinePool.GetOrCreateInstance<UMythicJournalLine>(StepClass);
    Steps.Add(Row);
    TaskList->AddChild(Row);
    Row->SetIsFocusable(true);
    Row->OnFocusReceived().AddWeakLambda(this, [this, Row] {
        if (bUpdating) return;
        const auto *Settings = UMythicUserSettings::Get();
        Transcript->ScrollWidgetIntoView(Row, !Settings || !Settings->GetReducedInterfaceMotion());
    });
    Row->OnClicked().AddUObject(this, &ThisClass::Follow, Row);
    return *Row;
}

int32 UMythicJournalPageWidget::FindPage(const FSubject &Subject) const {
    return Pages.IndexOfByPredicate([&Subject](const FPage &Page) { return Page.Subject == Subject; });
}

UWidget *UMythicJournalPageWidget::NativeGetDesiredFocusTarget() const {
    if (Find->IsVisible() && Find->HasControlsFocus()) return Find->FocusedControl();
    if (Pages.IsValidIndex(Current)) {
        if (Card_Quests->IsVisible()) return Index;
        if (auto *Step = FirstStep()) return Step;
    }
    if (Find->IsVisible()) return Find->EmptyTarget();
    return Super::NativeGetDesiredFocusTarget();
}

void UMythicJournalPageWidget::BuildIndex() {
    TMap<FSubject, UMythicJournalLeaf *> Existing;
    for (UMythicJournalLeaf *Leaf : Leaves) Existing.Add(Leaf->Subject, Leaf);
    Leaves.Reset(Pages.Num());
    TArray<FMythicCollectionChoice> Choices;
    Choices.Reserve(Pages.Num());
    bool bLong = false;
    for (int32 I = 0; I < Pages.Num(); ++I) {
        const FPage &Page = Pages[I];
        auto *Leaf = Existing.FindRef(Page.Subject);
        if (!Leaf) Leaf = NewObject<UMythicJournalLeaf>(this);
        Leaves.Add(Leaf);
        Leaf->Subject = Page.Subject;
        Leaf->Page = I;
        Leaf->bStartsStanding = I && Page.Subject.Faction.IsValid() && !Pages[I - 1].Subject.Faction.IsValid();
        bLong |= !Page.Range.IsEmpty();
        Choices.Emplace(Leaf, FText::GetEmpty());
    }
    Find->SetVisibility(bLong || Pages.Num() > LinesPerLeaf || Find->IsFiltered() || Find->HasControlsFocus()
        ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    Find->Present(MoveTemp(Choices));
    Index->SetNavigationRuleBase(EUINavigation::Up, Find->IsVisible() ? EUINavigationRule::Escape : EUINavigationRule::Stop);
    const bool bIndex = Pages.Num() > 1 || Find->IsVisible() || (Pages.Num() == 1 && Pages[0].Lines.IsEmpty());
    Card_Quests->SetVisibility(bIndex ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    const auto Margin = bIndex ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible;
    LeadingSpace->SetVisibility(Margin);
    TrailingSpace->SetVisibility(Margin);
    ChapterQuill->SetVisibility(Margin);
    if (auto *ReadingSlot = Cast<UOverlaySlot>(DetailRail->Slot)) {
        ReadingSlot->SetHorizontalAlignment(bIndex ? HAlign_Fill : HAlign_Center);
        ReadingSlot->SetVerticalAlignment(bIndex ? VAlign_Fill : VAlign_Center);
    }
}

void UMythicJournalPageWidget::RefreshMatches(bool bRebuilt) {
    if (bUpdating && !bRebuilt) return;
    TGuardValue<bool> Updating(bUpdating, true);
    const auto &Matches = Find->Matches();
    for (auto *Entry : Index->GetDisplayedEntryWidgets()) {
        auto *Row = CastChecked<UMythicJournalIndexRow>(Entry);
        if (const auto *Leaf = Row->GetListItem<UMythicJournalLeaf>()) Row->Write(*Leaf);
    }
    if (Index->GetListItems() != Matches) Index->SetListItems(Matches);
    const bool bEmpty = Matches.IsEmpty();
    EmptyState_Journal->SetVisibility(bEmpty ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    DetailRail->SetVisibility(bEmpty ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
    if (bEmpty) {
        for (const auto &Step : Steps) Step->Retire();
        Title_Journal->SetText(Find->IsFiltered() ? LOCTEXT("Nothing", "No matches") : LOCTEXT("Blank", "No entries yet"));
        Txt_Empty->SetText(Find->IsFiltered() ? LOCTEXT("Shorter", "Try fewer words.")
            : LOCTEXT("New", "Your tasks and faction standing will appear here."));
        Current = INDEX_NONE;
        return;
    }

    const int32 Saved = Selection ? FindPage(*Selection) : INDEX_NONE;
    const int32 Wanted = !bRebuilt && !Find->IsFiltered() && Saved != INDEX_NONE ? Saved : Current;
    auto *Leaf = Leaves.IsValidIndex(Wanted) && Matches.Contains(Leaves[Wanted].Get())
        ? Leaves[Wanted].Get() : CastChecked<UMythicJournalLeaf>(Matches[0]);
    const bool bTurn = Current != Leaf->Page || (bRebuilt && (!Selection || *Selection != Leaf->Subject));
    Current = Leaf->Page;
    if (Index->GetSelectedItem() != Leaf) Find->Reveal(Leaf);
    ShowEntry(bTurn, !bRebuilt || Find->IsSearching());
}

void UMythicJournalPageWidget::HandleJournalChanged() {
    // One host action can update a quest, its steps and standing in the same frame.
    if (bReadPending || !IsActivated()) return;
    bReadPending = true;
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this] {
        if (bReadPending) ReadJournal();
    }));
}

void UMythicJournalPageWidget::ReadJournal() {
    bReadPending = false;
    if (bUpdating || !IsActivated() || !StepClass) return;
    TGuardValue<bool> Updating(bUpdating, true);
    auto *Player = GetOwningPlayer();
    const bool bAtIndex = Reading(*Index, Player);
    const auto *Focused = Steps.FindByPredicate([Player](const auto &Line) { return Reading(*Line, Player); });
    const uint32 ReadingId = Focused ? (*Focused)->TaskId() : 0;
    const bool bOnPage = bAtIndex || Focused || HasUserFocus(Player);
    const auto Previous = Pages.IsValidIndex(Current) ? TOptional<FSubject>(Pages[Current].Subject) : Selection;
    const auto *Chosen = Tracker.IsValid() ? Tracker->GetFollowedTask() : nullptr;

    Pages = MythicJournal::Read(Journal.IsValid() ? MakeConstArrayView(Journal->GetQuests()) : TConstArrayView<FMythicQuestJournalEntry>(),
        Tracker.IsValid() ? MakeConstArrayView(Tracker->GetActiveObjectives()) : TConstArrayView<FObjectiveProgress>());
    const int32 Work = Pages.Num();
    AppendStanding();
    const int32 Subjects = Pages.Num();
    MythicJournal::Paginate(Pages, LinesPerLeaf);

    // A host update can move the focused task to another page.
    int32 Marked = INDEX_NONE;
    Current = Previous ? FindPage(*Previous) : INDEX_NONE;
    for (int32 I = 0; I < Pages.Num(); ++I) {
        auto &Page = Pages[I];
        for (auto &Line : Page.Lines) {
            if (ReadingId && ReadingId == Line.Task) Current = I;
            if (Chosen && Line.Task == Chosen->TrackingId) {
                Line.Mark = Page.Title.Mark = EMark::Pin;
                Marked = I;
            }
        }
    }
    if (Current == INDEX_NONE) Current = Marked;
    if (!Subjects) Selection.Reset();
    BuildIndex();
    Hdr_Quests->SetText(!Work && Subjects ? LOCTEXT("Standing", "Standing") : LOCTEXT("Index", "Entries"));
    Note(*IndexCount, Subjects <= 1 || Find->IsVisible() ? FText::GetEmpty() : FText::AsNumber(Subjects));
    RefreshMatches(true);

    if (ReadingId && Pages.IsValidIndex(Current)) {
        for (int32 I = 0; I < Pages[Current].Lines.Num(); ++I) {
            if (Steps[I]->TaskId() == ReadingId) {
                if (!Reading(*Steps[I], Player)) Steps[I]->SetUserFocus(Player);
                Transcript->ScrollWidgetIntoView(Steps[I], false);
                return;
            }
        }
    }
    if (bOnPage) {
        UWidget *Target = NativeGetDesiredFocusTarget();
        if (!Target) Target = this;
        if (!Reading(*Target, Player)) Target->SetUserFocus(Player);
    }
}

void UMythicJournalPageWidget::ShowEntry(bool bTurning, bool bSearching) {
    const auto &Page = Pages[Current];
    if (!Find->IsFiltered()) Selection = Page.Subject;
    const bool bFaction = Page.Subject.Faction.IsValid();
    Index->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Stop);
    Note(*SheetNumber, Page.Range.Text());
    Note(*Txt_QuestTitle, Page.Title.Caption);
    Note(*Txt_QuestState, Page.Title.Detail);
    Note(*Txt_QuestBody, Page.Story);
    Debt->SetVisibility(Page.Title.Coins ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Page.Title.Coins) Bounty->SetText(FText::AsNumber(Page.Title.Coins));
    const int32 Total = Page.Lines.Num();
    Note(*Hdr_Tasks, !Total || (!bFaction && !Page.Subject.Quest.IsValid()) ? FText::GetEmpty()
        : bFaction ? LOCTEXT("Deeds", "What they remember") : LOCTEXT("Steps", "Tasks"));
    for (int32 I = 0; I < Total; ++I) {
        auto &Row = LineAt(I);
        Row.Write(Page.Lines[I]);
        if (Card_Quests->IsVisible()) Row.SetNavigationRuleExplicit(EUINavigation::Left, Index);
        else Row.SetNavigationRuleBase(EUINavigation::Left, EUINavigationRule::Stop);
    }
    for (int32 I = Total; I < Steps.Num(); ++I) Steps[I]->Retire();
    if (auto *Step = FirstStep()) Index->SetNavigationRuleExplicit(EUINavigation::Right, Step);
    if (bTurning || bSearching) {
        const int32 Match = Leaves[Current]->MatchingLine;
        if (Match != INDEX_NONE) Transcript->ScrollWidgetIntoView(Steps[Match], false);
        else Transcript->ScrollToStart();
    }
    if (bTurning) {
        UMythicUIManagerSubsystem::CancelTransition(Chapter);
        Chapter->SetRenderOpacity(0.f);
        UMythicUIManagerSubsystem::Transition(Chapter, ESlateVisibility::SelfHitTestInvisible);
    }
}

void UMythicJournalPageWidget::OnPageSelected(UObject *Item) {
    const auto *Leaf = Cast<UMythicJournalLeaf>(Item);
    if (bUpdating || !Leaf || !Leaves.IsValidIndex(Leaf->Page) || Leaves[Leaf->Page] != Leaf) return;
    TurnTo(Leaf->Page);
}

void UMythicJournalPageWidget::TurnTo(int32 Page) {
    if (!Pages.IsValidIndex(Page)) return;
    TGuardValue<bool> Updating(bUpdating, true);
    if (Index->GetSelectedItem() != Leaves[Page]) Find->Reveal(Leaves[Page]);
    if (Current == Page) return;
    const bool bBack = Page < Current;
    Current = Page;
    ShowEntry(true);
    UMythicInterfaceAudioSubsystem::Respond(this, bBack ? EMythicInterfaceSound::LeafBack : EMythicInterfaceSound::Leaf);
}

void UMythicJournalPageWidget::OpenSubject(UObject *Item) {
    OnPageSelected(Item);
    if (bUpdating || !Leaves.IsValidIndex(Current) || Leaves[Current] != Item) return;
    if (auto *Step = FirstStep()) Step->SetUserFocus(GetOwningPlayer());
}

UMythicJournalLine *UMythicJournalPageWidget::FirstStep() const {
    const auto &Lines = Pages[Current].Lines;
    if (Lines.IsEmpty()) return nullptr;
    const int32 Match = Leaves[Current]->MatchingLine;
    if (Steps.IsValidIndex(Match)) return Steps[Match];
    const int32 First = Lines.IndexOfByPredicate([](const FLine &Line) { return Line.Task != 0; });
    const int32 Position = First == INDEX_NONE ? 0 : First;
    return Steps.IsValidIndex(Position) ? Steps[Position].Get() : nullptr;
}

void UMythicJournalPageWidget::Follow(UMythicJournalLine *Line) {
    const uint32 Target = Line->TakeTask();
    if (!Target || !IsActivated() || !Tracker.IsValid()) return;
    const auto *Followed = Tracker->GetFollowedTask();
    const bool bClear = Followed && Followed->TrackingId == Target;
    if (Tracker->FollowTask(bClear ? 0 : Target)) {
        UMythicInterfaceAudioSubsystem::Respond(this, bClear ? EMythicInterfaceSound::QuillLift : EMythicInterfaceSound::Quill);
    }
}

void UMythicJournalPageWidget::SelectQuest(UMythicQuestDefinition *Quest) {
    TurnTo(FindPage({Quest, {}}));
}

void UMythicJournalPageWidget::SelectFaction(FMythicFactionId Faction) {
    TurnTo(FindPage({{}, Faction}));
}

#undef LOCTEXT_NAMESPACE
