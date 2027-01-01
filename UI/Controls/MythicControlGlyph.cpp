#include "MythicControlGlyph.h"

#include "CommonActionWidget.h"
#include "CommonInputBaseTypes.h"
#include "CommonInputSubsystem.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/SizeBox.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "UI/Widgets/MythicHoldIndicator.h"

void UMythicControlGlyph::NativeOnInitialized() {
    Super::NativeOnInitialized();
    FMythicActionRim::Attach(*Button);
    // Both views of the same binding share one material and the same gesture state.
    FSlateBrush Ink = Button->ProgressMaterialBrush;
    Ink.DrawAs = ESlateBrushDrawType::Image;
    Ink.SetImageSize(FVector2D::ZeroVector);
    Ground->SetBrush(Ink);
    SetVisibility(ESlateVisibility::HitTestInvisible);
    Refresh();
}

void UMythicControlGlyph::NativeConstruct() {
    Super::NativeConstruct();
    if (Controls.IsValid()) {
        Controls->OnControlsChanged.Remove(Changed);
    }
    Controls = GetOwningPlayer() ? GetOwningPlayer()->FindComponentByClass<UMythicControlsComponent>() : nullptr;
    if (Controls.IsValid()) {
        Changed = Controls->OnControlsChanged.AddUObject(this, &ThisClass::Refresh);
    }
    if (UCommonInputSubsystem *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer())) {
        Input->OnInputMethodChangedNative.Remove(DeviceHandle);
        DeviceHandle = Input->OnInputMethodChangedNative.AddUObject(this, &ThisClass::DeviceChanged);
    }
    Refresh();
}

void UMythicControlGlyph::NativeDestruct() {
    if (Controls.IsValid()) {
        Controls->OnControlsChanged.Remove(Changed);
    }
    if (UCommonInputSubsystem *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer())) {
        Input->OnInputMethodChangedNative.Remove(DeviceHandle);
    }
    Changed.Reset();
    DeviceHandle.Reset();
    Super::NativeDestruct();
}

void UMythicControlGlyph::SetControl(EMythicControl InControl) {
    Control = InControl;
    PreviewKey.Reset();
    Refresh();
}

void UMythicControlGlyph::SetGesture(bool bSustained, bool bActive) {
    bSustainedPress = bSustained;
    GestureProgress = bSustained && bActive ? 1.f : 0.f;
    RefreshGesture();
}

void UMythicControlGlyph::RefreshGesture() {
    if (!Button) return;
    FMythicActionRim::SetGesture(*Button, bSustainedPress);
    Button->OnActionProgress(GestureProgress);
}

void UMythicControlGlyph::SetHoldProgress(float Progress, float Seconds) {
    GestureProgress = bSustainedPress && FMath::IsFinite(Progress) ? FMath::Clamp(Progress, 0.f, 1.f) : 0.f;
    if (Button) FMythicActionRim::Fill(*Button, *this, GestureProgress, Seconds);
}

void UMythicControlGlyph::SetDisplayInputType(ECommonInputType Type) {
    DisplayInputType = Type;
    Refresh();
}

void UMythicControlGlyph::ShowKey(EMythicControl Action, bool bGamepad, FKey Key) {
    Control = Action;
    DisplayInputType = bGamepad ? ECommonInputType::Gamepad : ECommonInputType::MouseAndKeyboard;
    PreviewKey = Key;
    Refresh();
}

void UMythicControlGlyph::SetBindingHint(bool bPreview) {
    bBindingHint = bPreview;
    Refresh();
}

void UMythicControlGlyph::DeviceChanged(ECommonInputType) {
    Refresh();
}

bool UMythicControlGlyph::SetKeyPreview(UImage *Image, const UCommonInputSubsystem *Input,
                                       const FKey &Key, ECommonInputType Type, float Height) {
    FSlateBrush Brush;
    const UCommonInputPlatformSettings *Platform = UCommonInputPlatformSettings::Get();
    if (!Key.IsValid()) {
        if (const auto *Kit = UMythicUIKit::Get()) {
            Brush = Kit->MakeBrush(TEXT("Journey.Create"), EMythicUIState::Normal, FVector2D(Height));
            Image->SetRenderScale(FVector2D(AssignScale));
        }
    } else if (Input && Platform && Platform->TryGetInputBrush(Brush, Key, Type, Input->GetCurrentGamepadName())) {
        const FVector2D Size = Brush.GetImageSize();
        // Preserve the CommonUI brush's share of the ground when previewing a larger key.
        const double Diameter = FMath::Max(1.f, FMythicUIStyle::Get().ActionRimSize);
        Image->SetRenderScale(FVector2D(Size.Y / Diameter));
        Brush.SetImageSize(FVector2D(Height * Size.X / FMath::Max(1.0, Size.Y), Height));
    }
    const bool bDraw = Brush.GetResourceObject() != nullptr;
    Image->SetBrush(Brush);
    Image->SetVisibility(bDraw ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    return bDraw;
}

void UMythicControlGlyph::Refresh() {
    if (!Button) {
        return;
    }
    const UCommonInputSubsystem *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    const ECommonInputType Type = DisplayInputType.Get(Input ? Input->GetCurrentInputType() : ECommonInputType::MouseAndKeyboard);
    const bool bGamepad = Type == ECommonInputType::Gamepad;
    const FKey Key = PreviewKey.IsSet() ? *PreviewKey
        : Controls.IsValid() ? Controls->GetEffectiveKey(Control, bGamepad) : EKeys::Invalid;
    const bool bBound = Key.IsValid();
    const bool bPreview = DisplayInputType.IsSet() || bBindingHint;

    const auto Sample = bPreview ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    Preview->SetVisibility(Sample);
    bool bShowGlyph = bBound;
    if (bPreview) {
        bShowGlyph = (bBound || PreviewKey.IsSet()) && SetKeyPreview(ButtonPreview, Input, Key, Type, GlyphHeight);
    } else {
        Button->SetEnhancedInputAction(Controls.IsValid() ? const_cast<UInputAction *>(Controls->GetInputAction(Control)) : nullptr);
        // A bound key may have no picture in the current platform's brush set.
        bShowGlyph = bBound && Button->GetIcon().GetResourceObject();
    }

    Button->SetVisibility(bPreview ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    const float DisplayHeight = bPreview ? GlyphHeight : FMythicUIStyle::Get().ActionRimSize;
    ButtonBox->SetMaxDesiredHeight(DisplayHeight);
    RefreshGesture();
    ButtonBox->SetVisibility(bShowGlyph ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    FText Label = Controls.IsValid() ? Controls->DescribeKey(Key) : Key.GetDisplayName();
    if (!bBound) {
        Label = PreviewKey.IsSet() ? NSLOCTEXT("Mythic", "EmptyBinding", "Assign")
                                   : NSLOCTEXT("Mythic", "GlyphUnbound", "Unbound");
    }
    Unbound->SetText(Label);
    Unbound->SetVisibility(bShowGlyph ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
#if WITH_ACCESSIBILITY
    if (const auto Widget = GetCachedWidget()) Widget->SetAccessibleBehavior(EAccessibleBehavior::Custom, Label);
#endif
}
