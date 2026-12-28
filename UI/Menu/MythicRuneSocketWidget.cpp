// Copyright Stellar Games. All Rights Reserved.

#include "UI/Menu/MythicRuneSocketWidget.h"

#include "Animation/WidgetAnimation.h"
#include "CommonButtonBase.h"
#include "CommonInputSubsystem.h"
#include "Components/Image.h"
#include "Engine/Texture2D.h"
#include "Input/Events.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/Settings/MythicUserSettings.h"

void UMythicLoadoutChoice::NativeOnInitialized() {
    Super::NativeOnInitialized();
    if (!Hit) return;
    Hit->OnClicked().AddWeakLambda(this, [this] { OnPressed.Broadcast(ChoiceIndex); });
    Hit->OnFocusReceived().AddWeakLambda(this, [this] {
        SetAim(bTakingPointerFocus ? EAim::Pointer : EAim::Navigation);
    });
    Hit->OnFocusLost().AddWeakLambda(this, [this] { SetAim(EAim::None); });
    Hit->OnUnhovered().AddWeakLambda(this, [this] {
        if (Aim == EAim::Pointer) SetAim(EAim::None);
    });
}

UWidget *UMythicLoadoutChoice::GetFocusWidget() const {
    return bInteractive ? Hit.Get() : nullptr;
}

void UMythicLoadoutChoice::SetAim(EAim Source) {
    if (Aim == Source) return;
    const bool bHadFocus = IsPointedAt();
    Aim = Source;
    RefreshSurface();
    if (bHadFocus != IsPointedAt()) OnFocusChanged.Broadcast(ChoiceIndex, IsPointedAt());
}

void UMythicLoadoutChoice::NativeOnMouseEnter(const FGeometry &Geometry, const FPointerEvent &Event) {
    Super::NativeOnMouseEnter(Geometry, Event);
    // A device change can move the virtual cursor over a cell that is still being recycled.
    if (bInteractive && UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) {
        const int32 Entered = ChoiceIndex;
        UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateWeakLambda(this, [this, Entered] {
            if (ChoiceIndex == Entered) FollowPointer();
        }));
    }
}

FReply UMythicLoadoutChoice::NativeOnMouseMove(const FGeometry &Geometry, const FPointerEvent &Event) {
    if (UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) FollowPointer();
    return Super::NativeOnMouseMove(Geometry, Event);
}

void UMythicLoadoutChoice::FollowPointer() {
    if (Aim == EAim::Pointer || !bInteractive || !Hit || !Hit->IsHovered() || !IsHovered()) return;
    if (!DeferPointer.IsBound() || !DeferPointer.Execute(this)) FocusUnderPointer();
}

void UMythicLoadoutChoice::FocusUnderPointer() {
    if (!bInteractive || !Hit || !Hit->IsHovered()) return;
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    auto *Player = GetOwningPlayer();
    if (!Player || !Input || Input->GetCurrentInputType() != ECommonInputType::MouseAndKeyboard) return;
    TGuardValue<bool> FromPointer(bTakingPointerFocus, true);
    Hit->SetUserFocus(Player);
    // Re-entering the same button does not generate another Slate focus event.
    if (Hit->HasUserFocus(Player) || Hit->HasUserFocusedDescendants(Player)) SetAim(EAim::Pointer);
}

void UMythicRuneSocketWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();

    if (Hit) {
        Hit->OnPressed().AddWeakLambda(this, [this] { SetPressure(true); });
        Hit->OnReleased().AddWeakLambda(this, [this] { SetPressure(false); });
    }

    for (UWidgetAnimation *Anim : {Land.Get(), Unland.Get(), Refuse.Get(), Unseal.Get()}) {
        if (Anim) {
            FWidgetAnimationDynamicEvent Finished;
            Finished.BindDynamic(this, &UMythicRuneSocketWidget::HandleAnimationFinished);
            BindToAnimationFinished(Anim, Finished);
        }
    }

    SetState(CurrentState, nullptr, FLinearColor::White);
}

FReply UMythicRuneSocketWidget::NativeOnMouseButtonDown(const FGeometry &InGeometry, const FPointerEvent &InMouseEvent) {
    if (bInteractive && InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton) {
        OnAltPressed.Broadcast(ChoiceIndex);
        return FReply::Handled();
    }
    return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

void UMythicRuneSocketWidget::PresentBinding(bool bUnlocked, const UObject *Definition, UTexture2D *Texture,
                                              FLinearColor Tint, bool bRespond) {
    const bool bOpened = bUnlocked && CurrentState == EMythicRuneSocketState::Sealed;
    const auto State = !bUnlocked ? EMythicRuneSocketState::Sealed
        : Definition ? EMythicRuneSocketState::Filled : EMythicRuneSocketState::Empty;
    SetState(State, Texture, Tint);

    // Painting can complete long after the assignment sound played.
    const FSoftObjectPath Now(Definition);
    if (bRespond && bUnlocked) {
        if (bOpened) {
            PlayUnseal();
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Receipt);
        } else if (Now != LastBinding) {
            if (Definition) PlayLand();
            else PlayUnland();
            UMythicInterfaceAudioSubsystem::Respond(this, Definition ? EMythicInterfaceSound::Equip : EMythicInterfaceSound::Change);
        }
    }
    LastBinding = Now;
}

void UMythicRuneSocketWidget::SetState(EMythicRuneSocketState State, UTexture2D *Icon, FLinearColor Tint) {
    FSlateBrush Artwork;
    Artwork.SetResourceObject(Icon);
    if (Mark) Artwork.SetImageSize(Mark->GetBrush().GetImageSize());
    SetMark(State, Icon ? &Artwork : nullptr, Tint);
}

void UMythicRuneSocketWidget::ResetFeedback() {
    StopAllAnimations();
    for (auto *Layer : {RaisedArt.Get(), PressedArt.Get(), ImpactArt.Get()}) {
        if (Layer) Layer->SetRenderTransform(FWidgetTransform());
    }
    if (FocusRing) {
        UMythicUIManagerSubsystem::CancelTransition(FocusRing);
        FocusRing->SetVisibility(ESlateVisibility::Collapsed);
    }
    if (Glow) Glow->SetRenderOpacity(0.f);
    bLit = bPressed = bRaised = false;
    Aim = EAim::None;
    ForceVolatile(false);
    RefreshSurface();
}

void UMythicRuneSocketWidget::SetMark(EMythicRuneSocketState State, const FSlateBrush *Artwork, FLinearColor Tint) {
    CurrentState = State;
    CategoryTint = Tint;
    const bool bSealed = State == EMythicRuneSocketState::Sealed;
    const FLinearColor Dim(SealedMarkDim, SealedMarkDim, SealedMarkDim, 1.0f);

    const bool bHasArt = Mark && Artwork && Artwork->GetResourceObject();
    if (Mark) {
        if (bHasArt) {
            Mark->SetBrush(*Artwork);
            Mark->SetColorAndOpacity(bSealed ? Dim : FLinearColor::White);
            UMythicUIManagerSubsystem::Transition(Mark, ESlateVisibility::HitTestInvisible);
        }
        else {
            UMythicUIManagerSubsystem::CancelTransition(Mark);
            Mark->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
    if (Well) {
        // Filled marks can still be streaming. Don't promise an empty position while they load.
        const bool bVacant = State == EMythicRuneSocketState::Empty;
        Well->SetVisibility(bVacant || bFrameArtwork ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        Well->SetColorAndOpacity(bSealed ? Dim : FLinearColor::White);
    }
    const bool bCorner = LockedMark && bHasArt;
    if (Seal) Seal->SetVisibility(bSealed && !bCorner ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (LockedMark) LockedMark->SetVisibility(bSealed && bCorner ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    RefreshSurface();
}

void UMythicRuneSocketWidget::SetSelected(bool bInSelected) {
    if (bSelected == bInSelected) return;
    bSelected = bInSelected;
    RefreshSurface();
}

void UMythicRuneSocketWidget::BindAbilityKey() {
    if (!MappedKey || ChoiceIndex == INDEX_NONE) return;
    MappedKey->SetControl(static_cast<EMythicControl>(static_cast<uint8>(EMythicControl::SkillQ) + ChoiceIndex));
    MappedKey->SetBindingHint(true);
    if (KeyShelf) KeyShelf->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UMythicRuneSocketWidget::SetPressure(bool bDown) {
    if (bPressed == bDown) return;
    bPressed = bDown;
    if (!bDown || CurrentState != EMythicRuneSocketState::Sealed) {
        Pose(PressMark, bDown);
        if (bDown) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Press);
    }
    RefreshSurface();
}

void UMythicRuneSocketWidget::Pose(UWidgetAnimation *Animation, bool bActive) {
    if (!Animation) return;
    const auto *Settings = UMythicUserSettings::Get();
    if (Settings && Settings->GetReducedInterfaceMotion()) {
        StopAnimation(Animation);
        if (auto *Art = Animation == RaiseMark ? RaisedArt.Get() : PressedArt.Get()) {
            Art->SetRenderTransform(FWidgetTransform());
        }
        SetAnimationCurrentTime(Animation, 0.f);
        return;
    }
    if (bActive) PlayAnimationForward(Animation);
    else PlayAnimationReverse(Animation);
}

void UMythicRuneSocketWidget::LightPrint(UMaterialInstanceDynamic &Ink) const {
    // Keep the glint on the edge of the actual painting, including marks cut from a larger sheet.
    const auto Art = bFrameArtwork && Well ? Well->GetBrush() : PreviewBrush();
    const bool bVisible = Art.GetResourceObject() && !Art.GetImageSize().IsNearlyZero();
    auto *Print = bVisible ? Cast<UTexture2D>(Art.GetResourceObject()) : nullptr;
    Ink.SetScalarParameterValue(TEXT("Painted"), Print ? 1.f : 0.f);
    if (!Print) return;
    Ink.SetTextureParameterValue(TEXT("Print"), Print);
    const FBox2f Region = Art.GetUVRegion();
    const auto UV = Region.bIsValid ? Region : FBox2f(FVector2f::ZeroVector, FVector2f(1.f, 1.f));
    Ink.SetVectorParameterValue(TEXT("Cutout"), FLinearColor(UV.Min.X, UV.Min.Y, UV.GetSize().X, UV.GetSize().Y));
    const auto Space = FocusRing->GetBrush().GetImageSize();
    Ink.SetVectorParameterValue(TEXT("Footprint"), FLinearColor(Art.GetImageSize().X / FMath::Max(1.0, static_cast<double>(Space.X)),
        Art.GetImageSize().Y / FMath::Max(1.0, static_cast<double>(Space.Y)), 0.f, 1.f));
}

void UMythicRuneSocketWidget::RefreshSurface() {
    const bool bHot = IsPointedAt();
    const bool bShow = bSelected || bHot || bPressed;
    const bool bLocked = CurrentState == EMythicRuneSocketState::Sealed;
    if (bHot && !bLit) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    bLit = bHot;
    if (bRaised != (bHot && !bLocked)) {
        bRaised = bHot && !bLocked;
        Pose(RaiseMark, bRaised);
    }
    if (!FocusRing) return;
    if (bShow) {
        if (auto *Ink = FocusRing->GetDynamicMaterial()) {
            const auto *Settings = UMythicUserSettings::Get();
            Ink->SetScalarParameterValue(TEXT("Motion"), Settings && Settings->GetReducedInterfaceMotion() ? 0.f : 1.f);
            Ink->SetScalarParameterValue(TEXT("Hot"), bHot ? 1.f : 0.f);
            Ink->SetScalarParameterValue(TEXT("Pinned"), bSelected ? 1.f : 0.f);
            Ink->SetScalarParameterValue(TEXT("Locked"), bLocked ? 1.f : 0.f);
            Ink->SetScalarParameterValue(TEXT("Vacant"), CurrentState == EMythicRuneSocketState::Empty ? 1.f : 0.f);
            Ink->SetScalarParameterValue(TEXT("Pushed"), bPressed ? 1.f : 0.f);
            Ink->SetScalarParameterValue(TEXT("Paddle"), Aim == EAim::Navigation ? 1.f : 0.f);
            Ink->SetVectorParameterValue(TEXT("Pigment"), CategoryTint);
            LightPrint(*Ink);
        }
    }
    if (!Unseal || !IsAnimationPlaying(Unseal)) {
        UMythicUIManagerSubsystem::Transition(FocusRing, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}
void UMythicRuneSocketWidget::SetInteractive(bool bInInteractive) {
    bInteractive = bInInteractive;
    if (!bInteractive) {
        SetPressure(false);
        Aim = EAim::None;
        RefreshSurface();
    }
    if (Hit) {
        Hit->SetVisibility(bInteractive ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    }
}

void UMythicRuneSocketWidget::SetCellFeedback(EAim Source, bool bDown, bool bChosen) {
    Aim = Source;
    bSelected = bChosen;
    if (bDown != bPressed) SetPressure(bDown);
    else RefreshSurface();
}

FSlateBrush UMythicRuneSocketWidget::PreviewBrush() const {
    if (CurrentState == EMythicRuneSocketState::Sealed && Seal && Seal->IsVisible()) return Seal->GetBrush();
    if (Mark && Mark->IsVisible()) return Mark->GetBrush();
    return Well ? Well->GetBrush() : FSlateBrush();
}

void UMythicRuneSocketWidget::Play(UWidgetAnimation *Anim) {
    const auto *Settings = UMythicUserSettings::Get();
    if (!Anim || (Settings && Settings->GetReducedInterfaceMotion())) return;
    // Volatile only while something moves; a still socket is cached like any other.
    ForceVolatile(true);
    PlayAnimation(Anim);
}

void UMythicRuneSocketWidget::HandleAnimationFinished() {
    for (const UWidgetAnimation *Anim : {Land.Get(), Unland.Get(), Refuse.Get(), Unseal.Get()}) {
        if (Anim && IsAnimationPlaying(Anim)) {
            return;
        }
    }
    if (Glow) Glow->SetRenderOpacity(0.f);
    RefreshSurface();
    ForceVolatile(false);
}

void UMythicRuneSocketWidget::PlayLand() {
    Play(Land);
}

void UMythicRuneSocketWidget::PlayUnland() {
    Play(Unland);
}

void UMythicRuneSocketWidget::PlayRefuse() {
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
    Play(Refuse);
}

void UMythicRuneSocketWidget::PlayUnseal() {
    const auto *Settings = UMythicUserSettings::Get();
    if (!FocusRing || !Unseal || (Settings && Settings->GetReducedInterfaceMotion())) return;
    FocusRing->SetVisibility(ESlateVisibility::HitTestInvisible);
    Play(Unseal);
}
