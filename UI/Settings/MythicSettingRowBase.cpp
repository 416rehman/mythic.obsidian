
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "UI/Settings/MythicUserSettings.h"

#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Framework/Application/SlateApplication.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "UI/Kit/MythicKitInputs.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "CommonInputSubsystem.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingsScreenBase.h"

void UMythicSettingRowBase::NativeConstruct() {
    Super::NativeConstruct();

    if (Img_Ground) {
        Img_Ground->SetVisibility(ESlateVisibility::HitTestInvisible);
        Img_Ground->SetRenderOpacity(RestingGroundOpacity);
    }

    // A heading is text, not a stop. Letting it take focus makes a pad feel broken: the row lights up and
    // then answers nothing.
    SetIsFocusable(!UMythicSettingsScreenBase::IsGroupHeading(Definition));

    // Only the row takes focus. Its pointer controls opt out before CommonUI builds them.

    if (Btn_Left && !Btn_Left->OnClicked.IsBound()) {
        Btn_Left->OnClicked.AddDynamic(this, &UMythicSettingRowBase::HandleStepDown);
    }
    if (Btn_Right && !Btn_Right->OnClicked.IsBound()) {
        Btn_Right->OnClicked.AddDynamic(this, &UMythicSettingRowBase::HandleStepUp);
    }
    if (Btn_Switch && !Btn_Switch->OnClicked.IsBound()) {
        Btn_Switch->OnClicked.AddDynamic(this, &UMythicSettingRowBase::HandleSwitchClicked);
    }
    // A chevron that lights under the cursor is how a player learns it is a button and not an ornament.
    if (Btn_Left && !Btn_Left->OnHovered.IsBound()) {
        Btn_Left->OnHovered.AddDynamic(this, &UMythicSettingRowBase::HandleLeftHovered);
        Btn_Left->OnUnhovered.AddDynamic(this, &UMythicSettingRowBase::HandleChevronUnhovered);
    }
    if (Btn_Right && !Btn_Right->OnHovered.IsBound()) {
        Btn_Right->OnHovered.AddDynamic(this, &UMythicSettingRowBase::HandleRightHovered);
        Btn_Right->OnUnhovered.AddDynamic(this, &UMythicSettingRowBase::HandleChevronUnhovered);
    }
    if (Edit_Value && !Edit_Value->OnTextCommitted.IsBound()) {
        Edit_Value->OnTextCommitted.AddDynamic(this, &UMythicSettingRowBase::HandleValueTyped);
    }

    PushToWidgets();
}

FReply UMythicSettingRowBase::NativeOnFocusReceived(const FGeometry &Geo, const FFocusEvent &Event) {
    // CommonUI otherwise sends a synthetic click at the centre of the row, outside its switch.
    if (const auto *Click = ICommonInputModule::GetSettings().GetEnhancedInputClickAction(); Click && !Accept.IsValid()) {
        FBindUIActionArgs Args(Click, false, FSimpleDelegate::CreateUObject(this, &ThisClass::ActivateRow));
        Args.InputMode = ECommonInputMode::Menu;
        Args.bConsumeInput = true;
        Accept = RegisterUIActionBinding(Args);
    }
    ApplyFocusVisuals(true);
    if (Event.GetCause() == EFocusCause::Navigation) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    }
    if (UMythicSettingsScreenBase *Owner = Screen.Get()) {
        Owner->SetFocusedRow(Definition);
    }
    OnFocusChanged(true);
    return Super::NativeOnFocusReceived(Geo, Event);
}

void UMythicSettingRowBase::NativeOnFocusLost(const FFocusEvent &Event) {
    ReleaseAccept();
    ApplyFocusVisuals(false);
    OnFocusChanged(false);
    Super::NativeOnFocusLost(Event);
}

void UMythicSettingRowBase::ReleaseAccept() {
    if (Accept.IsValid()) {
        RemoveActionBinding(Accept);
        Accept.Unregister();
    }
}

void UMythicSettingRowBase::NativeDestruct() {
    ReleaseAccept();
    DragPointer.Reset();
    Super::NativeDestruct();
}

TOptional<float> UMythicSettingRowBase::TrackAlphaAt(const FPointerEvent &Event) const {
    if (!TrackBox || !Img_Knob) return {};
    const auto &Track = TrackBox->GetCachedGeometry();
    const FVector2D PointerPosition = Event.GetScreenSpacePosition();
    if (!DragPointer && !Track.IsUnderLocation(PointerPosition)) return {};
    const float Thumb = Img_Knob->GetCachedGeometry().GetLocalSize().X;
    const float Travel = Track.GetLocalSize().X - Thumb;
    if (Travel <= KINDA_SMALL_NUMBER) return {};
    const float Centre = Track.AbsoluteToLocal(PointerPosition).X;
    return FMath::Clamp((Centre - Thumb * .5f) / Travel, 0.f, 1.f);
}

FReply UMythicSettingRowBase::NativeOnMouseButtonDown(const FGeometry &Geo, const FPointerEvent &Event) {
    if (DragPointer || (!Event.IsTouchEvent() && Event.GetEffectingButton() != EKeys::LeftMouseButton)) {
        return Super::NativeOnMouseButtonDown(Geo, Event);
    }
    if (const auto Alpha = TrackAlphaAt(Event); Alpha && IsAvailable()) {
        DragPointer = Event.GetPointerIndex();
        PreviewNormalised(*Alpha);
        return FReply::Handled().SetUserFocus(TakeWidget(), EFocusCause::Mouse).CaptureMouse(TakeWidget());
    }
    return FReply::Handled().SetUserFocus(TakeWidget(), EFocusCause::Mouse);
}

FReply UMythicSettingRowBase::NativeOnMouseMove(const FGeometry &Geo, const FPointerEvent &Event) {
    if (DragPointer && *DragPointer == Event.GetPointerIndex()) {
        if (const auto Alpha = TrackAlphaAt(Event)) PreviewNormalised(*Alpha);
        return FReply::Handled();
    }
    FollowPointer(Event);
    return Super::NativeOnMouseMove(Geo, Event);
}

FReply UMythicSettingRowBase::NativeOnMouseButtonUp(const FGeometry &Geo, const FPointerEvent &Event) {
    if (DragPointer && *DragPointer == Event.GetPointerIndex() &&
        (Event.IsTouchEvent() || Event.GetEffectingButton() == EKeys::LeftMouseButton)) {
        const auto Alpha = TrackAlphaAt(Event);
        DragPointer.Reset();
        Draft->FinishDrag(Definition.SourceName);
        if (Alpha && IsAvailable()) SetNormalisedValue(*Alpha);
        else PushToWidgets();
        return FReply::Handled().ReleaseMouseCapture();
    }
    return Super::NativeOnMouseButtonUp(Geo, Event);
}

void UMythicSettingRowBase::NativeOnMouseCaptureLost(const FCaptureLostEvent &Event) {
    if (DragPointer) {
        DragPointer.Reset();
        Draft->FinishDrag(Definition.SourceName);
        PushToWidgets();
    }
    Super::NativeOnMouseCaptureLost(Event);
}

void UMythicSettingRowBase::PositionKnob(float Alpha) {
    if (!BeforeKnob || !AfterKnob) return;
    // Let UMG split the space left after the thumb is measured, even during live resize.
    const auto Stretch = [](UWidget &Space, float Fraction) {
        FSlateChildSize Size(ESlateSizeRule::Fill);
        Size.Value = Fraction;
        CastChecked<UHorizontalBoxSlot>(Space.Slot)->SetSize(Size);
    };
    Stretch(*BeforeKnob, Alpha);
    Stretch(*AfterKnob, 1.f - Alpha);
    if (Img_Fill) {
        Img_Fill->SetRenderTransformPivot(FVector2D(0.f, .5f));
        Img_Fill->SetRenderScale(FVector2D(Alpha, 1.f));
    }
}

void UMythicSettingRowBase::PreviewNormalised(float Alpha) {
    const float Raw = FMath::Lerp(Definition.MinValue, Definition.MaxValue, Alpha);
    Draft->PreviewDrag(Definition.SourceName, Raw);
    if (Definition.SourceName == UMythicUserSettings::InterfaceVolumeKey()) {
        if (auto *Player = GetOwningLocalPlayer()) {
            if (auto *Audio = Player->GetSubsystem<UMythicInterfaceAudioSubsystem>()) Audio->PreviewVolume(Alpha);
        }
    }
    PositionKnob(Alpha);
    if (Edit_Value) {
        Edit_Value->SetText(UMythicSettingAccess::FormatNumber(Definition, Raw));
    }
}

void UMythicSettingRowBase::NativeOnMouseEnter(const FGeometry &Geo, const FPointerEvent &Event) {
    Super::NativeOnMouseEnter(Geo, Event);
    FollowPointer(Event);
}

void UMythicSettingRowBase::FollowPointer(const FPointerEvent &Event) {
    if (bHovered || Event.GetCursorDelta().IsNearlyZero() ||
        UMythicSettingsScreenBase::IsGroupHeading(Definition)) return;
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (Input && Input->GetCurrentInputType() != ECommonInputType::MouseAndKeyboard) return;
    bHovered = true;
    const bool bFocused = HasAnyUserFocus() || HasUserFocusedDescendants(GetOwningPlayer());
    if (!bFocused) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
    ApplyFocusVisuals(bFocused);
}

void UMythicSettingRowBase::NativeOnMouseLeave(const FPointerEvent &Event) {
    Super::NativeOnMouseLeave(Event);
    if (!bHovered) return;
    bHovered = false;
    ApplyFocusVisuals(HasAnyUserFocus() || HasUserFocusedDescendants(GetOwningPlayer()));
}

void UMythicSettingRowBase::HandleStepDown() {
    if (IsAvailable()) {
        Nudge(-1);
    }
}

void UMythicSettingRowBase::HandleStepUp() {
    if (IsAvailable()) {
        Nudge(1);
    }
}

void UMythicSettingRowBase::HandleSwitchClicked() {
    if (IsAvailable()) {
        ActivateRow();
    }
}

void UMythicSettingRowBase::HandleLeftHovered() {
    if (Img_Left && IsAvailable()) {
        Img_Left->SetColorAndOpacity(FMythicUIStyle::Get().Ink);
    }
}

void UMythicSettingRowBase::HandleRightHovered() {
    if (Img_Right && IsAvailable()) {
        Img_Right->SetColorAndOpacity(FMythicUIStyle::Get().Ink);
    }
}

void UMythicSettingRowBase::HandleChevronUnhovered() {
    // Back to whatever the row's focus state says, not unconditionally to idle: a focused row keeps gold.
    ApplyFocusVisuals(HasAnyUserFocus() || HasUserFocusedDescendants(GetOwningPlayer()));
}

UWidget *UMythicSettingRowBase::FocusedNumber() const {
    auto *Player = GetOwningPlayer();
    return Edit_Value && Player && (Edit_Value->HasUserFocus(Player) || Edit_Value->HasUserFocusedDescendants(Player))
        ? Edit_Value.Get() : nullptr;
}

bool UMythicSettingRowBase::CancelNumberEdit() {
    if (!FocusedNumber()) return false;
    Edit_Value->SetText(GetValueText());
    SetUserFocus(GetOwningPlayer());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    return true;
}

void UMythicSettingRowBase::HandleValueTyped(const FText &Text, ETextCommit::Type CommitType) {
    // CommonUI passes focus through the enclosing text box when the input method changes.
    // That programmatic move must leave the typed number available for either Enter or Back.
    if (CommitType == ETextCommit::Default) return;
    if (CommitType != ETextCommit::OnCleared && IsAvailable() && !Text.EqualTo(GetValueText())) {
        if (const auto Raw = UMythicSettingAccess::ParseNumber(Definition, Text.ToString())) {
            Draft->WriteValue(Definition, *Raw);
            NotifyChanged();
        } else {
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        }
    }
    PushToWidgets();
    if (CommitType == ETextCommit::OnEnter && GetOwningPlayer()) SetUserFocus(GetOwningPlayer());
}

FReply UMythicSettingRowBase::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) {
    if (Edit_Value && FSlateApplication::Get().GetNavigationActionFromKey(Event) == EUINavigationAction::Back
        && CancelNumberEdit()) return FReply::Handled();
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

FReply UMythicSettingRowBase::NativeOnKeyDown(const FGeometry &Geo, const FKeyEvent &Event) {
    const FMythicInputStep Input = FMythicInputStep::FromKey(Event.GetKey());
    if (!Input.IsHandled()) {
        return Super::NativeOnKeyDown(Geo, Event);
    }
    if (!IsAvailable()) return FReply::Handled();
    if (Input.bAccept) {
        if (!Event.IsRepeat()) ActivateRow();
    }
    else {
        Nudge(Input.Delta);
    }
    // Handled either way, so left and right adjust the value instead of walking Slate navigation out of
    // the list.
    return FReply::Handled();
}

void UMythicSettingRowBase::Redraw() {
    PushToWidgets();
    OnValueChanged();
}

void UMythicSettingRowBase::PushToWidgets() {
    if (!Draft) return;
    if (Text_Label) Text_Label->SetText(Definition.Label);
    const bool bEditable = IsAvailable();
    if (Btn_Switch) {
        UMythicUIManagerSubsystem::Transition(Btn_Switch, bEditable ? ESlateVisibility::Visible
            : ESlateVisibility::HitTestInvisible, {}, bEditable ? 1.f : 0.f);
    }
    if (ReadOnlyMark) {
        UMythicUIManagerSubsystem::Transition(ReadOnlyMark, bEditable ? ESlateVisibility::Collapsed
            : ESlateVisibility::HitTestInvisible);
    }
    if (Text_Value) Text_Value->SetText(GetValueText());
    if (Edit_Value) {
        Edit_Value->SetIsReadOnly(!bEditable);
        Edit_Value->SetText(GetValueText());
    }
    UWidget *Controls[] = {Btn_Left, Btn_Right, TrackBox};
    for (UWidget *Control : Controls) {
        if (Control) UMythicUIManagerSubsystem::Transition(Control,
            bEditable ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible,
            {}, bEditable ? 1.f : UnavailableTint.A);
    }
    if (Img_Track) {
        const auto &Style = FMythicUIStyle::Get();
        const bool bToggle = Definition.Control == EMythicSettingControl::Toggle;
        const bool bOn = bToggle && GetOptionIndex() > 0;
        Img_Track->SetColorAndOpacity(bOn ? Style.Accent : Style.InkSubtle);
        if (bToggle) {
            PositionKnob(bOn ? 1.f : 0.f);
            if (Img_Knob) Img_Knob->SetColorAndOpacity(bOn ? Style.AccentBright : Style.InkSubtle);
        } else {
            PositionKnob(GetNormalisedValue());
        }
    }
}

void UMythicSettingRowBase::ApplyFocusVisuals(bool bFocused) {
    // Keep focus on the row being edited when the pointer passes over a neighbour.
    if (Img_Ground) {
        const float Hover = FMath::Lerp(RestingGroundOpacity, 1.f, .5f);
        const float Ink = bFocused ? 1.f : (bHovered ? Hover : RestingGroundOpacity);
        UMythicUIManagerSubsystem::Transition(Img_Ground, ESlateVisibility::HitTestInvisible, {}, Ink);
    }
    if (Img_FocusBar) {
        UMythicUIManagerSubsystem::Transition(Img_FocusBar,
            bFocused ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (Text_Label) {
        const auto &Style = FMythicUIStyle::Get();
        Text_Label->SetColorAndOpacity((bFocused || bHovered) ? Style.Ink : Style.InkLabel);
    }
    const FLinearColor Accent = bFocused ? FMythicUIStyle::Get().Accent : FMythicUIStyle::Get().InkSubtle;
    if (Img_Left) {
        Img_Left->SetColorAndOpacity(Accent);
    }
    if (Img_Right) {
        Img_Right->SetColorAndOpacity(Accent);
    }
}

void UMythicSettingRowBase::Nudge(int32 Delta) {
    if (!IsAvailable() || (Screen.IsValid() && Screen->IsTurningPage())) return;
    switch (Definition.Control) {
        case EMythicSettingControl::Slider: {
            const float Step = Definition.StepSize;
            const float Current = Draft->ReadValue(Definition);
            const float Next = FMath::Clamp(Current + Step * static_cast<float>(Delta), Definition.MinValue, Definition.MaxValue);
            if (!FMath::IsNearlyEqual(Next, Current)) {
                Draft->WriteValue(Definition, Next);
                NotifyChanged();
            }
            break;
        }
        case EMythicSettingControl::Select:
        case EMythicSettingControl::Toggle:
            StepOption(Delta);
            break;
        default:
            break;
    }
}

void UMythicSettingRowBase::ActivateRow() {
    if (!IsAvailable() || (Screen.IsValid() && Screen->IsTurningPage())) return;
    switch (Definition.Control) {
        case EMythicSettingControl::Slider:
            if (Edit_Value && GetOwningPlayer()) {
                Edit_Value->SetUserFocus(GetOwningPlayer());
                UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Press);
            }
            break;
        case EMythicSettingControl::Toggle:
        case EMythicSettingControl::Select: {
            const int32 Count = Draft->GetAvailableOptions(Definition).Num();
            if (Count > 0) SetOptionIndex((GetOptionIndex() + 1) % Count);
            break;
        }
        case EMythicSettingControl::Action:
        case EMythicSettingControl::Keybind:
            OnActionTriggered();
            break;
        default:
            break;
    }
}

void UMythicSettingRowBase::SetDefinition(const FMythicSettingDefinition &InDefinition,
                                          UMythicSettingsScreenBase *InScreen, UMythicSettingAccess *InDraft) {
    Draft = InDraft;
    Definition = InDefinition;
    Screen = InScreen;
    PushToWidgets();
    OnDefinitionSet();
}

FText UMythicSettingRowBase::GetValueText() const {
    if (!Draft) return FText::GetEmpty();
    if (Draft->IsPartySuspended(Definition)) return NSLOCTEXT("Mythic", "PartyPaused", "Paused");
    return Draft->GetDisplayText(Definition);
}

float UMythicSettingRowBase::GetNormalisedValue() const {
    if (!Draft) return 0.f;
    const float Span = Definition.MaxValue - Definition.MinValue;
    if (Span <= KINDA_SMALL_NUMBER) {
        return 0.0f;
    }
    return FMath::Clamp((Draft->ReadValue(Definition) - Definition.MinValue) / Span, 0.0f, 1.0f);
}

TArray<FText> UMythicSettingRowBase::GetOptionLabels() const {
    TArray<FText> Labels;
    if (!Draft) return Labels;
    for (const FMythicSettingOption &Option : Draft->GetAvailableOptions(Definition)) {
        Labels.Add(Option.Label);
    }
    return Labels;
}

int32 UMythicSettingRowBase::GetOptionIndex() const {
    return Draft ? Draft->ReadOptionIndex(Definition) : INDEX_NONE;
}

bool UMythicSettingRowBase::IsAvailable() const {
    return Draft && Draft->IsSettingAvailable(Definition) && !Draft->IsPartySuspended(Definition);
}

bool UMythicSettingRowBase::IsChangedFromDefault() const {
    return Draft && !Draft->IsAtDefault(Definition);
}

void UMythicSettingRowBase::StepOption(int32 Delta) {
    if (!IsAvailable()) {
        return;
    }
    const int32 Count = Draft->GetAvailableOptions(Definition).Num();
    if (Count <= 0) {
        return;
    }
    SetOptionIndex(FMath::Clamp(GetOptionIndex() + Delta, 0, Count - 1));
}

void UMythicSettingRowBase::SetOptionIndex(int32 Index) {
    if (!IsAvailable()) {
        return;
    }
    if (Index == GetOptionIndex()) return;
    Draft->WriteOptionIndex(Definition, Index);
    NotifyChanged();
}

void UMythicSettingRowBase::SetNormalisedValue(float Normalised) {
    if (!IsAvailable()) {
        return;
    }
    const float Value = FMath::Lerp(Definition.MinValue, Definition.MaxValue, FMath::Clamp(Normalised, 0.0f, 1.0f));
    if (FMath::IsNearlyEqual(Draft->ReadValue(Definition), Value)) {
        PushToWidgets();
        return;
    }
    Draft->WriteValue(Definition, Value);
    NotifyChanged();
}

void UMythicSettingRowBase::ResetToDefault() {
    if (!IsAvailable()) return;
    Draft->StageDefault(Definition);
    NotifyChanged();
}

void UMythicSettingRowBase::NotifyChanged() {
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Change);
    PushToWidgets();
    if (UMythicSettingsScreenBase *Owner = Screen.Get()) {
        Owner->MarkPendingApply();
        Owner->SetFocusedRow(Definition);
    } else {
        OnAdjustment.ExecuteIfBound();
    }
    OnValueChanged();
}
