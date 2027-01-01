// Copyright Stellar Games. All Rights Reserved.

#include "UI/Settings/MythicValuePicker.h"

#include "UI/FrontEnd/MythicTitleScreen.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "UI/Controls/MythicInputStep.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Widgets/MythicCollectionBar.h"

void UMythicValueEntry::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    const auto *Choice = CastChecked<UMythicSettingChoice>(Object);
    ValueLabel->SetText(Choice->Label);
    CurrentMark->SetVisibility(Choice->bCurrent ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicValuePicker::NativeOnInitialized() {
    Super::NativeOnInitialized();
    SearchBar->Connect(*Values, CloseBtn);
    SearchBar->OnFilterChanged.BindUObject(this, &ThisClass::ApplyFilter);
    Values->OnItemClicked().AddUObject(this, &ThisClass::Select);
}

void UMythicValuePicker::Present(UMythicSettingRowBase &Source) {
    OwnerRow = &Source;
    SearchBar->Reset();
    Source.OnOptionsChanged.BindUObject(this, &ThisClass::RefreshChoices);
    RefreshChoices();
    Ask(Source.GetLabel(), FText::GetEmpty(), FText::GetEmpty(), NSLOCTEXT("MythicSettings", "ChoiceCancel", "Back"));
    RequestRefreshFocus();
}

void UMythicValuePicker::RefreshChoices() {
    if (!OwnerRow.IsValid()) return;
    const auto Labels = OwnerRow->GetOptionLabels();
    const int32 Current = OwnerRow->GetOptionIndex();
    const auto *Previous = Cast<UMythicSettingChoice>(Values->GetSelectedItem());
    const bool bBrowsing = Previous && !Previous->bCurrent;
    int32 Focus = bBrowsing ? INDEX_NONE : Current;
    TArray<FMythicCollectionChoice> Options;
    Options.Reserve(Labels.Num());
    Entries.SetNum(Labels.Num());
    for (int32 Index = 0; Index < Labels.Num(); ++Index) {
        const bool bCurrent = Current == Index;
        auto &Item = Entries[Index];
        if (!Item || bCurrent != Item->bCurrent || !Item->Label.EqualTo(Labels[Index])) {
            Item = NewObject<UMythicSettingChoice>(this);
            Item->Index = Index;
            Item->Label = Labels[Index];
            Item->bCurrent = bCurrent;
        }
        if (bBrowsing && Previous->Label.EqualTo(Item->Label)) Focus = Index;
        Options.Emplace(Item.Get(), Item->Label);
    }
    SearchBar->Present(MoveTemp(Options));
    ApplyFilter();
    if (Entries.IsValidIndex(Focus) && SearchBar->Matches().Contains(Entries[Focus].Get())) {
        SearchBar->Reveal(Entries[Focus]);
    } else if (Previous) {
        // A resize or monitor removal can take the highlighted mode away between presses.
        Values->ClearSelection();
    }
}

void UMythicValuePicker::ShowHints() {
    UMythicUIManagerSubsystem::Transition(PageHints, SearchBar->Matches().IsEmpty()
        ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    const FText Caption = SearchBar->IsFiltered() ? SearchBar->ClearCaption() : GetDeclineText();
    FMythicUIStyle::SetCommand(CloseBtn, Caption, true, ButtonLabelName);
}

void UMythicValuePicker::PressClose() {
    if (SearchBar->IsFiltered()) SearchBar->HandleBack();
    else Super::PressClose();
}

void UMythicValuePicker::ApplyFilter() {
    const auto &Matches = SearchBar->Matches();
    auto *Keep = SearchBar->PreviousChoice();
    Values->SetListItems(Matches);
    ShowHints();
    const auto Empty = Matches.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    UMythicUIManagerSubsystem::Transition(NoMatches, Empty);
    UMythicUIManagerSubsystem::Transition(SearchMark, Empty);
    if (Matches.IsEmpty()) {
        Values->ClearSelection();
    } else {
        SearchBar->Reveal(Matches.Contains(Keep) ? Keep : Matches[0]);
    }
}

void UMythicValuePicker::Select(UObject *Item) {
    const auto *Choice = Cast<UMythicSettingChoice>(Item);
    if (!Choice || !IsAsking() || !OwnerRow.IsValid() || !SearchBar->Matches().Contains(Item)) return;
    // Device capabilities may change while the list is open. Never apply the neighbour of a removed option.
    const auto Labels = OwnerRow->GetOptionLabels();
    if (!Labels.IsValidIndex(Choice->Index) || !Choice->Label.EqualTo(Labels[Choice->Index])) {
        RefreshChoices();
        return;
    }
    OwnerRow->SetOptionIndex(Choice->Index);
    Answer(EMythicPromptAnswer::Confirmed);
}

void UMythicValuePicker::Accept() {
    if (!IsActivated() || !IsAsking() || SearchBar->HandleAccept()) return;
    auto *Player = GetOwningPlayer();
    if (Player && (CloseBtn->HasUserFocus(Player) || CloseBtn->HasUserFocusedDescendants(Player))) {
        PressClose();
        return;
    }
    Select(Values->GetSelectedItem());
}

void UMythicValuePicker::NativeOnActivated() {
    Super::NativeOnActivated();
    if (const auto *Click = ICommonInputModule::GetSettings().GetEnhancedInputClickAction()) {
        FBindUIActionArgs Args(Click, false, FSimpleDelegate::CreateUObject(this, &ThisClass::Accept));
        Args.InputMode = ECommonInputMode::Menu;
        AcceptBinding = RegisterUIActionBinding(Args);
    }
}

void UMythicValuePicker::NativeOnDeactivated() {
    AcceptBinding.Unregister();
    AcceptBinding = FUIActionBindingHandle();
    if (OwnerRow.IsValid()) OwnerRow->OnOptionsChanged.Unbind();
    OwnerRow.Reset();
    Values->ClearListItems();
    Entries.Reset();
    Super::NativeOnDeactivated();
}

bool UMythicValuePicker::NativeOnHandleBackAction() {
    return SearchBar->HandleBack() || Super::NativeOnHandleBackAction();
}

FReply UMythicValuePicker::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (SearchBar->PreviewShortcut(Event)) return FReply::Handled();
    if (FMythicInputStep::FromKey(Event.GetKey()).bAccept && !SearchBar->IsSearching()) {
        if (!Event.IsRepeat()) Accept();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

UWidget *UMythicValuePicker::NativeGetDesiredFocusTarget() const {
    if (auto *Control = SearchBar->FocusedControl()) return Control;
    auto *Player = GetOwningPlayer();
    if (Player && CloseBtn->HasUserFocusedDescendants(Player)) return CloseBtn;
    return Values->GetNumItems() ? static_cast<UWidget *>(Values.Get()) : SearchBar->EmptyTarget();
}
