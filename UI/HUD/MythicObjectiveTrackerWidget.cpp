// Copyright Stellar Games. All Rights Reserved.

#include "MythicObjectiveTrackerWidget.h"

#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "TimerManager.h"
#include "UI/MythicHUDLayout.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"

void UMythicObjectiveTrackerWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (!ObjectiveList) return;
    for (int32 Index = 0; Index < ObjectiveList->GetChildrenCount(); ++Index) {
        FMythicTrackedObjective Line;
        Line.Row = ObjectiveList->GetChildAt(Index);
        Line.Text = Cast<UTextBlock>(GetWidgetFromName(*FString::Printf(TEXT("Txt_Line_%d"), Index)));
        Line.Count = Cast<UTextBlock>(GetWidgetFromName(*FString::Printf(TEXT("Txt_Count_%d"), Index)));
        Line.Completed = Cast<UImage>(GetWidgetFromName(*FString::Printf(TEXT("Img_Done_%d"), Index)));
        if (!ensure(Line.Row && Line.Text && Line.Count && Line.Completed)) continue;
        Line.Row->SetVisibility(ESlateVisibility::Collapsed);
        Lines.Add(MoveTemp(Line));
    }
}

void UMythicObjectiveTrackerWidget::NativeConstruct() {
    Super::NativeConstruct();
    if (auto *Player = GetOwningPlayer<AMythicPlayerController>()) {
        Player->OnHudNotice.AddUniqueDynamic(this, &ThisClass::HandleNotice);
        if (auto *Tracker = Player->GetObjectiveTracker()) {
            Tracker->OnObjectivesChanged.AddUniqueDynamic(this, &ThisClass::ReconcileTasks);
            ReconcileTasks();
        }
    }
    RefreshRoot();
}

void UMythicObjectiveTrackerWidget::NativeDestruct() {
    if (auto *Player = GetOwningPlayer<AMythicPlayerController>()) {
        Player->OnHudNotice.RemoveDynamic(this, &ThisClass::HandleNotice);
        if (auto *Tracker = Player->GetObjectiveTracker()) {
            Tracker->OnObjectivesChanged.RemoveDynamic(this, &ThisClass::ReconcileTasks);
        }
    }
    for (auto &Line : Lines) {
        if (auto *World = GetWorld()) World->GetTimerManager().ClearTimer(Line.Expiry);
        UMythicUIManagerSubsystem::CancelTransition(Line.Row);
        Line.Row->SetVisibility(ESlateVisibility::Collapsed);
        Line.Notice = {};
        Line.LastChange = 0;
    }
    Super::NativeDestruct();
}

void UMythicObjectiveTrackerWidget::ReconcileTasks() {
    const auto *Player = GetOwningPlayer<AMythicPlayerController>();
    const auto *Tracker = Player ? Player->GetObjectiveTracker() : nullptr;
    if (!Tracker) return;
    const auto &Tasks = Tracker->GetActiveObjectives();
    for (int32 Index = 0; Index < Lines.Num(); ++Index) {
        const auto &Notice = Lines[Index].Notice;
        if (Notice.ObjectiveId && !Notice.bTerminal && !Tasks.ContainsByPredicate([&](const auto &Task) {
            return Task.TrackingId == Notice.ObjectiveId;
        })) RetireRow(Index);
    }

    // Replication can precede the HUD on entry. Fill the gaps without replaying announcements.
    for (const auto &Task : Tasks) {
        if (!Lines.ContainsByPredicate([](const auto &Line) { return !Line.LastChange; })) break;
        if (!Task.Definition || Task.bCompleted || Lines.ContainsByPredicate([&](const auto &Line) {
            return Line.LastChange && Line.Notice.ObjectiveId == Task.TrackingId;
        })) continue;
        PresentTask(Tracker->DescribeTask(Task));
    }
}

void UMythicObjectiveTrackerWidget::HandleNotice(const FMythicHudNotice &Notice) {
    if (!FMythicHudNoticeRules::GoesToObjectiveTracker(Notice.Kind) || Lines.IsEmpty()) return;
    PresentTask(Notice);
    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) Layout->PokeElement(this);
}

void UMythicObjectiveTrackerWidget::PresentTask(const FMythicHudNotice &Notice) {
    if (Lines.IsEmpty()) return;
    int32 Target = 0;
    for (int32 Index = 0; Index < Lines.Num(); ++Index) {
        const auto &Candidate = Lines[Index];
        if (Candidate.LastChange && Candidate.Notice.ObjectiveId == Notice.ObjectiveId) {
            Target = Index;
            break;
        }
        if (Candidate.ReuseBefore(Lines[Target])) Target = Index;
    }

    auto &Line = Lines[Target];
    GetWorld()->GetTimerManager().ClearTimer(Line.Expiry);
    const bool bReplacing = Line.Row->IsVisible() && (!Line.LastChange || Line.Notice.ObjectiveId != Notice.ObjectiveId);
    Line.Notice = Notice;
    Line.LastChange = ++ChangeNumber;
    if (bReplacing) {
        UMythicUIManagerSubsystem::Transition(Line.Row, ESlateVisibility::Collapsed,
            FSimpleDelegate::CreateUObject(this, &ThisClass::ShowRow, Target));
    } else {
        ShowRow(Target);
    }
}

void UMythicObjectiveTrackerWidget::ShowRow(int32 Index) {
    auto &Line = Lines[Index];
    const auto &Notice = Line.Notice;
    const auto &Style = FMythicUIStyle::Get();
    Line.Text->SetText(Notice.Text);
    Line.Text->SetColorAndOpacity(FSlateColor(Style.Ink));
    if (!Notice.bTerminal && Notice.Total > 1) {
        Line.Count->SetText(FText::Format(NSLOCTEXT("Mythic", "ObjectiveCount", "{0} / {1}"),
            FText::AsNumber(Notice.Count), FText::AsNumber(Notice.Total)));
        Line.Count->SetColorAndOpacity(FSlateColor(Style.InkSubtle));
        Line.Count->SetVisibility(ESlateVisibility::HitTestInvisible);
    } else {
        Line.Count->SetVisibility(ESlateVisibility::Collapsed);
    }
    Line.Completed->SetVisibility(Notice.bTerminal ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Notice.bTerminal) {
        GetWorld()->GetTimerManager().SetTimer(Line.Expiry,
            FTimerDelegate::CreateUObject(this, &ThisClass::RetireRow, Index),
            FMythicHudNoticeRules::LifetimeFor(Notice.Kind), false);
    }
    UMythicUIManagerSubsystem::Transition(Line.Row, ESlateVisibility::HitTestInvisible);
    RefreshRoot();
}

void UMythicObjectiveTrackerWidget::RetireRow(int32 Index) {
    auto &Line = Lines[Index];
    Line.Notice = {};
    Line.LastChange = 0;
    UMythicUIManagerSubsystem::Transition(Line.Row, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::RefreshRoot));
}

void UMythicObjectiveTrackerWidget::RefreshRoot() {
    const auto *First = Lines.FindByPredicate([](const auto &Line) { return Line.LastChange != 0; });
    TrackerRoot->SetVisibility(First ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const bool bSharedTitle = First && !First->Notice.Detail.IsEmpty() && !Lines.ContainsByPredicate([&](const auto &Line) {
        return Line.LastChange && !Line.Notice.Detail.EqualTo(First->Notice.Detail);
    });
    if (bSharedTitle) Txt_Title->SetText(First->Notice.Detail);
    Txt_Title->SetVisibility(bSharedTitle ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}
