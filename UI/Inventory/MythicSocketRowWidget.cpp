// Copyright Stellar Games. All Rights Reserved.

#include "UI/Inventory/MythicSocketRowWidget.h"
#include "UI/MythicSignalPalette.h"

#include "CommonTextBlock.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBoxSlot.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/Inventory/MythicGemSelection.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "UI/Menu/MythicRuneSocketWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

void UMythicSocketRowWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SettingPool.ReleaseAllSlateResources();
}

void UMythicSocketRowWidget::NativeDestruct() {
    HostItem.Reset();
    ClearDropTarget();
    Super::NativeDestruct();
}


void UMythicSocketRowWidget::Indicate(int32 Index, UMythicItemInstance *Filter) {
    Target = Index;
    StoneFilter = Filter;
    Present(HostItem.Get(), bInteractive);
}

int32 UMythicSocketRowWidget::FindDropTarget(const FDragDropEvent &Event) const {
    if (bInteractive && !OnRecover.IsBound()) {
        for (const auto &Well : Wells) {
            if (Well->IsVisible() && Well->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition())) {
                return Well->GetSlotIndex();
            }
        }
    }
    return INDEX_NONE;
}

void UMythicSocketRowWidget::ClearDropTarget() {
    if (Wells.IsValidIndex(HoveredWell)) {
        auto *Well = Wells[HoveredWell].Get();
        Well->SetColorAndOpacity(FLinearColor::White);
        Well->SetSelected(HoveredWell == Target);
    }
    HoveredWell = INDEX_NONE;
}

bool UMythicSocketRowWidget::NativeOnDragOver(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    const auto *Drag = Cast<UMythicSlotDrag>(Operation);
    if (!Drag || OnRecover.IsBound() || !bInteractive) return Super::NativeOnDragOver(Geometry, Event, Operation);
    const int32 Index = FindDropTarget(Event);
    if (Index == HoveredWell) return true;
    ClearDropTarget();
    if (Index == INDEX_NONE) return true;
    const auto Type = FMythicGemSelection::GetGemType(Drag->Source.ExpectedItem, HostItem.Get());
    const bool bFits = FMythicGemSelection::CanSet(HostItem.Get(), Index, Type);
    HoveredWell = Index;
    auto *Well = Wells[Index].Get();
    Well->SetSelected(bFits);
    Well->SetColorAndOpacity(bFits ? FLinearColor::White : FMythicSignalPalette::Signal(EMythicSignalRole::Harm, FMythicUIStyle::Get().ComparisonWorse));
    return true;
}

void UMythicSocketRowWidget::NativeOnDragLeave(const FDragDropEvent &Event, UDragDropOperation *Operation) {
    ClearDropTarget();
    Super::NativeOnDragLeave(Event, Operation);
}

bool UMythicSocketRowWidget::NativeOnDrop(const FGeometry &Geometry, const FDragDropEvent &Event, UDragDropOperation *Operation) {
    const auto *Drag = Cast<UMythicSlotDrag>(Operation);
    if (!Drag) return Super::NativeOnDrop(Geometry, Event, Operation);
    const int32 Index = FindDropTarget(Event);
    ClearDropTarget();
    if (Index != INDEX_NONE) OnChoose.ExecuteIfBound(Index, &Drag->Source);
    return true;
}
const FSlateBrush *UMythicSocketRowWidget::BonusMark(int32 Index) const {
    const auto *Item = HostItem.Get();
    const auto *Slots = Item ? Item->GetFragment<USocketsFragment>() : nullptr;
    if (!Slots || Index < 0 || Index >= Slots->GetSocketCount() || !Slots->IsSocketFilled(Index)) return nullptr;
    const auto *Kit = UMythicUIKit::Get();
    const auto *Mark = Kit ? Kit->SocketMark(Slots->GetSocketedGemType(Index)) : nullptr;
    return Mark ? &Mark->Portrait : nullptr;
}

void UMythicSocketRowWidget::Present(UMythicItemInstance *Item, bool bCanEdit) {
    const bool bSameItem = Item && HostItem.Get() == Item;
    if (!bSameItem) {
        ClearDropTarget();
        RecoveryIndex = INDEX_NONE;
        StoneFilter.Reset();
        Target = INDEX_NONE;
    }
    const bool bEditing = bSameItem && HasUserFocusedDescendants(GetOwningPlayer());
    HostItem = Item;
    const auto *Sockets = Item ? Item->GetFragment<USocketsFragment>() : nullptr;
    const int32 Count = Sockets ? Sockets->GetSocketCount() : 0;
    const bool bRecover = OnRecover.IsBound();
    bInteractive = (bCanEdit || bRecover) && Count > 0;
    SetVisibility(Count && WellClass ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (!bRecover || !Count) {
        RecoveryIndex = INDEX_NONE;
        FittingName->SetVisibility(ESlateVisibility::Collapsed);
    }
    if (!Count || !WellClass || !GemPositions) return;

    // Keep the name beside a single stone. A longer row shares its space with the name.
    auto *RowSlot = CastChecked<UHorizontalBoxSlot>(GemPositions->GetParent()->Slot);
    RowSlot->SetSize(FSlateChildSize(Count == 1 ? ESlateSizeRule::Automatic : ESlateSizeRule::Fill));
    const int32 PerRow = FMath::Max(1, WellsPerRow);

    while (Wells.Num() < Count) {
        auto *Well = SettingPool.GetOrCreateInstance<UMythicRuneSocketWidget>(WellClass);
        if (!Well) return;
        Well->SetSlotIndex(Wells.Num());
        Well->OnPressed.AddDynamic(this, &ThisClass::ChooseWell);
        Well->OnFocusChanged.AddDynamic(this, &ThisClass::FocusWell);
        const int32 Position = Wells.Num();
        auto *Place = GemPositions->AddChildToGrid(Well, Position / PerRow, Position % PerRow);
        Place->SetPadding(FMargin(2.f));
        Wells.Add(Well);
    }

    const auto *Kit = UMythicUIKit::Get();
    int32 FirstAvailable = INDEX_NONE;
    int32 FilledFocus = INDEX_NONE;
    UWidget *Previous = nullptr;
    for (int32 Index = 0; Index < Wells.Num(); ++Index) {
        auto *Well = Wells[Index].Get();
        if (!bSameItem) Well->ResetFeedback();
        if (Index >= Count) {
            Well->SetInteractive(false);
            Well->SetVisibility(ESlateVisibility::Collapsed);
            continue;
        }

        const bool bFilled = Sockets->IsSocketFilled(Index);
        const auto Tag = bFilled ? Sockets->GetSocketedGemType(Index) : Sockets->GetSocketColor(Index);
        // A remote receipt can fill the active well before focus returns to the bag.
        if (bFilled && !bRecover && bEditing && Well->HasUserFocusedDescendants(GetOwningPlayer())) FilledFocus = Index;
        const auto *Gem = Kit ? Kit->SocketMark(Tag) : nullptr;
        const bool bWasFilled = Well->GetState() == EMythicRuneSocketState::Filled;
        Well->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        const bool bMatch = !StoneFilter.IsValid() || FMythicGemSelection::CanSet(Item, Index,
            FMythicGemSelection::GetGemType(StoneFilter.Get(), Item));
        const bool bAvailable = bRecover ? Sockets->GetStone(Index) != nullptr : (!bFilled && bMatch);
        Well->SetInteractive(bInteractive && bAvailable);
        if (bAvailable && FirstAvailable == INDEX_NONE) FirstAvailable = Index;
        Well->SetSelected(bInteractive && (bRecover ? bAvailable && Index == RecoveryIndex : !bFilled && Index == Target));
        Well->SetMark(bFilled ? EMythicRuneSocketState::Filled : EMythicRuneSocketState::Empty,
                      Gem ? &Gem->Portrait : nullptr, Gem ? Gem->Colour : FLinearColor::White);
        const bool bDim = bRecover ? !bAvailable : (!bFilled && (!bMatch || (Gem && Index != Target)));
        Well->SetRenderOpacity(bDim ? RestrictedMarkOpacity : 1.f);
        if (auto *Hit = Well->GetFocusWidget()) {
            // The scroll box can otherwise take a directional press before a neighbour sees it.
            Hit->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Stop);
            Hit->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Stop);
            Hit->SetNavigationRuleBase(EUINavigation::Down, EUINavigationRule::Stop);
            // An occupied or incompatible socket should not cut a column in half.
            for (int32 Row = Index - PerRow; Row >= 0; Row -= PerRow) {
                if (auto *Above = Wells[Row]->GetFocusWidget()) {
                    Hit->SetNavigationRuleExplicit(EUINavigation::Up, Above);
                    Above->SetNavigationRuleExplicit(EUINavigation::Down, Hit);
                    break;
                }
            }
            if (Previous) {
                Hit->SetNavigationRuleExplicit(EUINavigation::Left, Previous);
                Previous->SetNavigationRuleExplicit(EUINavigation::Right, Hit);
            } else {
                Hit->SetNavigationRuleBase(EUINavigation::Left, EUINavigationRule::Stop);
            }
            Previous = Hit;
        }
#if WITH_ACCESSIBILITY
        const FText Contents = bFilled ? FMythicItemFacts::FittingName(*Sockets, Index)
            : Gem ? FText::Format(NSLOCTEXT("MythicItems", "SocketNeeds", "Empty, accepts {0}"), Gem->Family)
            : NSLOCTEXT("MythicItems", "SocketOpen", "Empty");
        const auto Position = FText::Format(NSLOCTEXT("MythicItems", "FittingPosition", "{0}, socket {1} of {2}"),
            Contents, Index + 1, Count);
        FMythicUIStyle::Describe(*Well, Position);
        if (auto *Hit = Well->GetFocusWidget()) FMythicUIStyle::Describe(*Hit, Position);
#endif
        if (bSameItem && bWasFilled != bFilled) {
            if (bFilled) Well->PlayLand();
            else Well->PlayUnland();
        }
    }
    if (bRecover) {
        const bool bKeep = Wells.IsValidIndex(RecoveryIndex) && Wells[RecoveryIndex]->GetFocusWidget();
        ShowFitting(bKeep ? RecoveryIndex : FirstAvailable);
    } else if (bCanEdit && FirstAvailable == INDEX_NONE && Sockets->HasStoredGems() && !StoneFilter.IsValid()) {
        FMythicUIStyle::SetOptionalText(FittingName,
            NSLOCTEXT("MythicItems", "TakeOutAtShop", "Removal at a jeweller"), FMythicUIStyle::Get().InkSubtle);
    }
    if (FilledFocus != INDEX_NONE) RestoreSocketFocus(FilledFocus);
}

void UMythicSocketRowWidget::FocusWell(int32 Index, bool bOn) {
    if (bOn && OnRecover.IsBound()) ShowFitting(Index);
}

void UMythicSocketRowWidget::ShowFitting(int32 Index) {
    if (RecoveryIndex != Index && Wells.IsValidIndex(RecoveryIndex)) Wells[RecoveryIndex]->SetSelected(false);
    RecoveryIndex = Index;
    const auto *Item = HostItem.Get();
    const auto *Sockets = Item ? Item->GetFragment<USocketsFragment>() : nullptr;
    if (!Sockets || !Wells.IsValidIndex(Index) || !Sockets->GetStone(Index)) {
        FittingName->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    auto *Well = Wells[Index].Get();
    Well->SetSelected(true);
    const auto Name = FMythicItemFacts::FittingName(*Sockets, Index);
    FMythicUIStyle::SetOptionalText(FittingName, Name, FMythicUIStyle::Get().Ink);
}

UWidget *UMythicSocketRowWidget::FirstAction() const {
    if (bInteractive) {
        if (OnRecover.IsBound() && Wells.IsValidIndex(RecoveryIndex)) return Wells[RecoveryIndex]->GetFocusWidget();
        for (const auto &Well : Wells) {
            if (UWidget *Hit = Well->GetFocusWidget()) return Hit;
        }
    }
    return nullptr;
}

void UMythicSocketRowWidget::StartSelection() {
    if (!bInteractive) return;
    UMythicRuneSocketWidget *First = nullptr;
    for (const auto &Well : Wells) {
        if (!Well->GetFocusWidget()) continue;
        if (First) {
            First->GetFocusWidget()->SetUserFocus(GetOwningPlayer());
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
            return;
        }
        First = Well.Get();
    }
    if (First) ChooseWell(First->GetSlotIndex());
}

UMythicRuneSocketWidget *UMythicSocketRowWidget::FocusedWell() const {
    if (bInteractive) {
        for (const auto &Well : Wells) {
            if (Well->GetFocusWidget() && Well->HasUserFocusedDescendants(GetOwningPlayer())) return Well.Get();
        }
    }
    return nullptr;
}

void UMythicSocketRowWidget::ConfirmFocused() {
    if (!bInteractive) return;
    if (const auto *Well = FocusedWell()) return ChooseWell(Well->GetSlotIndex());
    // A mouse click can move focus to the action bar before the socket receives confirmation.
    if (OnRecover.IsBound() && RecoveryIndex != INDEX_NONE) ChooseWell(RecoveryIndex);
}

void UMythicSocketRowWidget::ChooseWell(int32 Index) {
    UMythicItemInstance *Item = HostItem.Get();
    const auto *Sockets = Item ? Item->GetFragment<USocketsFragment>() : nullptr;
    if (!bInteractive || !Sockets || Index < 0 || Index >= Sockets->GetSocketCount()) return;
    if (OnRecover.IsBound()) {
        if (Sockets->GetStone(Index)) OnRecover.Execute(Index);
    } else if (!Sockets->IsSocketFilled(Index)) {
        OnChoose.ExecuteIfBound(Index, nullptr);
    }
}
void UMythicSocketRowWidget::RestoreSocketFocus(int32 Index) {
    UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this, Item = HostItem, Index] {
        if (!bInteractive || !Item.IsValid() || Item != HostItem || !GetCachedWidget().IsValid()) return;
        UWidget *Hit = Wells.IsValidIndex(Index) ? Wells[Index]->GetFocusWidget() : nullptr;
        if (!Hit) Hit = FirstAction();
        if (Hit) Hit->SetUserFocus(GetOwningPlayer());
        else OnLastSocketFilled.ExecuteIfBound();
    }));
}
