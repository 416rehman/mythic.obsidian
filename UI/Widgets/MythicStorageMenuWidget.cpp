#include "UI/Widgets/MythicStorageMenuWidget.h"

#include "Components/Image.h"
#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Player/MythicPlayerController.h"
#include "UI/MythicUIStyle.h"
#include "World/LivingWorld/LivingWorldReplication.h"

#define LOCTEXT_NAMESPACE "MythicStorage"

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
    SetLists({ContainerList, BagList});
}

void UMythicStorageMenuWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    // The text style puts its own colour back each time the window is built.
    Txt_Owner->SetColorAndOpacity(FMythicUIStyle::Get().Negative);
}

void UMythicStorageMenuWidget::Refresh() {
    Txt_ContainerName->SetText(GetContainer()->GetPlaceName());
    ShowOwner();

    TArray<UItemSlotVM *> Stacks;
    CollectStacks(GetContainer(), Stacks);
    ShowRows(*ContainerList, *Txt_ContainerEmpty, Stacks);
    RedrawRows(*ContainerList, true);
    Stacks.Reset();
    const bool bTakesGoods = GetContainer()->TakesGoods();
    Pane_Bag->SetVisibility(bTakesGoods ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (bTakesGoods) {
        for (UMythicInventoryComponent *Inventory : GetPatron()->GetInventoryView()) CollectStacks(Inventory, Stacks);
    }
    Stacks.RemoveAll([this](const UItemSlotVM *Stack) { return !CanStore(*Stack); });
    ShowRows(*BagList, *Txt_BagEmpty, Stacks);
    RedrawRows(*BagList, false);
    ShowSelection();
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

FText UMythicStorageMenuWidget::GetAcceptLabel() const {
    return GetMoveLabel(IsIn(*ContainerList));
}

FText UMythicStorageMenuWidget::GetInteractLabel() const {
    return IsTheft() ? LOCTEXT("StealAll", "Steal all") : LOCTEXT("TakeAll", "Take all");
}

bool UMythicStorageMenuWidget::CanInteract() const {
    return ContainerList->GetNumItems() > 0;
}

void UMythicStorageMenuWidget::LabelRow(UUserWidget &Entry, bool bInContainer) const {
    auto &Row = *CastChecked<UMythicStorageRowWidget>(&Entry);
    if (const auto *Stack = Row.GetListItem<UItemSlotVM>()) Row.SetMoveLabel(GetRowLabel(*Stack, bInContainer));
}

void UMythicStorageMenuWidget::RedrawRows(const UListView &List, bool bInContainer) const {
    // Slate only assigns new objects, so redraw the rows that stay.
    for (UUserWidget *Entry : List.GetDisplayedEntryWidgets()) {
        CastChecked<UMythicStorageRowWidget>(Entry)->ShowStack();
        LabelRow(*Entry, bInContainer);
    }
}

void UMythicStorageMenuWidget::HandleItemClicked(UObject *Item) {
    if (UItemSlotVM *Stack = Cast<UItemSlotVM>(Item)) Move(*Stack);
}

void UMythicStorageMenuWidget::Accept() {
    HandleItemClicked(GetSelectedRow());
}

void UMythicStorageMenuWidget::Interact() {
    TakeAll();
}

#undef LOCTEXT_NAMESPACE
