#include "MythicCorpseLootWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Player/MythicPlayerController.h"
#include "World/Death/MythicCorpse.h"

#define LOCTEXT_NAMESPACE "MythicCorpseLoot"

void UMythicCorpseLootButton::BindItem(AMythicCorpse &Source, const FMythicCorpseLootItem &Entry) {
    Corpse = &Source;
    Item = Entry;
    OnClicked.AddUniqueDynamic(this, &ThisClass::TakeItem);
}

void UMythicCorpseLootButton::TakeItem() {
    if (AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer()); PC && Corpse.IsValid()) {
        PC->ServerTakeCorpseLootItem(Corpse.Get(), Item.Slot, Item.ItemId, Item.Quantity);
    }
}

UMythicCorpseLootWidget::UMythicCorpseLootWidget() {
    bIsBackHandler = true;
    InputConfig = EMythicWidgetInputMode::Menu;
    SetIsFocusable(true);
}

void UMythicCorpseLootWidget::ShowContents(AMythicCorpse &Source, const TArray<FMythicCorpseLootItem> &Items, const FText &Status) {
    Corpse = &Source;
    Contents = Items;
    CurrentStatus = Status;
    RefreshContents();
}

TSharedRef<SWidget> UMythicCorpseLootWidget::RebuildWidget() {
    if (!WidgetTree) {
        WidgetTree = NewObject<UWidgetTree>(this);
    }
    UBorder *Root = WidgetTree->ConstructWidget<UBorder>();
    Root->SetHorizontalAlignment(HAlign_Center);
    Root->SetVerticalAlignment(VAlign_Center);
    Root->SetBrushColor(FLinearColor(0.f, 0.f, 0.f, .58f));
    WidgetTree->RootWidget = Root;

    USizeBox *Size = WidgetTree->ConstructWidget<USizeBox>();
    Size->SetWidthOverride(420.f);
    Root->SetContent(Size);

    UBorder *Panel = WidgetTree->ConstructWidget<UBorder>();
    Panel->SetPadding(FMargin(20.f));
    Panel->SetBrushColor(FLinearColor(.07f, .06f, .05f, 1.f));
    Size->SetContent(Panel);

    UVerticalBox *Column = WidgetTree->ConstructWidget<UVerticalBox>();
    Panel->SetContent(Column);
    UTextBlock *Title = WidgetTree->ConstructWidget<UTextBlock>();
    Title->SetText(LOCTEXT("Title", "Search body"));
    Column->AddChild(Title);

    USizeBox *ListSize = WidgetTree->ConstructWidget<USizeBox>();
    ListSize->SetMaxDesiredHeight(320.f);
    Column->AddChild(ListSize);
    Rows = WidgetTree->ConstructWidget<UScrollBox>();
    ListSize->SetContent(Rows);

    StatusLabel = WidgetTree->ConstructWidget<UTextBlock>();
    Column->AddChild(StatusLabel);
    CloseButton = WidgetTree->ConstructWidget<UButton>();
    UTextBlock *CloseLabel = WidgetTree->ConstructWidget<UTextBlock>();
    CloseLabel->SetText(LOCTEXT("Close", "Close"));
    CloseButton->SetContent(CloseLabel);
    CloseButton->OnClicked.AddUniqueDynamic(this, &ThisClass::CloseLoot);
    Column->AddChild(CloseButton);
    RefreshContents();
    return Super::RebuildWidget();
}

void UMythicCorpseLootWidget::RefreshContents() {
    if (!Rows || !StatusLabel) {
        return;
    }
    Rows->ClearChildren();
    if (AMythicCorpse *Source = Corpse.Get()) {
        for (const FMythicCorpseLootItem &Item : Contents) {
            UMythicCorpseLootButton *Button = WidgetTree->ConstructWidget<UMythicCorpseLootButton>();
            UTextBlock *Label = WidgetTree->ConstructWidget<UTextBlock>();
            Label->SetText(FText::Format(LOCTEXT("TakeItem", "Take {0} ×{1}"), Item.Name, FText::AsNumber(Item.Quantity)));
            Button->SetContent(Label);
            Button->BindItem(*Source, Item);
            Rows->AddChild(Button);
        }
    }
    StatusLabel->SetText(CurrentStatus.IsEmpty() && Contents.IsEmpty() ? LOCTEXT("Empty", "Empty") : CurrentStatus);
    if (IsActivated()) {
        if (UWidget *Focus = NativeGetDesiredFocusTarget()) {
            Focus->SetUserFocus(GetOwningPlayer());
        }
    }
}

void UMythicCorpseLootWidget::CloseLoot() {
    DeactivateWidget();
}

void UMythicCorpseLootWidget::NativeTick(const FGeometry &Geometry, float DeltaSeconds) {
    Super::NativeTick(Geometry, DeltaSeconds);
    const AMythicCorpse *Source = Corpse.Get();
    if (IsActivated() && (!Source || !Source->IsActorInRange(GetOwningPlayerPawn()))) {
        DeactivateWidget();
    }
}

void UMythicCorpseLootWidget::NativeOnDeactivated() {
    if (AMythicPlayerController *PC = GetOwningPlayer<AMythicPlayerController>(); PC && Corpse.IsValid()) {
        PC->ServerCloseCorpseLoot(Corpse.Get());
    }
    Corpse.Reset();
    Contents.Reset();
    Super::NativeOnDeactivated();
}

UWidget *UMythicCorpseLootWidget::NativeGetDesiredFocusTarget() const {
    return Rows && Rows->GetChildrenCount() > 0 ? Rows->GetChildAt(0) : CloseButton.Get();
}

#undef LOCTEXT_NAMESPACE
