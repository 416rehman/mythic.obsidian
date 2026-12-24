// Copyright Stellar Games. All Rights Reserved.

#include "MythicBarWidget.h"

#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"

void UMythicBarWidget::NativeConstruct() {
    Super::NativeConstruct();

    if (Fill) {
        FillMID = Fill->GetDynamicMaterial();
    }
    PushToMaterial();
}

void UMythicBarWidget::NativeDestruct() {
    FillMID = nullptr;
    Super::NativeDestruct();
}

void UMythicBarWidget::SetPercent(float InPercent) {
    const float Clamped = FMath::Clamp(InPercent, 0.0f, 1.0f);
    if (FMath::IsNearlyEqual(Clamped, Percent)) {
        return;
    }
    Percent = Clamped;
    PushToMaterial();
}

void UMythicBarWidget::PushToMaterial() {
    if (!FillMID && Fill) {
        FillMID = Fill->GetDynamicMaterial();
    }
    if (FillMID) {
        FillMID->SetScalarParameterValue(PercentParameter, Percent);
    }
}
