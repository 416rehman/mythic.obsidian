#include "UI/Widgets/MythicStallMenuWidget.h"

#include "CommonUITypes.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/ItemSlotVM.h"
#include "Itemization/Vendor/MythicPlayerStallInventory.h"
#include "Player/MythicPlayerController.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicPlayerStall"

void UMythicStallMenuWidget::ActivateMappingContext() {
    Super::ActivateMappingContext();
    if (!PriceControls || !CommonUI::IsEnhancedInputSupportEnabled()) return;
    if (auto *Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetOwningLocalPlayer())) {
        Input->AddMappingContext(PriceControls, InputMappingPriority);
    }
}

void UMythicStallMenuWidget::DeactivateMappingContext() {
    if (PriceControls && CommonUI::IsEnhancedInputSupportEnabled()) {
        if (auto *Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetOwningLocalPlayer())) {
            Input->RemoveMappingContext(PriceControls);
        }
    }
    Super::DeactivateMappingContext();
}

void UMythicStallMenuWidget::NativeOnActivated() {
    Txt_Price->SetText(LOCTEXT("Asking", "Price per item"));
    Super::NativeOnActivated();
    if (!GetStall()) return;
    auto BindPrice = [this](UMythicBoundActionButton &Button, const UInputAction *Action, bool bUp, const FText &Label) {
        auto Binding = BindKey(Action, FSimpleDelegate::CreateUObject(this, &ThisClass::StepPrice, bUp), false);
        Binding.SetDisplayName(Label);
        Button.SetActionBarPromptOnly(false);
        Button.SetRepresentedAction(Binding);
        Button.SetIsFocusable(false);
        return Binding;
    };
    LowerPriceBinding = BindPrice(*AskLess, LowerPriceAction, false, LOCTEXT("LowerPrice", "Lower"));
    RaisePriceBinding = BindPrice(*AskMore, RaisePriceAction, true, LOCTEXT("RaisePrice", "Raise"));
}

void UMythicStallMenuWidget::NativeOnDeactivated() {
    LastAsking.Reset();
    LowerPriceBinding.Unregister();
    RaisePriceBinding.Unregister();
    Super::NativeOnDeactivated();
}

UMythicPlayerStallInventory *UMythicStallMenuWidget::GetStall() const {
    return Cast<UMythicPlayerStallInventory>(GetContainer());
}

void UMythicStallMenuWidget::Refresh() {
    Super::Refresh();
    const auto &Stall = *GetStall();
    const float Asking = Stall.GetAskingPrice();
    AskLess->SetIsEnabled(Asking > Stall.GetPriceRange().Lowest);
    AskMore->SetIsEnabled(Asking < Stall.GetPriceRange().Highest);
    if (LastAsking == Asking) return;
    Rate->SetText(FText::AsPercent(Asking));
    if (LastAsking && !IsCounterCovered()) {
        UMythicUIManagerSubsystem::CancelTransition(Rate);
        Rate->SetRenderOpacity(0.f);
        UMythicUIManagerSubsystem::Transition(Rate, ESlateVisibility::HitTestInvisible);
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
    }
    LastAsking = Asking;
}

FText UMythicStallMenuWidget::GetAcceptLabel() const {
    return IsInContainer() ? LOCTEXT("TakeBack", "Take back") : LOCTEXT("Offer", "Put on sale");
}

FText UMythicStallMenuWidget::GetInteractLabel() const {
    return LOCTEXT("TakeAllBack", "Take everything back");
}

int32 UMythicStallMenuWidget::GetUnitPrice(const UItemSlotVM &Stack) const {
    auto *Inventory = Stack.TryGetOwningInventoryComponent();
    return Inventory ? GetStall()->GetBuyPriceForItem(Inventory->GetItem(Stack.GetAbsoluteIndex()), 1, {}) : 0;
}

FText UMythicStallMenuWidget::InspectionSource() const {
    return GetInspectionPrice() > 0 ? Txt_Price->GetText() : Super::InspectionSource();
}

bool UMythicStallMenuWidget::CanStore(const UItemSlotVM &Stack) const {
    return GetUnitPrice(Stack) > 0;
}

void UMythicStallMenuWidget::StepPrice(bool bUp) {
    if (IsCounterCovered() || IsClosingInspection() || !(bUp ? AskMore : AskLess)->GetIsEnabled()) return;
    if (auto *Player = GetPatron()) Player->ServerStepStallPrice(bUp);
}

#undef LOCTEXT_NAMESPACE
