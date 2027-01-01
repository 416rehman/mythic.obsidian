// Copyright Stellar Games. All Rights Reserved.

#include "UI/Widgets/MythicButtonFeedback.h"

#include "CommonButtonBase.h"
#include "CommonTextBlock.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateUser.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/MythicUIManagerSubsystem.h"

void UMythicButtonFeedback::SynchronizeProperties() {
    Super::SynchronizeProperties();
    if (IsDesignTime()) return;

    UCommonButtonBase *Button = GetTypedOuter<UCommonButtonBase>();
    if (!Button) return;

    OwnerButton = Button;
    Mark = FocusMark.IsNone() ? nullptr : Button->GetWidgetFromName(FocusMark);
    Label = ChoiceLabel.IsNone() ? nullptr : Cast<UCommonTextBlock>(Button->GetWidgetFromName(ChoiceLabel));
    Picture = ChoicePicture.IsNone() ? nullptr : Cast<UMythicClothImage>(Button->GetWidgetFromName(ChoicePicture));
    if (!Button->OnFocusReceived().IsBoundToObject(this)) {
        Button->OnFocusReceived().AddUObject(this, &ThisClass::FocusChanged, true);
        Button->OnFocusLost().AddUObject(this, &ThisClass::FocusChanged, false);
        Button->OnHovered().AddUObject(this, &ThisClass::HoverChanged, true);
        Button->OnUnhovered().AddUObject(this, &ThisClass::HoverChanged, false);
        Button->OnPressed().AddUObject(this, &ThisClass::PressureChanged, true);
        Button->OnReleased().AddUObject(this, &ThisClass::PressureChanged, false);
        Button->OnIsSelectedChanged().AddUObject(this, &ThisClass::SelectionChanged);
        Button->OnClicked().AddUObject(this, &ThisClass::Activated);
    }
    bFocused = Button->HasAnyUserFocus() || Button->HasFocusedDescendants();
    if (!bRouted) bPointerOver = bPointerOver && Button->IsHovered();
    bDown = Button->IsPressed();
    RefreshFeedback();
}

void UMythicButtonFeedback::ReleaseSlateResources(bool bReleaseChildren) {
    if (UCommonButtonBase *Button = OwnerButton.Get()) {
        Button->OnFocusReceived().RemoveAll(this);
        Button->OnFocusLost().RemoveAll(this);
        Button->OnHovered().RemoveAll(this);
        Button->OnUnhovered().RemoveAll(this);
        Button->OnPressed().RemoveAll(this);
        Button->OnReleased().RemoveAll(this);
        Button->OnIsSelectedChanged().RemoveAll(this);
        Button->OnClicked().RemoveAll(this);
    }
    bPressTarget = false;
    Pressure = 0.f;
    RestingInk.Reset();
    OwnerButton.Reset();
    Mark.Reset();
    Label.Reset();
    Picture.Reset();
    Super::ReleaseSlateResources(bReleaseChildren);
}

void UMythicButtonFeedback::FocusChanged(bool bInFocus) {
    bFocused = bInFocus;
    if (!bFocused && !bRouted) {
        // A parked pointer must not leave a second highlighted row after gamepad navigation.
        bPointerOver = false;
        bDown = false;
    }
    RefreshFeedback();
    const auto *Button = OwnerButton.Get();
    if (!bFocused || !Button || !Button->IsInteractionEnabled()) return;

    // Returning to a covered layer can restore focus well after its close sound.
    const auto *Local = GetOwningLocalPlayer();
    const auto User = Local ? Local->GetSlateUser() : nullptr;
    const auto Target = User ? User->GetFocusedWidget() : nullptr;
    if (bPointerOver || (Target && Target->HasUserFocus(User->GetUserIndex()) == EFocusCause::Navigation)) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    }
}

void UMythicButtonFeedback::SetRoutedHover(TOptional<bool> Inside) {
    bRouted = Inside.IsSet();
    const bool bOver = Inside.Get(false);
    if (bOver == bPointerOver) return;
    bPointerOver = bOver;
    if (bOver) {
        if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
            Audio->PlayTravelFocus();
        }
    }
    RefreshFeedback();
}

void UMythicButtonFeedback::HoverChanged(bool bInHover) {
    UCommonButtonBase *Button = OwnerButton.Get();
    if (!Button || bRouted) return;
    bPointerOver = bInHover && UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer());
    if (bPointerOver && !bFocused && Button->IsInteractionEnabled()) {
        if (!Button->GetIsFocusable()) {
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
        } else if (APlayerController *Player = Button->GetOwningPlayer()) {
            Button->SetUserFocus(Player);
        }
    }
    RefreshFeedback();
}

void UMythicButtonFeedback::PressureChanged(bool bInPress) {
    bDown = bInPress;
    RefreshFeedback();
}

bool UMythicButtonFeedback::AdvancePress(float Step) {
    if (!OwnerButton.IsValid()) return false;
    const float Target = bPressTarget ? 1.f : 0.f;
    Pressure = bPressTarget ? FMath::Min(1.f, Pressure + Step) : FMath::Max(0.f, Pressure - Step);
    ApplyPress();
    return Pressure != Target;
}

void UMythicButtonFeedback::ApplyPress() {
    const float Weight = FMath::SmoothStep(0.f, 1.f, Pressure);
    const auto &Style = FMythicUIStyle::Get();
    for (auto *Image : {static_cast<UMythicClothImage *>(this), Cast<UMythicClothImage>(Mark.Get()), Picture.Get()}) {
        if (!Image || !Image->IsVisible()) continue;
        if (auto *Ink = Image->GetDynamicMaterial()) Ink->SetScalarParameterValue(Style.ClothPressParameter, Weight);
    }
    if (auto *Text = Label.Get(); Text && RestingInk.IsSet()) {
        const FLinearColor Rest = RestingInk->GetSpecifiedColor();
        const FLinearColor Held = Style.AccentBright.CopyWithNewOpacity(Rest.A);
        Text->SetColorAndOpacity(FSlateColor(FMath::Lerp(Rest, Held, Weight)));
    }
}

void UMythicButtonFeedback::SelectionChanged(bool) {
    RefreshFeedback();
}

void UMythicButtonFeedback::Activated() {
    UMythicInterfaceAudioSubsystem::Respond(this, ActivationSound);
    if (const auto *Settings = UMythicUserSettings::Get(); Settings && Settings->GetQuietFlashes()) return;
    if (UMaterialInstanceDynamic *Light = GetDynamicMaterial()) {
        Light->SetScalarParameterValue(FMythicUIStyle::Get().ButtonActivationParameter,
            float(FPlatformTime::Seconds() - GStartTime));
    }
}

void UMythicButtonFeedback::RefreshFeedback() {
    UCommonButtonBase *Button = OwnerButton.Get();
    if (!Button) return;
    const bool bEnabled = Button->GetIsEnabled() && Button->IsInteractionEnabled() && !Button->GetLocked();
    // CommonUI can focus a locked choice so the player can read its explanation.
    const bool bCurrent = bFocused && Button->GetIsEnabled() && (bEnabled || Button->GetLocked());
    const bool bHover = bPointerOver && bEnabled;
    const bool bPress = bDown && bEnabled && (!bRouted || bPointerOver);
    const bool bSelected = Button->GetSelected();
    const bool bLit = bSelected || (!bSelectionOnly && (bCurrent || bHover || bPress));
    UMythicUIManagerSubsystem::Transition(this, bLit
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (UWidget *Indicator = Mark.Get()) {
        UMythicUIManagerSubsystem::Transition(Indicator, bCurrent ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    RestingInk.Reset();
    if (UCommonTextBlock *Text = Label.Get()) {
        // CommonUI may report hover under a resting pointer as a new screen opens.
        const UCommonButtonStyle *Skin = Button->GetStyleCDO();
        if (!Skin) return;
        UCommonTextStyle *Style = bEnabled ? nullptr : Skin->GetDisabledTextStyle();
        if (!Style && bSelected) {
            if (bCurrent || bHover) Style = Skin->GetSelectedHoveredTextStyle();
            if (!Style) Style = Skin->GetSelectedTextStyle();
        }
        if (!Style && (bCurrent || bHover)) Style = Skin->GetNormalHoveredTextStyle();
        if (!Style) Style = Skin->GetNormalTextStyle();
        if (Style) {
            Text->SetStyle(Style->GetClass());
            if (Text->GetColorAndOpacity().IsColorSpecified()) RestingInk = Text->GetColorAndOpacity();
        }
    }
    const FLinearColor State(bCurrent, bHover, bSelected, bEnabled);
    if (auto *Print = Picture.Get()) {
        if (bLit && !bPress && !bPressTarget) Print->Reveal();
        if (auto *Ink = Print->GetDynamicMaterial()) {
            Ink->SetVectorParameterValue(FMythicUIStyle::Get().ButtonStateParameter, State);
        }
    }
    if (bLit) {
        if (UMaterialInstanceDynamic *Light = GetDynamicMaterial()) {
            Light->SetVectorParameterValue(FMythicUIStyle::Get().ButtonStateParameter, State);
        }
    }
    if (Pressure > 0.f) ApplyPress();
    if (bPressTarget != bPress) {
        bPressTarget = bPress;
        UMythicUIManagerSubsystem::AnimatePress(*this);
    }
}
