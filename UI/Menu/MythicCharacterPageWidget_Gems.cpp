// Copyright Stellar Games. All Rights Reserved.

#include "UI/Menu/MythicCharacterPageWidget.h"

#include "Components/TileView.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Sockets/MythicSocketComponent.h"
#include "UI/Inventory/MythicBackpackWidget.h"
#include "UI/Inventory/MythicGemSelection.h"
#include "UI/Inventory/MythicItemDetailsWidget.h"
#include "UI/Inventory/MythicSocketRowWidget.h"
#include "UI/Menu/MythicLoadoutPage.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicSetStone"

namespace {
bool StillCarried(const FMythicInventorySourceLocator &Item) {
    return Item.IsStructurallyValid() && IsValid(Item.ExpectedItem) && IsValid(Item.Inventory)
        && Item.Inventory->GetItem(Item.SlotIndex) == Item.ExpectedItem
        && Item.ExpectedItem->GetStacks() == Item.ExpectedQuantity && Item.Inventory->CanPlayerTakeFromSlot(Item.SlotIndex);
}
}

bool UMythicCharacterPageWidget::IsFitting() const {
    return InventoryPageState == EInventoryPageState::ChoosingGem || InventoryPageState == EInventoryPageState::ChoosingWell;
}

bool UMythicCharacterPageWidget::IsGemTarget(const FMythicInventorySourceLocator &Source, int32 Destination) const {
    if (Destination < 0 || !Source.Inventory || !FMythicGemSelection::GetGemType(Source.ExpectedItem).IsValid()) return false;
    const auto *Host = Source.Inventory->GetItem(Destination);
    // Dropping a stone on incompatible equipment must never swap the items.
    const auto *Definition = IsValid(Host) ? Host->GetItemDefinition() : nullptr;
    return Definition && (Host->GetFragment<USocketsFragment>() || Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT));
}

bool UMythicCharacterPageWidget::CanPlaceStone(const FMythicInventorySourceLocator &Source, int32 Destination) const {
    if (!StillCarried(Source) || !Source.Inventory->CanPlayerTakeFromSlot(Destination)) return false;
    const auto *Item = Source.Inventory->GetItem(Destination);
    const auto Type = FMythicGemSelection::GetGemType(Source.ExpectedItem, Item);
    if (IsFitting()) {
        return !GemRequest.IsValid() && Destination == GemHost.SlotIndex && StillCarried(GemHost)
            && FMythicGemSelection::CanSet(Item, ChosenWell, Type);
    }
    return !FMythicGemSelection::Destinations(Item, Type).IsEmpty();
}

void UMythicCharacterPageWidget::DropStone(const FMythicInventorySourceLocator &Source, int32 Destination) {
    if (!CanPlaceStone(Source, Destination)) return StoneRefused();
    if (IsFitting()) return PlaceStone(Source, ChosenWell);
    auto *View = BoundInventoryVM.Get();
    if (!View || !View->AbsoluteIndexToSlotVM.IsValidIndex(Destination)) return;
    auto *Target = View->AbsoluteIndexToSlotVM[Destination].Get();
    if (!Target || !Target->TryGetItemInstance() || !DetailsCard || !DetailsCard->GetSocketRow()) return;
    const auto Type = FMythicGemSelection::GetGemType(Source.ExpectedItem, Target->TryGetItemInstance());
    auto Free = FMythicGemSelection::Destinations(Target->TryGetItemInstance(), Type);
    if (Free.IsEmpty()) return StoneRefused();

    StartFitting(Target, EInventoryPageState::ChoosingWell);
    PreviewStone(Source);
    if (Free.Num() == 1) return PlaceStone(Source, Free[0]);
    DetailsCard->GetSocketRow()->Indicate(INDEX_NONE, Source.ExpectedItem);
    DetailsCard->StartSocketSelection();
    RefreshInventoryActionBar();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
}

void UMythicCharacterPageWidget::StartFitting(UItemSlotVM *Target, EInventoryPageState Mode) {
    SetKitFocus(false);
    GemHost = GetInventoryComponent()->LocateItem(Target->GetAbsoluteIndex());
    PinnedDetailsGuid = Target->TryGetItemInstance()->GetItemInstanceGuid();
    HoveredDetailsSlot.Reset();
    HoveredItemGuid.Invalidate();
    InventoryPageState = Mode;
    SetSelectedSlot(Target, FindListContaining(Target));
    // Keep the physical host on the left. The other reading shows only the gem being considered.
    if (FieldKit) FieldKit->SetVisibility(ESlateVisibility::HitTestInvisible);
    if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) {
        Pack->AllowKitInput(false);
        Pack->HighlightEquipment({});
    }
}

void UMythicCharacterPageWidget::ChooseWell(int32 Index, const FMythicInventorySourceLocator *Drag) {
    if (!IsActivated() || GemRequest.IsValid() || IsMutationPending() || !DetailsCard) return;
    if (InventoryPageState == EInventoryPageState::ChoosingWell && (Drag || Stone.ExpectedItem)) {
        return PlaceStone(Drag ? *Drag : Stone, Index);
    }

    auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get());
    auto *Target = DisplayedDetailsSlot.Get();
    auto *Host = Target ? Target->TryGetItemInstance() : nullptr;
    const auto *Settings = Host ? Host->GetFragment<USocketsFragment>() : nullptr;
    const auto *Player = GetOwningPlayer<AMythicPlayerController>();
    if (Player && UMythicSocketComponent::IsBusy(*Player)) return StoneRefused();
    if (!Pack || !Settings || Index < 0 || Index >= Settings->GetSocketCount() || Settings->IsSocketFilled(Index)) {
        return StoneRefused();
    }
    if (IsFitting()) {
        if (!StillCarried(GemHost) || GemHost.ExpectedItem != Host) return StoneRefused();
        InventoryPageState = EInventoryPageState::ChoosingGem;
    } else {
        if (InventoryPageState != EInventoryPageState::Browsing) return;
        StartFitting(Target, EInventoryPageState::ChoosingGem);
    }
    if (Drag) return PlaceStone(*Drag, Index);
    ChosenWell = Index;
    DetailsCard->GetSocketRow()->Indicate(Index);
    ClearOtherListSelections(Pack->GetPackGrid());
    Pack->BrowseGems(Host, Settings->GetSocketColor(Index));
    PickGem(Pack->GetPackGrid()->GetSelectedItem<UItemSlotVM>());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
}

void UMythicCharacterPageWidget::PickGem(UItemSlotVM *Entry) {
    if (InventoryPageState != EInventoryPageState::ChoosingGem || GemRequest.IsValid()) return;
    if (Entry && !FMythicGemSelection::GetGemType(Entry->TryGetItemInstance()).IsValid()) return;
    auto *Inventory = Entry ? Entry->TryGetOwningInventoryComponent() : nullptr;
    PreviewStone(Inventory ? Inventory->LocateItem(Entry->GetAbsoluteIndex()) : FMythicInventorySourceLocator());
}

void UMythicCharacterPageWidget::PreviewStone(const FMythicInventorySourceLocator &Entry) {
    const bool bChanged = Stone.ExpectedItem != Entry.ExpectedItem || Stone.ExpectedQuantity != Entry.ExpectedQuantity;
    Stone = Entry;
    if (bChanged && GemReading) {
        auto *Item = Stone.ExpectedItem.Get();
        if (Item) {
            GemReading->SetInspectionSource(FText::GetEmpty());
            FMythicItemDetailsComparisonContext Context;
            Context.FittingHost = GemHost.ExpectedItem.Get();
            GemReading->PresentItemStatSections(Item, Context);
        } else {
            GemReading->ClearPresentedItem();
        }
        UMythicUIManagerSubsystem::Transition(GemReading, Item ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    RefreshInventoryActionBar();
}

void UMythicCharacterPageWidget::ConfirmGem() {
    if (!IsFitting() || GemRequest.IsValid()) return;
    if (InventoryPageState == EInventoryPageState::ChoosingWell) {
        if (!DetailsCard) return;
        if (DetailsCard->HasUserFocusedDescendants(GetOwningPlayer())) DetailsCard->ChooseSocket();
        else DetailsCard->StartSocketSelection();
        return;
    }
    if (Stone.IsStructurallyValid()) PlaceStone(Stone, ChosenWell);
}

void UMythicCharacterPageWidget::PlaceStone(const FMythicInventorySourceLocator &Source, int32 Index) {
    if (GemRequest.IsValid() || !IsFitting()) return;
    const APawn *Pawn = GetOwningPlayer() ? GetOwningPlayer()->GetPawn() : nullptr;
    auto *Component = Pawn ? Pawn->FindComponentByClass<UMythicSocketComponent>() : nullptr;
    if (!Component || !StillCarried(Source) || !StillCarried(GemHost)
        || !FMythicGemSelection::CanSet(GemHost.ExpectedItem, Index, FMythicGemSelection::GetGemType(Source.ExpectedItem, GemHost.ExpectedItem))) {
        return StoneRefused();
    }
    ChosenWell = Index;
    GemRequest = FGuid::NewGuid();
    Sender = Component;
    Component->OnGemSet.AddUObject(this, &ThisClass::GemResult);
    RefreshInventoryActionBar();
    Component->ServerSocketGem(GemRequest, GemHost, Index, Source);
}

void UMythicCharacterPageWidget::GemResult(FGuid Request, const FMythicSocketReceipt &Receipt) {
    if (Request != GemRequest || !Request.IsValid()) return;
    if (Receipt.Result != EMythicSocketResult::Success) return StoneRefused();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Equip);
    FinishFitting(true);
}

void UMythicCharacterPageWidget::StoneRefused() {
    if (IsFitting()) FinishFitting(true);
    const auto *Player = GetOwningPlayer<AMythicPlayerController>();
    SetFeedback(Player && UMythicSocketComponent::IsBusy(*Player)
        ? LOCTEXT("InCombat", "Set stones after combat") : LOCTEXT("GemChanged", "Doesn't fit this socket"), true);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
}

void UMythicCharacterPageWidget::ShowGemActions() {
    const bool bChoose = InventoryPageState == EInventoryPageState::ChoosingWell;
    const bool bReady = !GemRequest.IsValid() && (bChoose || Stone.IsStructurallyValid());
    const FText Action = !bChoose ? LOCTEXT("PlaceGem", "Fit")
        : Stone.ExpectedItem ? LOCTEXT("ChooseSocket", "Fit here") : NSLOCTEXT("MythicInventory", "ChooseSetting", "Socket");
    SetPrompt(PrimaryActionButton, bReady, Action);
    SetPrompt(JunkButton, false, {});
    SetPrompt(TargetActionButton, false, {});
    SetPrompt(MoveButton, false, {});
    SetPrompt(DropButton, false, {});
    if (DetailsCard) SetPrompt(DetailsCard->GetSocketButton(), false, {});
}

void UMythicCharacterPageWidget::FinishFitting(bool bReturn) {
    if (!IsFitting()) return;
    if (auto *Component = Sender.Get()) Component->OnGemSet.RemoveAll(this);
    Sender.Reset();
    GemRequest.Invalidate();
    const int32 Index = ChosenWell;
    ChosenWell = INDEX_NONE;
    Stone = {};
    GemHost = {};
    if (GemReading) {
        UMythicUIManagerSubsystem::Transition(GemReading, ESlateVisibility::Collapsed,
            FSimpleDelegate::CreateUObject(GemReading.Get(), &UMythicItemDetailsWidget::ClearPresentedItem));
    }
    if (FieldKit) FieldKit->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    auto *Wells = DetailsCard ? DetailsCard->GetSocketRow() : nullptr;
    if (Wells) Wells->Indicate(INDEX_NONE);
    if (auto *Pack = Cast<UMythicBackpackWidget>(BorrowedInventory.Get())) {
        Pack->AllowKitInput(true);
        if (Pack->IsChoosingStone()) {
            Pack->ReturnFromGems();
            ConnectInventoryFooter(Pack->GetPackGrid());
            if (FieldKit && FieldKit->RuneFocus()) {
                Pack->GetPackGrid()->SetNavigationRuleExplicit(EUINavigation::Right, FieldKit->RuneFocus());
            }
        }
    }
    InventoryPageState = EInventoryPageState::Browsing;
    if (!bReturn || !IsActivated()) return;
    bDetailsFromNavigation = false;
    PinnedDetailsGuid = SelectedItemGuid;
    RestoreSelectionByGuid(false);
    if (Index != INDEX_NONE && Wells && Wells->FirstAction()) Wells->RestoreSocketFocus(Index);
    else ScheduleRestoreSelection(true);
    RefreshInventoryActionBar();
}

#undef LOCTEXT_NAMESPACE
