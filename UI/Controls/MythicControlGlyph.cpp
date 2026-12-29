#include "MythicControlGlyph.h"

#include "Blueprint/WidgetTree.h"
#include "CommonActionWidget.h"
#include "CommonInputBaseTypes.h"
#include "CommonInputSubsystem.h"
#include "CommonTextBlock.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicHoldIndicator.h"

void UMythicControlGlyph::NativeOnInitialized() {
    Super::NativeOnInitialized();
    UHorizontalBox *Row = WidgetTree->ConstructWidget<UHorizontalBox>();
    WidgetTree->RootWidget = Row;

    const auto AddGlyph = [this, Row](TObjectPtr<UCommonActionWidget> &Action,
                                      TObjectPtr<UImage> &Preview,
                                      TObjectPtr<USizeBox> &Size) {
        Size = WidgetTree->ConstructWidget<USizeBox>();
        UOverlay *Layers = WidgetTree->ConstructWidget<UOverlay>();
        Action = WidgetTree->ConstructWidget<UCommonActionWidget>();
        Preview = WidgetTree->ConstructWidget<UImage>();
        Preview->SetVisibility(ESlateVisibility::Collapsed);
        Layers->AddChildToOverlay(Action)->SetVerticalAlignment(VAlign_Center);
        FMythicActionRim::Attach(*Action);
        // A key under review has no action binding yet. Share the action's tap ground, sized by the key art.
        auto *Sample = WidgetTree->ConstructWidget<UOverlay>();
        auto *Ground = WidgetTree->ConstructWidget<UImage>();
        FSlateBrush Ink = Action->ProgressMaterialBrush;
        Ink.DrawAs = ESlateBrushDrawType::Image;
        Ink.SetImageSize(FVector2D::ZeroVector);
        Ground->SetBrush(Ink);
        auto *Bed = Sample->AddChildToOverlay(Ground);
        Bed->SetHorizontalAlignment(HAlign_Fill);
        Bed->SetVerticalAlignment(VAlign_Fill);
        Sample->AddChildToOverlay(Preview);
        Layers->AddChildToOverlay(Sample)->SetVerticalAlignment(VAlign_Center);
        Size->SetContent(Layers);
        Row->AddChildToHorizontalBox(Size)->SetVerticalAlignment(VAlign_Center);
    };

    AddGlyph(Modifier, ModifierPreview, ModifierBox);
    Plus = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
    Plus->SetText(FText::FromString(TEXT("+")));
    auto *Join = Row->AddChildToHorizontalBox(Plus);
    Join->SetVerticalAlignment(VAlign_Center);
    Join->SetPadding(FMargin(2, 0, 2, 0));
    AddGlyph(Button, ButtonPreview, ButtonBox);
    Unbound = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
    Row->AddChildToHorizontalBox(Unbound)->SetVerticalAlignment(VAlign_Center);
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
    const bool bHasArt = Input && Platform && Key.IsValid()
        && Platform->TryGetInputBrush(Brush, Key, Type, Input->GetCurrentGamepadName())
        && Brush.GetResourceObject();
    if (bHasArt) {
        const FVector2D Size = Brush.GetImageSize();
        // Preserve the CommonUI brush's share of the ground when previewing a larger key.
        const double Diameter = FMath::Max(1.f, FMythicUIStyle::Get().ActionRimSize);
        Image->SetRenderScale(FVector2D(Size.Y / Diameter));
        Brush.SetImageSize(FVector2D(Height * Size.X / FMath::Max(1.0, Size.Y), Height));
        Image->SetBrush(Brush);
    }
    Image->SetVisibility(bHasArt ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    return bHasArt;
}

void UMythicControlGlyph::Refresh() {
    if (!Button) {
        return;
    }
    const UCommonInputSubsystem *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    const ECommonInputType Type = DisplayInputType.Get(Input ? Input->GetCurrentInputType() : ECommonInputType::MouseAndKeyboard);
    const bool bGamepad = Type == ECommonInputType::Gamepad;
    const bool bChord = bGamepad && UMythicControlsSettings::UsesModifier(Control);
    const FKey Key = PreviewKey.IsSet() ? *PreviewKey
        : Controls.IsValid() ? Controls->GetEffectiveKey(Control, bGamepad) : EKeys::Invalid;
    const FKey Layer = Controls.IsValid() ? Controls->GetEffectiveKey(EMythicControl::AbilityLayer, true) : EKeys::Invalid;
    const bool bBound = Key.IsValid() && (!bChord || Layer.IsValid());
    const bool bPreview = DisplayInputType.IsSet() || bBindingHint;

    const auto Sample = bPreview ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    ButtonPreview->GetParent()->SetVisibility(Sample);
    ModifierPreview->GetParent()->SetVisibility(Sample);
    bool bShowGlyph = bBound;
    if (bPreview) {
        const bool bButtonArt = SetKeyPreview(ButtonPreview, Input, Key, Type, GlyphHeight);
        const bool bModifierArt = SetKeyPreview(ModifierPreview, Input,
                                                bChord ? Layer : EKeys::Invalid, Type, GlyphHeight);
        bShowGlyph &= bButtonArt && (!bChord || bModifierArt);
    }
    else {
        Button->SetEnhancedInputAction(Controls.IsValid() ? const_cast<UInputAction *>(Controls->GetInputAction(Control)) : nullptr);
        Modifier->SetEnhancedInputAction(Controls.IsValid() && bChord
            ? const_cast<UInputAction *>(Controls->GetInputAction(EMythicControl::AbilityLayer)) : nullptr);
    }

    Button->SetVisibility(bPreview ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Modifier->SetVisibility(bPreview ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    const float DisplayHeight = bPreview ? GlyphHeight : FMythicUIStyle::Get().ActionRimSize;
    ButtonBox->SetMaxDesiredHeight(DisplayHeight);
    ModifierBox->SetMaxDesiredHeight(DisplayHeight);
    RefreshGesture();
    ButtonBox->SetVisibility(bShowGlyph ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const ESlateVisibility ModifierVisibility = bShowGlyph && bChord
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
    ModifierBox->SetVisibility(ModifierVisibility);
    Plus->SetVisibility(ModifierVisibility);

    FText Label = Controls.IsValid() ? Controls->DescribeBinding(Control, Key) : Key.GetDisplayName();
    if (!bBound) {
        Label = PreviewKey.IsSet() && !Key.IsValid() ? NSLOCTEXT("Mythic", "EmptyBinding", "Assign")
                                   : NSLOCTEXT("Mythic", "GlyphUnbound", "Unbound");
    }
    Unbound->SetText(Label);
    Unbound->SetVisibility(bShowGlyph ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    SetToolTipText(Label);
}
