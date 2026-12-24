#include "UI/Widgets/MythicTransferMenuWidget.h"

#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "Itemization/Inventory/ViewModels/InventoryVM.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Player/MythicPlayerController.h"
#include "UI/Inventory/MythicInventoryInteractionCoordinator.h"
#include "UI/MythicUIStyle.h"

void UMythicTransferMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    AMythicPlayerController *Player = GetPatron();
    if (!Player) return;
    Player->OnInventoryActionReceiptReceived.AddDynamic(this, &ThisClass::HandleReceipt);
    if (auto *Coordinator = Player->GetLocalPlayer()->GetSubsystem<UMythicInventoryInteractionCoordinator>()) {
        Coordinator->SetFeedbackShownInWindow(true);
    }
    // The text style puts its own colour back each time the window is built.
    Txt_Problem->SetColorAndOpacity(FMythicUIStyle::Get().Negative);
    Txt_Problem->SetText(FText::GetEmpty());
}

void UMythicTransferMenuWidget::NativeOnDeactivated() {
    if (AMythicPlayerController *Player = GetPatron()) {
        Player->OnInventoryActionReceiptReceived.RemoveDynamic(this, &ThisClass::HandleReceipt);
        if (auto *Coordinator = Player->GetLocalPlayer()->GetSubsystem<UMythicInventoryInteractionCoordinator>()) {
            Coordinator->SetFeedbackShownInWindow(false);
        }
    }
    Moves.Reset();
    bTakeAllPressed = false;
    bAwaitingReceipt = false;
    Super::NativeOnDeactivated();
}

void UMythicTransferMenuWidget::CollectStacks(UMythicInventoryComponent *Inventory, TArray<UItemSlotVM *> &OutStacks) {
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

void UMythicTransferMenuWidget::Move(UItemSlotVM &Stack) {
    Moves.AddUnique(&Stack);
    SendNext();
}

void UMythicTransferMenuWidget::TakeAll() {
    bTakeAllPressed = true;
    SendNext();
}

void UMythicTransferMenuWidget::SendNext() {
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

void UMythicTransferMenuWidget::HandleReceipt(const FMythicInventoryActionReceipt &Receipt) {
    Txt_Problem->SetText(Receipt.WasSuccessful() ? FText::GetEmpty()
        : UMythicInventoryInteractionCoordinator::DescribeResult(Receipt.Result));
    if (Receipt.Action == EMythicInventoryAction::Transfer && !Moves.IsEmpty()) {
        Moves.RemoveAt(0);
    }
    bAwaitingReceipt = false;
    SendNext();
}
