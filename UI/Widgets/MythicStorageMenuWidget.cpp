#include "UI/Widgets/MythicStorageMenuWidget.h"

#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/MythicControlsComponent.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Player/MythicPlayerController.h"
#include "UI/Inventory/MythicInventoryInteractionCoordinator.h"
#include "UI/MythicUIStyle.h"
#include "World/LivingWorld/LivingWorldReplication.h"

#define LOCTEXT_NAMESPACE "MythicStorage"

namespace {
void CollectStacks(UMythicInventoryComponent *Inventory, TArray<UItemSlotVM *> &OutStacks) {
    const UInventoryVM *View = Inventory ? Inventory->GetViewModel() : nullptr;
    if (!View) return;
    for (const UInventoryTabVM *Tab : View->InventoryTabs) {
        for (UItemSlotVM *Stack : Tab->Slots) {
            const int32 Index = Stack->GetAbsoluteIndex();
            if (Inventory->GetItem(Index) && Inventory->CanPlayerTakeFromSlot(Index)) {
                OutStacks.Add(Stack);
            }
        }
    }
}

void SelectRow(UListView &List, const int32 Index) {
    List.SetSelectedIndex(Index);
    // Only a row with the focus is framed.
    List.NavigateToIndex(Index);
}

void ShowStacks(UListView &List, UTextBlock &Empty, const TArray<UItemSlotVM *> &Stacks) {
    const int32 Selected = List.GetIndexForItem(List.GetSelectedItem());
    List.SetListItems(Stacks);
    // An empty list can hold the focus, but the player cannot move into it.
    List.SetVisibility(Stacks.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Visible);
    Empty.SetVisibility(Stacks.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Stacks.IsEmpty()) {
        // An emptied list keeps the selection of a row that has left.
        List.ClearSelection();
    } else if (Selected != INDEX_NONE) {
        // The selected row leaves with its stack. Keep the player's place in the list.
        SelectRow(List, FMath::Min(Selected, Stacks.Num() - 1));
    }
    // Slate only assigns new objects, so redraw the rows that stay.
    for (UUserWidget *Entry : List.GetDisplayedEntryWidgets()) {
        CastChecked<UMythicStorageRowWidget>(Entry)->ShowStack();
    }
}
}

void UMythicStorageRowWidget::SetMoveLabel(const FText &Label) {
    Txt_Move->SetText(Label);
}

void UMythicStorageRowWidget::ShowStack() {
    const UItemSlotVM *Stack = GetListItem<UItemSlotVM>();
    if (!Stack) return;
    Img_Icon->SetBrushFromTexture(Stack->GetIcon());
    Txt_Name->SetText(Stack->GetItemName());
    Txt_Name->SetColorAndOpacity(UItemDefinition::GetRarityColor(Stack->GetRarity()));
    Txt_Quantity->SetText(Stack->GetQuantityText());
}

void UMythicStorageRowWidget::NativeOnListItemObjectSet(UObject *ListItemObject) {
    IUserObjectListEntry::NativeOnListItemObjectSet(ListItemObject);
    ShowStack();
}

void UMythicStorageMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    ContainerList->OnEntryWidgetGenerated().AddUObject(this, &ThisClass::LabelRow, true);
    BagList->OnEntryWidgetGenerated().AddUObject(this, &ThisClass::LabelRow, false);
    ContainerList->OnItemClicked().AddUObject(this, &ThisClass::HandleItemClicked);
    BagList->OnItemClicked().AddUObject(this, &ThisClass::HandleItemClicked);
    ContainerList->OnItemSelectionChanged().AddUObject(this, &ThisClass::HandleItemSelected, ContainerList.Get());
    BagList->OnItemSelectionChanged().AddUObject(this, &ThisClass::HandleItemSelected, BagList.Get());
}

void UMythicStorageMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    AMythicPlayerController *Player = GetPatron();
    if (!Player) return;
    Player->OnInventoryActionReceiptReceived.AddDynamic(this, &ThisClass::HandleReceipt);
    if (auto *Coordinator = Player->GetLocalPlayer()->GetSubsystem<UMythicInventoryInteractionCoordinator>()) {
        Coordinator->SetFeedbackShownInWindow(true);
    }
    // The text style puts its own colour back each time the window is built.
    Txt_Owner->SetColorAndOpacity(FMythicUIStyle::Get().Negative);
    Txt_Problem->SetColorAndOpacity(FMythicUIStyle::Get().Negative);
    Txt_Problem->SetText(FText::GetEmpty());
    const auto Bind = [this](const UInputAction *Action, const FText &Label, void (ThisClass::*Press)()) {
        if (!Action) return FUIActionBindingHandle();
        FBindUIActionArgs Args(Action, true, FSimpleDelegate::CreateUObject(this, Press));
        Args.OverrideDisplayName = Label;
        Args.InputMode = ECommonInputMode::Menu;
        return RegisterUIActionBinding(Args);
    };
    MoveBinding = Bind(ICommonInputModule::GetSettings().GetEnhancedInputClickAction(),
        GetMoveLabel(CurrentList == ContainerList), &ThisClass::MoveSelected);
    ShowMoveAction();
    // The key that opened the container also empties it.
    TakeAllBinding = Bind(Player->ControlsComponent->GetInputAction(EMythicControl::Interact),
        IsTheft() ? LOCTEXT("StealAll", "Steal all") : LOCTEXT("TakeAll", "Take all"), &ThisClass::TakeAll);
}

void UMythicStorageMenuWidget::NativeOnDeactivated() {
    if (AMythicPlayerController *Player = GetPatron()) {
        Player->OnInventoryActionReceiptReceived.RemoveDynamic(this, &ThisClass::HandleReceipt);
        if (auto *Coordinator = Player->GetLocalPlayer()->GetSubsystem<UMythicInventoryInteractionCoordinator>()) {
            Coordinator->SetFeedbackShownInWindow(false);
        }
    }
    MoveBinding.Unregister();
    TakeAllBinding.Unregister();
    ContainerList->ClearSelection();
    BagList->ClearSelection();
    CurrentList = nullptr;
    Moves.Reset();
    bTakeAllPressed = false;
    bAwaitingReceipt = false;
    Super::NativeOnDeactivated();
}

UWidget *UMythicStorageMenuWidget::NativeGetDesiredFocusTarget() const {
    return CurrentList;
}

void UMythicStorageMenuWidget::Refresh() {
    Txt_ContainerName->SetText(GetContainer()->GetPlaceName());
    ShowOwner();

    TArray<UItemSlotVM *> Stacks;
    CollectStacks(GetContainer(), Stacks);
    ShowStacks(*ContainerList, *Txt_ContainerEmpty, Stacks);
    Stacks.Reset();
    for (UMythicInventoryComponent *Inventory : GetPatron()->GetInventoryView()) {
        CollectStacks(Inventory, Stacks);
    }
    ShowStacks(*BagList, *Txt_BagEmpty, Stacks);
    if (!CurrentList) {
        CurrentList = ContainerList->GetNumItems() ? ContainerList : BagList;
    }
    if (!CurrentList->GetNumItems()) {
        CurrentList->SetFocus();
    } else if (!CurrentList->GetSelectedItem()) {
        SelectRow(*CurrentList, 0);
    }
    ShowMoveAction();
}

bool UMythicStorageMenuWidget::IsTheft() const {
    return MythicTheftCrime::IsTheft(GetContainer()->GetOwnership());
}

void UMythicStorageMenuWidget::ShowOwner() {
    const bool bTheft = IsTheft();
    Txt_Owner->SetVisibility(bTheft ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (!bTheft) return;
    const auto *Factions = AMythicLivingWorldReplicator::ForWorld(GetWorld());
    const auto *Faction = Factions ? Factions->FindFactionByTag(GetContainer()->GetOwnership().OwnerFactionTag) : nullptr;
    Txt_Owner->SetText(Faction
        ? FText::Format(LOCTEXT("OwnedByFaction", "Owner: {0}. Taking anything is theft."), Faction->DisplayName)
        : LOCTEXT("OwnedBySomeone", "This belongs to someone. Taking anything is theft."));
}

FText UMythicStorageMenuWidget::GetMoveLabel(bool bInContainer) const {
    if (!bInContainer) return LOCTEXT("Store", "Store");
    return IsTheft() ? LOCTEXT("Steal", "Steal") : LOCTEXT("Take", "Take");
}

void UMythicStorageMenuWidget::ShowMoveAction() {
    MoveBinding.SetDisplayName(GetMoveLabel(CurrentList == ContainerList));
    MoveBinding.SetDisplayInActionBar(CurrentList->GetNumItems() > 0);
}

void UMythicStorageMenuWidget::LabelRow(UUserWidget &Entry, bool bInContainer) const {
    CastChecked<UMythicStorageRowWidget>(&Entry)->SetMoveLabel(GetMoveLabel(bInContainer));
}

void UMythicStorageMenuWidget::HandleItemClicked(UObject *Item) {
    if (UItemSlotVM *Stack = Cast<UItemSlotVM>(Item)) {
        Moves.AddUnique(Stack);
        SendNext();
    }
}

void UMythicStorageMenuWidget::HandleItemSelected(UObject *Item, UListView *List) {
    if (Item) {
        CurrentList = List;
        (List == ContainerList ? BagList : ContainerList)->ClearSelection();
        ShowMoveAction();
    }
}

void UMythicStorageMenuWidget::MoveSelected() {
    HandleItemClicked(CurrentList->GetSelectedItem());
}

void UMythicStorageMenuWidget::TakeAll() {
    bTakeAllPressed = true;
    SendNext();
}

void UMythicStorageMenuWidget::SendNext() {
    AMythicPlayerController *Player = GetPatron();
    if (bAwaitingReceipt || !Player || !GetContainer()) return;
    UMythicInventoryComponent *Stock = GetContainer();
    // A host answers before the submit call returns.
    bAwaitingReceipt = true;
    if (bTakeAllPressed) {
        bTakeAllPressed = false;
        if (Player->SubmitInventoryTakeAll(Stock) > 0) return;
    }
    while (!Moves.IsEmpty()) {
        UMythicInventoryComponent *Source = Moves[0]->TryGetOwningInventoryComponent();
        const auto Item = Source ? Source->LocateItem(Moves[0]->GetAbsoluteIndex()) : FMythicInventorySourceLocator();
        if (Item.IsStructurallyValid() && Player->SubmitInventoryTransfer(Item, Source == Stock ? nullptr : Stock) > 0) {
            return;
        }
        Moves.RemoveAt(0);
    }
    bAwaitingReceipt = false;
}

void UMythicStorageMenuWidget::HandleReceipt(const FMythicInventoryActionReceipt &Receipt) {
    Txt_Problem->SetText(Receipt.WasSuccessful() ? FText::GetEmpty()
        : UMythicInventoryInteractionCoordinator::DescribeResult(Receipt.Result));
    if (Receipt.Action == EMythicInventoryAction::Transfer && !Moves.IsEmpty()) {
        Moves.RemoveAt(0);
    }
    bAwaitingReceipt = false;
    SendNext();
}

#undef LOCTEXT_NAMESPACE
