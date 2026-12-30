#include "UI/Widgets/MythicStorageMenuWidget.h"
#include "UI/MythicSignalPalette.h"
#include "UI/Widgets/MythicGoldAmount.h"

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

void UMythicStorageRowWidget::SetPrice(int32 Price) {
    RowPrice->SetPrice(Price);
    RowPriceDock->SetVisibility(Price > 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UMythicStorageRowWidget::ShowStack() {
    const UItemSlotVM *Stack = GetListItem<UItemSlotVM>();
    if (!Stack) return;
    Img_Icon->SetBrushFromTexture(Stack->GetIcon());
    Txt_Name->SetText(Stack->GetItemName());
    const auto &Style = FMythicUIStyle::Get();
    const auto StackRarity = Stack->GetRarity();
    Txt_Name->SetColorAndOpacity(FMath::Lerp(Style.Ink,
        FMythicSignalPalette::Rank(StackRarity, UItemDefinition::GetRarityColor(StackRarity)), Style.RarityInkMix));
    const auto Quantity = Stack->GetQuantityText();
    Txt_Quantity->SetText(Quantity.IsEmpty() ? FText() : FText::Format(LOCTEXT("Count", "×{0}"), Quantity));
    Txt_Quantity->SetColorAndOpacity(Style.InkSubtle);
}

void UMythicStorageRowWidget::NativeOnListItemObjectSet(UObject *ListItemObject) {
    Super::NativeOnListItemObjectSet(ListItemObject);
    SetPrice(0);
    ShowStack();
}

void UMythicStorageMenuWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    ContainerList->OnEntryWidgetGenerated().AddUObject(this, &ThisClass::PriceRow);
    ContainerList->OnItemClicked().AddUObject(this, &ThisClass::HandleItemClicked);
    SetLists({ContainerList});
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
    RedrawRows(*ContainerList);
    ShowSelection();
}

bool UMythicStorageMenuWidget::IsTheft() const {
    return GetPatron()->GetContainerVisit().bIsTheft;
}

void UMythicStorageMenuWidget::ShowOwner() {
    const bool bTheft = IsTheft();
    Txt_Owner->SetVisibility(bTheft ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (!bTheft) return;
    const auto *Factions = AMythicLivingWorldReplicator::ForWorld(GetWorld());
    const auto *Faction = Factions ? Factions->FindFactionByTag(GetPatron()->GetContainerVisit().Owner) : nullptr;
    Txt_Owner->SetText(Faction
        ? FText::Format(LOCTEXT("OwnedByFaction", "Taking from {0} is theft."), Faction->DisplayName)
        : LOCTEXT("OwnedBySomeone", "Taking these goods is theft."));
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

bool UMythicStorageMenuWidget::NeedsPack() const {
    return GetContainer() && GetContainer()->TakesGoods();
}

bool UMythicStorageMenuWidget::CanAccept() const {
    const auto *Stack = Cast<UItemSlotVM>(GetSelectedRow());
    if (!Stack || !Stack->TryGetItemInstance()) return false;
    auto *Inventory = Stack->TryGetOwningInventoryComponent();
    if (!Inventory || !Inventory->CanPlayerTakeFromSlot(Stack->GetAbsoluteIndex())) return false;
    return Inventory == GetContainer() || (NeedsPack() && IsInPack() && !Stack->GetIsEquipped() && CanStore(*Stack));
}

bool UMythicStorageMenuWidget::CanInteract() const {
    return !IsInspecting() && IsIn(*ContainerList) && ContainerList->GetNumItems() > 1;
}

int32 UMythicStorageMenuWidget::GetInspectionPrice() const {
    const auto *Stack = Cast<UItemSlotVM>(GetSelectedRow());
    return Stack && Stack->TryGetItemInstance() && !IsEquipment() ? GetUnitPrice(*Stack) : 0;
}

void UMythicStorageMenuWidget::PriceRow(UUserWidget &Entry) const {
    auto &Row = *CastChecked<UMythicStorageRowWidget>(&Entry);
    const auto *Stack = Row.GetListItem<UItemSlotVM>();
    Row.SetPrice(Stack ? GetUnitPrice(*Stack) : 0);
}

void UMythicStorageMenuWidget::RedrawRows(const UListView &List) const {
    // Slate only assigns new objects, so redraw the rows that stay.
    for (UUserWidget *Entry : List.GetDisplayedEntryWidgets()) {
        CastChecked<UMythicStorageRowWidget>(Entry)->ShowStack();
        PriceRow(*Entry);
    }
}

void UMythicStorageMenuWidget::HandleItemClicked(UObject *Item) {
    if (IsInspecting()) return;
    if (UItemSlotVM *Stack = Cast<UItemSlotVM>(Item); Stack && !Stack->GetIsEquipped()) Move(*Stack);
}

void UMythicStorageMenuWidget::Accept() {
    if (CanAccept()) HandleItemClicked(GetSelectedRow());
}

void UMythicStorageMenuWidget::Interact() {
    if (!CanInteract()) return;
    TakeAll();
}

#undef LOCTEXT_NAMESPACE
