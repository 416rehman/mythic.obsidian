// Copyright Stellar Games. All Rights Reserved.

#include "MythicObjectiveTrackerWidget.h"

#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "UI/Widgets/MythicClothImage.h"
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
        Line.TaskMark = Cast<UMythicClothImage>(GetWidgetFromName(*FString::Printf(TEXT("TaskMark_%d"), Index)));
        if (!ensure(Line.Row && Line.Text && Line.Count && Line.Completed && Line.TaskMark)) continue;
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
            Tracker->OnFollowedTaskChanged.AddUObject(this, &ThisClass::ReconcileTasks);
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
            Tracker->OnFollowedTaskChanged.RemoveAll(this);
        }
    }
    for (auto &Line : Lines) {
        if (auto *World = GetWorld()) World->GetTimerManager().ClearTimer(Line.Expiry);
        UMythicUIManagerSubsystem::CancelTransition(Line.Row);
        Line.Row->SetVisibility(ESlateVisibility::Collapsed);
        Line.Notice = {};
        Line.LastChange = 0;
        Line.bFollowed = false;
    }
    FollowedId = 0;
    Super::NativeDestruct();
}

void UMythicObjectiveTrackerWidget::ReconcileTasks() {
    const auto *Player = GetOwningPlayer<AMythicPlayerController>();
    const auto *Tracker = Player ? Player->GetObjectiveTracker() : nullptr;
    if (!Tracker) return;
    const auto &Tasks = Tracker->GetActiveObjectives();
    const auto *Followed = Tracker->GetFollowedTask();
    FollowedId = Followed ? Followed->TrackingId : 0;
    bool bFound = false;
    const bool bEmpty = !Lines.ContainsByPredicate([](const auto &Line) { return Line.LastChange != 0; });
    for (int32 Index = 0; Index < Lines.Num(); ++Index) {
        const auto &Line = Lines[Index];
        if (!Line.LastChange || Line.Notice.bTerminal) continue;
        const auto *Current = Tasks.FindByPredicate([&Line](const auto &Task) {
            return Task.TrackingId == Line.Notice.ObjectiveId;
        });
        if (!Current || Current->bCompleted || (Line.bFollowed && Line.Notice.ObjectiveId != FollowedId)) {
            RetireRow(Index);
            continue;
        }
        const bool bFollowing = Current->TrackingId == FollowedId;
        bFound |= bFollowing;
        const auto Updated = Tracker->DescribeTask(*Current);
        if (Updated.Text.IsEmptyOrWhitespace()) {
            RetireRow(Index);
        } else if (bFollowing != Line.bFollowed || Updated.Count != Line.Notice.Count || Updated.Total != Line.Notice.Total
                   || !Updated.Text.EqualTo(Line.Notice.Text) || !Updated.Detail.EqualTo(Line.Notice.Detail)) {
            PresentTask(Updated);
        }
    }

    if (Followed && !bFound) {
        PresentTask(Tracker->DescribeTask(*Followed));
    } else if (!Followed && bEmpty) {
        // A late join may have missed the live notice. Restore one disclosed step without announcing it again.
        for (int32 Index = Tasks.Num() - 1; Index >= 0; --Index) {
            const auto &Task = Tasks[Index];
            if (!Task.bCompleted && Task.Definition && PresentTask(Tracker->DescribeTask(Task))) break;
        }
    }
}

void UMythicObjectiveTrackerWidget::HandleNotice(const FMythicHudNotice &Notice) {
    if (!PresentTask(Notice)) return;
    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) Layout->PokeElement(this);
}

bool UMythicObjectiveTrackerWidget::PresentTask(const FMythicHudNotice &Notice) {
    if (!FMythicHudNoticeRules::GoesToObjectiveTracker(Notice.Kind) || !Notice.ObjectiveId
        || Notice.Text.IsEmptyOrWhitespace() || Lines.IsEmpty()) return false;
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
    Line.bFollowed = !Notice.bTerminal && Notice.ObjectiveId == FollowedId;
    Line.LastChange = ++ChangeNumber;
    if (bReplacing) {
        UMythicUIManagerSubsystem::Transition(Line.Row, ESlateVisibility::Collapsed,
            FSimpleDelegate::CreateUObject(this, &ThisClass::ShowRow, Target));
    } else {
        ShowRow(Target);
    }
    return true;
}

void UMythicObjectiveTrackerWidget::ShowRow(int32 Index) {
    auto &Line = Lines[Index];
    const auto &Notice = Line.Notice;
    const auto &Style = FMythicUIStyle::Get();
    Line.TaskMark->SetVisibility(Notice.bTerminal ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!Notice.bTerminal) {
        if (auto *Ink = Line.TaskMark->GetDynamicMaterial()) Ink->SetScalarParameterValue(TEXT("Sign"), Line.bFollowed);
        Line.TaskMark->Reveal();
    }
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
    if (!Line.bFollowed) {
        GetWorld()->GetTimerManager().SetTimer(Line.Expiry,
            FTimerDelegate::CreateUObject(this, &ThisClass::RetireRow, Index),
            FMythicHudNoticeRules::LifetimeFor(Notice.Kind), false);
    }
    UMythicUIManagerSubsystem::Transition(Line.Row, ESlateVisibility::HitTestInvisible);
    RefreshRoot();
}

void UMythicObjectiveTrackerWidget::RetireRow(int32 Index) {
    auto &Line = Lines[Index];
    GetWorld()->GetTimerManager().ClearTimer(Line.Expiry);
    Line.Notice = {};
    Line.bFollowed = false;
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
