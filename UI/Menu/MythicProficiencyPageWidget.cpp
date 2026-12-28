// Copyright Stellar Games. All Rights Reserved.

#include "MythicProficiencyPageWidget.h"

#include "CommonTextBlock.h"
#include "Components/DynamicEntryBox.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/ScrollBox.h"
#include "GAS/MythicStatComponent.h"
#include "GameFramework/PlayerState.h"
#include "Player/MythicPlayerController.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicBarWidget.h"

#define LOCTEXT_NAMESPACE "MythicProficiencies"

void UMythicProficiencyVM::Refresh(const UProficiencyComponent &Owner) {
    Progress = Owner.GetSummary(RosterIndex);
    UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Progress);
}

void UMythicProficiencyEntry::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    if (Model.IsValid()) Model->RemoveAllFieldValueChangedDelegates(this);
    auto *Entry = CastChecked<UMythicProficiencyVM>(Object);
    Model = Entry;
    const auto Field = UMythicProficiencyVM::FFieldNotificationClassDescriptor::Progress;
    Entry->AddFieldValueChangedDelegate(Field, INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(
        this, &ThisClass::UpdateRank));
    GroupName->SetText(Entry->Heading);
    GroupName->SetVisibility(Entry->Heading.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Tool->SetBrushFromSoftTexture(Entry->Progress.Icon, false);
    TrackName->SetText(Entry->Progress.Name);
    UpdateRank(Entry, Field);
    Highlight(IsListItemSelected());
}

void UMythicProficiencyEntry::NativeOnEntryReleased() {
    if (Model.IsValid()) Model->RemoveAllFieldValueChangedDelegates(this);
    Model.Reset();
    Super::NativeOnEntryReleased();
}

void UMythicProficiencyEntry::UpdateRank(UObject *Source, UE::FieldNotification::FFieldId) {
    Rank->SetText(FText::AsNumber(CastChecked<UMythicProficiencyVM>(Source)->Progress.Level));
}

void UMythicProficiencyEntry::NativeOnItemSelectionChanged(bool bSelected) {
    Super::NativeOnItemSelectionChanged(bSelected);
    Highlight(bSelected);
}

void UMythicProficiencyEntry::Highlight(bool bSelected) {
    const auto &Style = FMythicUIStyle::Get();
    TrackName->SetStyle(bSelected ? SelectedFace : NormalFace);
    TrackName->SetColorAndOpacity(bSelected ? Style.Caution : Style.Ink);
    Rank->SetColorAndOpacity(bSelected ? Style.Caution : Style.InkSubtle);
    Tool->SetColorAndOpacity(bSelected ? Style.Caution : Style.Ink);
}

void UMythicMilestoneLine::Present(const FProficiencyMilestonePreview &Preview, int32 Current, int32 Next) {
    const auto &Style = FMythicUIStyle::Get();
    const bool bReached = Preview.Level <= Current;
    const bool bNext = Preview.Level == Next;
    Reached->SetVisibility(bReached ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Ahead->SetVisibility(bNext ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Threshold->SetText(FText::AsNumber(Preview.Level));
    Threshold->SetColorAndOpacity(bNext ? Style.Caution : Style.InkSubtle);
    MilestoneName->SetText(Preview.Name);
    MilestoneName->SetVisibility(Preview.Name.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    MilestoneName->SetColorAndOpacity(bNext ? Style.Caution : bReached ? Style.Ink : Style.InkSubtle);
    Benefits->SetText(Preview.Benefits);
    Benefits->SetColorAndOpacity(bNext ? Style.Ink : Style.InkSubtle);
    Benefits->SetVisibility(Preview.Benefits.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UMythicProficiencyPageWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Trades->OnItemSelectionChanged().AddUObject(this, &ThisClass::SelectTrade);
}

void UMythicProficiencyPageWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (const auto *Player = GetOwningPlayer<AMythicPlayerController>()) {
        Progression = Player->GetProficiencyComponent();
        Stats = UMythicStatComponent::Find(UMythicCombatComponent::Find(Player->PlayerState));
    }
    if (Progression.IsValid()) Progression->OnRosterChanged.AddUObject(this, &ThisClass::ReadRoster);
    if (Stats.IsValid()) Stats->OnStatChanged.AddUObject(this, &ThisClass::HandleStatChanged);
    ReadRoster();
}

void UMythicProficiencyPageWidget::NativeOnDeactivated() {
    if (Stats.IsValid()) Stats->OnStatChanged.RemoveAll(this);
    if (Progression.IsValid()) Progression->OnRosterChanged.RemoveAll(this);
    UMythicUIManagerSubsystem::CancelTransition(Transcript);
    Stats.Reset();
    Progression.Reset();
    ByExperience.Reset();
    DisplayedTrade = {};
    Super::NativeOnDeactivated();
}

UWidget *UMythicProficiencyPageWidget::NativeGetDesiredFocusTarget() const {
    if (Trades && Trades->GetNumItems()) return EntryOrList(Trades);
    return Super::NativeGetDesiredFocusTarget();
}

void UMythicProficiencyPageWidget::ReadRoster() {
    ByExperience.Reset();
    TArray<UMythicProficiencyVM *> Unplaced;
    auto *Component = Progression.Get();
    if (Component) {
        Unplaced.Reserve(Component->Proficiencies.Num());
        for (int32 Index = 0; Index < Component->Proficiencies.Num(); ++Index) {
            const auto &Track = Component->Proficiencies[Index];
            if (!Track.Definition) continue;
            auto *Row = NewObject<UMythicProficiencyVM>(this);
            Row->RosterIndex = Index;
            Row->Refresh(*Component);
            Unplaced.Add(Row);
            ByExperience.Add(Track.GetProgressAttribute(), Row);
        }
    }

    TArray<UMythicProficiencyVM *> Rows;
    Rows.Reserve(Unplaced.Num());
    for (const auto &Family : Families) {
        const int32 First = Rows.Num();
        for (const auto Tag : Family.Tracks) {
            const int32 Index = Unplaced.IndexOfByPredicate([Tag](const auto *Row) { return Row->Progress.TrackTag == Tag; });
            if (Index == INDEX_NONE) continue;
            if (Rows.Num() == First) Unplaced[Index]->Heading = Family.Label;
            Rows.Add(Unplaced[Index]);
            Unplaced.RemoveAt(Index, 1, EAllowShrinking::No);
        }
    }
    if (!Unplaced.IsEmpty() && !Rows.IsEmpty()) Unplaced[0]->Heading = LOCTEXT("Other", "Other pursuits");
    Rows.Append(Unplaced);
    const auto *Kept = Rows.FindByPredicate([this](const auto *Row) { return Row->Progress.TrackTag == SelectedTrade; });
    Trades->SetListItems(Rows);
    Empty->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Rows.IsEmpty()) {
        UMythicUIManagerSubsystem::Transition(Transcript, ESlateVisibility::Collapsed);
        return;
    }
    auto *Pick = Kept ? *Kept : Rows[0];
    Trades->SetSelectedItem(Pick);
    Trades->RequestScrollItemIntoView(Pick);
    if (IsActivated()) RequestRefreshFocus();
}

void UMythicProficiencyPageWidget::SelectTrade(UObject *Object) {
    if (!Object || !IsActivated()) return;
    SelectedTrade = CastChecked<UMythicProficiencyVM>(Object)->Progress.TrackTag;
    if (!DisplayedTrade.IsValid()) {
        OpenTrade();
        return;
    }
    UMythicUIManagerSubsystem::Transition(Transcript, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::OpenTrade));
}

void UMythicProficiencyPageWidget::OpenTrade() {
    const auto *Row = Trades->GetSelectedItem<UMythicProficiencyVM>();
    if (!Row || !IsActivated()) return;
    const auto &Progress = Row->Progress;
    DisplayedTrade = Progress.TrackTag;
    Emblem->SetBrushFromSoftTexture(Progress.Icon, false);
    Trade->SetText(Progress.Name);
    Description->SetText(Progress.Description);
    ShowProgress(Progress);
    Transcript->ScrollToStart();
    UMythicUIManagerSubsystem::Transition(Transcript, ESlateVisibility::Visible);
}

void UMythicProficiencyPageWidget::HandleStatChanged(const FMythicStat &Stat, float, float) {
    auto *Row = ByExperience.FindRef(Stat).Get();
    if (!Row || !Progression.IsValid()) return;
    Row->Refresh(*Progression);
    if (Row->Progress.TrackTag == DisplayedTrade) ShowProgress(Row->Progress);
}

void UMythicProficiencyPageWidget::ShowProgress(const FProficiencySummary &Progress) {
    const auto LevelLabel = [](int32 Level) {
        return FText::Format(LOCTEXT("Level", "Level {0}"), FText::AsNumber(Level));
    };
    CurrentLevel->SetText(LevelLabel(Progress.Level));
    ProgressBar->SetPercent(Progress.ProgressFraction);
    if (Progress.bMastered) {
        Experience->SetText(LOCTEXT("Master", "Mastered"));
    } else {
        const int32 Earned = FMath::FloorToInt(Progress.CurrentXP - Progress.LevelXPStart);
        const int32 Cost = FMath::CeilToInt(Progress.LevelXPEnd - Progress.LevelXPStart);
        Experience->SetText(FText::Format(LOCTEXT("WithinRank", "{0} / {1} XP"), FText::AsNumber(Earned), FText::AsNumber(Cost)));
    }
    NextGain->SetVisibility(Progress.NextLevelGain.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    NextLevel->SetText(LevelLabel(Progress.Level + 1));
    Gain->SetText(Progress.NextLevelGain);

    if (MilestoneRows->GetNumEntries() != Progress.Milestones.Num()) {
        MilestoneRows->Reset();
        for (int32 Index = 0; Index < Progress.Milestones.Num(); ++Index) {
            MilestoneRows->CreateEntry<UMythicMilestoneLine>();
        }
    }
    const auto &Lines = MilestoneRows->GetAllEntries();
    for (int32 Index = 0; Index < Lines.Num(); ++Index) {
        auto *Line = CastChecked<UMythicMilestoneLine>(Lines[Index]);
        Line->Present(Progress.Milestones[Index], Progress.Level, Progress.NextMilestoneLevel);
    }
}

#undef LOCTEXT_NAMESPACE
