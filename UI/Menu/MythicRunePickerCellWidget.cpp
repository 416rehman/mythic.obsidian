// Copyright Stellar Games. All Rights Reserved.

#include "UI/Menu/MythicRunePickerCellWidget.h"

#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Components/ListView.h"
#include "UI/Menu/MythicRunePickerWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"

void UMythicRunePickerCellWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();

    if (Socket) Socket->SetInteractive(false);
    if (!Hit) return;
    Hit->OnPressed().AddWeakLambda(this, [this] {
        bPressed = true;
        RefreshSurface();
    });
    Hit->OnReleased().AddWeakLambda(this, [this] {
        bPressed = false;
        RefreshSurface();
    });
    RefreshSurface();
}

void UMythicRunePickerCellWidget::NativeOnListItemObjectSet(UObject *Object) {
    IUserObjectListEntry::NativeOnListItemObjectSet(Object);
    if (auto *List = GetOwningListView()) {
        if (auto *Picker = List->GetTypedOuter<UMythicRunePickerWidget>()) Picker->PresentCell(*this, Object);
    }
}

void UMythicRunePickerCellWidget::NativeOnEntryReleased() {
    ResetCell();
    IUserObjectListEntry::NativeOnEntryReleased();
}

void UMythicRunePickerCellWidget::NativeOnItemSelectionChanged(bool bSelected) {
    IUserObjectListEntry::NativeOnItemSelectionChanged(bSelected);
    bChosen = bSelected;
    RefreshSurface();
}

void UMythicRunePickerCellWidget::ResetCell() {
    bChosen = false;
    ChoiceIndex = INDEX_NONE;
    Aim = EAim::None;
    bPressed = false;
    Worn = EMythicRuneWorn::None;
    if (Socket) {
        Socket->SetSelected(false);
        Socket->ResetFeedback();
    }
    if (CellBacking) {
        UMythicUIManagerSubsystem::CancelTransition(CellBacking);
        CellBacking->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicRunePickerCellWidget::SetCellState(const FMythicRuneCellState &State) {
    Worn = State.Worn;
    const UMythicUIStyleSettings &S = FMythicUIStyle::Get();

    if (NameText) {
        NameText->SetText(State.Name);
        const auto Unlearned = FMath::Lerp(S.InkLabel, S.Ink, .35f);
        NameText->SetColorAndOpacity(!State.bUnlocked ? Unlearned
            : State.Worn == EMythicRuneWorn::Here ? S.AccentBright : S.Ink);
    }
    if (WornMark) {
        WornMark->SetVisibility(State.Worn == EMythicRuneWorn::Elsewhere ? ESlateVisibility::HitTestInvisible
                                                                          : ESlateVisibility::Collapsed);
    }

    if (Socket) {
        const auto SocketState = State.bUnlocked ? EMythicRuneSocketState::Filled : EMythicRuneSocketState::Sealed;
        Socket->SetState(SocketState, State.Icon, State.Tint);
    }
    RefreshSurface();
}

void UMythicRunePickerCellWidget::RefreshSurface() {
    const auto Source = bChosen && Aim == EAim::None ? EAim::Navigation : Aim;
    if (Socket) Socket->SetCellFeedback(Source, bPressed, Worn == EMythicRuneWorn::Here);
    if (CellBacking) {
        const bool bHot = bChosen || IsPointedAt() || bPressed;
        UMythicUIManagerSubsystem::Transition(CellBacking, bHot ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

void UMythicRunePickerCellWidget::PlayRefuse() {
    if (Socket) Socket->PlayRefuse();
}
