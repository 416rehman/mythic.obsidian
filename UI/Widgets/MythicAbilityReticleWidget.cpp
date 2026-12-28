#include "MythicAbilityReticleWidget.h"
#include "Components/CanvasPanelSlot.h"
#include "UI/MythicHUDLayout.h"
#include "Components/Image.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Player/MythicPlayerController.h"

UMythicAbilityReticleWidget::UMythicAbilityReticleWidget(const FObjectInitializer &Initializer) : Super(Initializer) {
    SetIsFocusable(false);
}

void UMythicAbilityReticleWidget::NativeConstruct() {
    Super::NativeConstruct();
    AimPoint->SetVisibility(ESlateVisibility::Collapsed);
    if (auto *PC = GetOwningPlayer<AMythicPlayerController>(); PC && PC->AbilityIntentComponent) {
        PC->AbilityIntentComponent->OnAimPointChanged.AddUObject(this, &ThisClass::PlaceAimPoint);
    }
}

void UMythicAbilityReticleWidget::NativeDestruct() {
    if (auto *PC = GetOwningPlayer<AMythicPlayerController>(); PC && PC->AbilityIntentComponent) {
        PC->AbilityIntentComponent->OnAimPointChanged.RemoveAll(this);
    }
    Super::NativeDestruct();
}

void UMythicAbilityReticleWidget::PlaceAimPoint(const TOptional<FVector2D> &Position) {
    auto *Canvas = Cast<UCanvasPanelSlot>(AimPoint->Slot);
    if (!Canvas || !Position.IsSet()) {
        AimPoint->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    Canvas->SetAnchors(FAnchors(Position->X, Position->Y));
    AimPoint->SetVisibility(ESlateVisibility::HitTestInvisible);
    if (auto *Layout = GetTypedOuter<UMythicHUDLayout>()) Layout->PokeElement(this);
}
