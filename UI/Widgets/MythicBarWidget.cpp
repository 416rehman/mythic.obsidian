// Copyright Stellar Games. All Rights Reserved.

#include "MythicBarWidget.h"

#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/MythicUIStyle.h"

void UMythicBarWidget::NativeConstruct() {
    Super::NativeConstruct();

    PushToMaterial();
}

void UMythicBarWidget::NativeDestruct() {
    bReadingHealth = false;
    FillMID = nullptr;
    Super::NativeDestruct();
}

void UMythicBarWidget::SetPercent(float InPercent) {
    const float Clamped = FMath::Clamp(InPercent, 0.0f, 1.0f);
    if (Clamped == Percent) return;
    Percent = Clamped;
    PushToMaterial();
    if (FillMID && !HealthMaterial) {
        FillMID->SetScalarParameterValue(FMythicUIStyle::Get().ClothFocusParameter, float(FPlatformTime::Seconds() - GStartTime));
    }
}

void UMythicBarWidget::PushToMaterial() {
    if (!FillMID && Fill) {
        if (HealthMaterial) Fill->SetBrushFromMaterial(HealthMaterial);
        FillMID = Fill->GetDynamicMaterial();
    }
    if (FillMID) {
        FillMID->SetScalarParameterValue(PercentParameter, Percent);
    }
}

void UMythicBarWidget::PresentHealth(float Amount, bool bShow, bool bReducedMotion) {
    SetVisibility(bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const float Previous = Percent;
    SetPercent(bShow ? Amount : 0.f);
    if (bShow && HealthMaterial && FillMID) {
        const auto &Style = FMythicUIStyle::Get();
        FillMID->SetScalarParameterValue(Style.ClothMotionParameter, bReducedMotion ? 1.f : 0.f);
        if (!bReadingHealth || Previous != Percent || bReducedMotion) {
            // A pooled plate can come back on a different body at the same health.
            const float From = bReadingHealth && !bReducedMotion ? Previous : Percent;
            FillMID->SetScalarParameterValue(TEXT("Previous"), From);
            FillMID->SetScalarParameterValue(Style.ClothFocusParameter, float(FPlatformTime::Seconds() - GStartTime));
        }
    }
    bReadingHealth = bShow && FillMID;
}
