
#include "UI/Settings/MythicSettingRowBase.h"
#include "CommonUIExtensions.h"
#include "UI/MythicTags_UI.h"
#include "UI/Settings/MythicValuePicker.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicSignalSample.h"
#include "Components/UniformGridPanel.h"

#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/StackBox.h"
#include "Components/StackBoxSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "UI/Controls/MythicInputStep.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicSettingsScreenBase.h"

namespace {
bool AuditionChannel(const UWidget &Widget, FName Setting) {
    auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(Widget.GetOwningLocalPlayer());
    return Audio && Audio->Audition(Setting);
}
}

#if WITH_EDITOR
void UMythicSettingRowBase::NativePreConstruct() {
    Super::NativePreConstruct();
    if (!IsDesignTime() || !PreviewCatalog || !Definition.SourceName.IsNone()) return;
    const auto Kind = TrackBox ? EMythicSettingControl::Slider
        : Btn_Switch ? EMythicSettingControl::Toggle : EMythicSettingControl::Select;
    const auto *Example = PreviewCatalog->Settings.FindByPredicate([Kind](const auto &Row) { return Row.Control == Kind; });
    if (Example) PreviewSetting(*Example, true);
}

void UMythicSettingRowBase::PreviewSetting(const FMythicSettingDefinition &Field, bool bFocused) {
    Definition = Field;
    bRowFocused = bFocused;
    if (Text_Label) Text_Label->SetText(Field.Label);
    if (Img_FocusBar) Img_FocusBar->SetVisibility(bFocused ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    for (UImage *Mark : {FieldMark.Get(), Img_Pending.Get(), ReadOnlyMark.Get()}) {
        if (Mark) Mark->SetVisibility(ESlateVisibility::Collapsed);
    }
    if (TrackBox) {
        if (Edit_Value) Edit_Value->SetText(UMythicSettingAccess::FormatNumber(Field, Field.DefaultValue));
        if (BeforeKnob && AfterKnob && Cast<UHorizontalBoxSlot>(BeforeKnob->Slot) && Cast<UHorizontalBoxSlot>(AfterKnob->Slot))
            PositionKnob(Field.SliderPosition(Field.DefaultValue), true);
        return;
    }

    const auto Options = Field.GetOptions();
    const int32 Index = UMythicSettingAccess::ResolveDefaultOptionIndex(Options, Field.DefaultValue);
    if (Text_Value) {
        if (Field.SourceName == FMythicDisplayMode::Resolution) {
            if (const auto *Settings = UMythicUserSettings::Get())
                Text_Value->SetText(FMythicDisplayMode::Dimensions(Settings->GetDesktopResolution()));
        } else {
            Text_Value->SetText(Options.IsValidIndex(Index) ? Options[Index].Label : FText::GetEmpty());
        }
    }
    PaintControl(Img_Track, Btn_Switch, Index > 0, true);
    PaintControl(Img_Left, Btn_Left, 0.f, Index != 0);
    PaintControl(Img_Right, Btn_Right, 1.f, Index == INDEX_NONE || Index + 1 < Options.Num());
}
#endif

void UMythicSettingRowBase::NativeConstruct() {
    Super::NativeConstruct();

    // A heading is text, not a stop. Letting it take focus makes a pad feel broken: the row lights up and
    // then answers nothing.
    SetIsFocusable(!UMythicSettingsScreenBase::IsGroupHeading(Definition));

    if (Btn_Left) Btn_Left->OnClicked.AddUniqueDynamic(this, &ThisClass::HandleStepDown);
    if (Btn_Right) Btn_Right->OnClicked.AddUniqueDynamic(this, &ThisClass::HandleStepUp);
    if (Btn_Switch) Btn_Switch->OnClicked.AddUniqueDynamic(this, &ThisClass::HandleSwitchClicked);
    if (Btn_Value) Btn_Value->OnClicked.AddUniqueDynamic(this, &ThisClass::HandleSwitchClicked);
    for (UButton *Button : {Btn_Left.Get(), Btn_Right.Get(), Btn_Switch.Get(), Btn_Value.Get()}) {
        if (!Button) continue;
        Button->OnHovered.AddUniqueDynamic(this, &ThisClass::RefreshControl);
        Button->OnUnhovered.AddUniqueDynamic(this, &ThisClass::RefreshControl);
        Button->OnPressed.AddUniqueDynamic(this, &ThisClass::RefreshControl);
        Button->OnReleased.AddUniqueDynamic(this, &ThisClass::RefreshControl);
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
    OnLocalFocus.ExecuteIfBound();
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
    bHovered = false;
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

void UMythicSettingRowBase::ReleaseSamples() {
    if (!PaletteGuide || LastPalette == INDEX_NONE) return;
    LastPalette = INDEX_NONE;
    UMythicUIManagerSubsystem::CancelTransition(PaletteGuide);
    PaletteGuide->SetVisibility(ESlateVisibility::Collapsed);
    PaletteGuide->ClearChildren();
    SamplePool.ReleaseAll();
}

void UMythicSettingRowBase::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SamplePool.ReleaseAllSlateResources();
}

void UMythicSettingRowBase::NativeDestruct() {
    ReleaseSamples();
    ReleaseAccept();
    if (DragPointer) EndDrag();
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
        // Stage before releasing the preview. This prevents a one-frame jump back to the old volume.
        if (Alpha && IsAvailable()) SetNormalisedValue(*Alpha);
        EndDrag();
        PushToWidgets();
        return FReply::Handled().ReleaseMouseCapture();
    }
    return Super::NativeOnMouseButtonUp(Geo, Event);
}

void UMythicSettingRowBase::NativeOnMouseCaptureLost(const FCaptureLostEvent &Event) {
    if (DragPointer) {
        EndDrag();
        if (auto *Audio = ULocalPlayer::GetSubsystem<UMythicInterfaceAudioSubsystem>(GetOwningLocalPlayer())) {
            Audio->StopAudition();
        }
        PushToWidgets();
    }
    Super::NativeOnMouseCaptureLost(Event);
}

void UMythicSettingRowBase::EndDrag() {
    DragPointer.Reset();
    if (Local) Local->Sample.ExecuteIfBound(Local->Value, false);
    else if (Draft) Draft->FinishDrag(Definition.SourceName);
}

void UMythicSettingRowBase::PositionKnob(float Alpha, bool bEnabled) {
    if (!BeforeKnob || !AfterKnob) return;
    // Let UMG split the space left after the thumb is measured, even during live resize.
    const auto Stretch = [](UWidget &Space, float Fraction) {
        FSlateChildSize Size(ESlateSizeRule::Fill);
        Size.Value = Fraction;
        CastChecked<UHorizontalBoxSlot>(Space.Slot)->SetSize(Size);
    };
    Stretch(*BeforeKnob, Alpha);
    Stretch(*AfterKnob, 1.f - Alpha);
    PaintControl(Img_Track, nullptr, Alpha, bEnabled);
    PaintControl(Img_Knob, nullptr, Alpha, bEnabled);
}

void UMythicSettingRowBase::PreviewNormalised(float Alpha) {
    const float Raw = Definition.SliderValue(Alpha);
    if (Local) Local->Sample.ExecuteIfBound(Raw, false);
    else Draft->PreviewDrag(Definition.SourceName, Raw);
    if (!AuditionChannel(*this, Definition.SourceName)) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Adjust);
    }
    PositionKnob(Definition.SliderPosition(Raw), true);
    if (Edit_Value) {
        Edit_Value->SetText(UMythicSettingAccess::FormatNumber(Definition, Raw));
    }
}

void UMythicSettingRowBase::NativeOnMouseEnter(const FGeometry &Geo, const FPointerEvent &Event) {
    Super::NativeOnMouseEnter(Geo, Event);
    FollowPointer(Event);
}

void UMythicSettingRowBase::FollowPointer(const FPointerEvent &Event) {
    if (Local && CanFollowPointer.IsBound() && !CanFollowPointer.Execute()) return;
    if (bHovered || Event.GetCursorDelta().IsNearlyZero() ||
        UMythicSettingsScreenBase::IsGroupHeading(Definition)) return;
    if (!UMythicUIActionRouter::IsPointerMoving(GetOwningLocalPlayer())) return;
    bHovered = true;
    const bool bFocused = HasAnyUserFocus() || HasUserFocusedDescendants(GetOwningPlayer());
    if (!bFocused && GetOwningPlayer() && (!Screen.IsValid() ||
        (!Screen->IsEditingNumber() && !Screen->IsTurningPage()))) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Focus);
        SetUserFocus(GetOwningPlayer());
        return;
    }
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
        if (GetOwningPlayer()) SetUserFocus(GetOwningPlayer());
        Nudge(-1);
    }
}

void UMythicSettingRowBase::HandleStepUp() {
    if (IsAvailable()) {
        if (GetOwningPlayer()) SetUserFocus(GetOwningPlayer());
        Nudge(1);
    }
}

void UMythicSettingRowBase::HandleSwitchClicked() {
    if (IsAvailable()) {
        if (GetOwningPlayer()) SetUserFocus(GetOwningPlayer());
        ActivateRow();
    }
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
            WriteNumber(*Raw);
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
    const FKey Key = Event.GetKey();
    if (Definition.Control == EMythicSettingControl::Slider && (Key == EKeys::Home || Key == EKeys::End)
        && !FocusedNumber() && !Event.IsAltDown() && !Event.IsControlDown() && !Event.IsCommandDown()) {
        if (!Event.IsRepeat() && (!Screen.IsValid() || !Screen->IsTurningPage())) {
            SetNormalisedValue(Key == EKeys::End ? 1.f : 0.f);
        }
        return FReply::Handled();
    }
    const FMythicInputStep Input = FMythicInputStep::FromKey(Key);
    if (!Input.IsHandled()) {
        return Super::NativeOnKeyDown(Geo, Event);
    }
    if (!IsAvailable()) return FReply::Handled();
    if (Input.bAccept) {
        if (!Event.IsRepeat()) ActivateRow();
    }
    else {
        RepeatedSteps = Event.IsRepeat() ? RepeatedSteps + 1 : 0;
        Nudge(Input.Delta, RepeatedSteps);
    }
    // Handled either way, so left and right adjust the value instead of walking Slate navigation out of
    // the list.
    return FReply::Handled();
}

void UMythicSettingRowBase::Redraw() {
    PushToWidgets();
    OnValueChanged();
    OnOptionsChanged.ExecuteIfBound();
}

void UMythicSettingRowBase::PushToWidgets() {
    if (!Draft) return;
    if (Text_Label) Text_Label->SetText(Definition.Label);
    if (FieldMark && Definition.Symbol.GetResourceObject()) {
        const bool bGroup = UMythicUserSettings::HUDKeys().Contains(Definition.SourceName);
        const auto Mode = bGroup ? EMythicHUDMode(GetOptionIndex()) : EMythicHUDMode::Always;
        const float Strength = Mode == EMythicHUDMode::Off ? .36f : Mode == EMythicHUDMode::Always ? 1.f : .78f;
        UMythicUIManagerSubsystem::Transition(FieldMark, ESlateVisibility::HitTestInvisible, {}, Strength);
    }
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
    if (PaletteGuide && Definition.SourceName == UMythicUserSettings::SignalPaletteKey()) {
        const int32 Choice = FMath::RoundToInt(Draft->ReadValue(Definition));
        if (LastPalette != Choice) {
            LastPalette = Choice;
            // First launch previews combat colours. The full settings page also shows item grades.
            UMythicSignalSample::Present(SamplePool, *PaletteGuide, SignalExampleClass, Choice, Screen.IsValid());
        }
    } else {
        ReleaseSamples();
    }
    if (Edit_Value) {
        Edit_Value->SetIsReadOnly(!bEditable);
        Edit_Value->SetText(GetValueText());
    }
    if (Btn_Value) Btn_Value->SetVisibility(bEditable ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
    // Keep the arrow slots occupied so a lock never moves the value.
    for (UButton *Arrow : {Btn_Left.Get(), Btn_Right.Get()}) {
        if (Arrow) UMythicUIManagerSubsystem::Transition(Arrow,
            bEditable ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible,
            {}, bEditable ? 1.f : 0.f);
    }
    if (TrackBox) UMythicUIManagerSubsystem::Transition(TrackBox,
        bEditable ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible,
        {}, bEditable ? 1.f : UnavailableTint.A);
    if (Img_Pending) {
        const bool bChanged = Local ? !FMath::IsNearlyEqual(Local->Value, Local->Original)
            : Screen.IsValid() && Draft->IsStaged(Definition.SourceName);
        UMythicUIManagerSubsystem::Transition(Img_Pending, bChanged
            ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    RefreshControl();
}

void UMythicSettingRowBase::PaintControl(UImage *Mark, const UButton *Button, float Value, bool bEnabled) const {
    if (!Mark) return;
    auto *Ink = Mark->GetDynamicMaterial();
    if (!Ink) return;
    const auto &Style = FMythicUIStyle::Get();
    const auto *Settings = UMythicUserSettings::Get();
    const bool bOver = bHovered && (!Button || Button->IsHovered());
    const bool bPressed = DragPointer.IsSet() || (Button && Button->IsPressed());
    Ink->SetVectorParameterValue(Style.ButtonStateParameter, FLinearColor(Value, bRowFocused, bOver, bEnabled));
    if (!Draft) return;
    const int32 Dye = FMath::RoundToInt(Draft->ReadPreview(UMythicUserSettings::FocusColourKey(),
        Settings ? Settings->GetFocusColour() : 0));
    Ink->SetVectorParameterValue(Style.ClothDyeParameter,
        Style.FocusDyes.IsValidIndex(Dye) ? Style.FocusDyes[Dye] : Style.AccentBright);
    Ink->SetScalarParameterValue(Style.ClothPressParameter, bEnabled && bPressed);
    const bool bQuiet = Draft->ReadPreview(UMythicUserSettings::QuietFlashesKey(), Settings && Settings->GetQuietFlashes()) > .5f;
    Ink->SetScalarParameterValue(Style.ButtonActivationParameter, bQuiet ? -10.f : ActivationTime);
    Ink->SetScalarParameterValue(Style.ClothFocusParameter, FocusTime);
    Ink->SetScalarParameterValue(Style.ClothMotionParameter, Draft->ReadPreview(
        UMythicUserSettings::InterfaceMotionKey(), Settings && Settings->GetReducedInterfaceMotion()));
}

void UMythicSettingRowBase::RefreshControl() {
    if (!Draft || UMythicSettingsScreenBase::IsGroupHeading(Definition)) return;
    const bool bEnabled = IsAvailable();
    const auto &Style = FMythicUIStyle::Get();
    if (Text_Label) {
        const auto *Settings = UMythicUserSettings::Get();
        const bool bBright = bRowFocused || bHovered || (Settings && Settings->GetHighContrastInterface());
        Text_Label->SetColorAndOpacity(bBright ? Style.Ink : Style.InkSubtle);
    }
    if (Text_Value) {
        const bool bPressed = (Btn_Value && Btn_Value->IsPressed()) || (Btn_Switch && Btn_Switch->IsPressed());
        const bool bInspecting = bRowFocused || bHovered || !bEnabled;
        Text_Value->SetColorAndOpacity(bPressed || bInspecting ? Style.Ink : Style.InkSubtle);
    }
    PaintControl(Img_FocusBar, nullptr, 0.f, bEnabled);
    if (TrackBox) {
        if (!DragPointer) PositionKnob(GetNormalisedValue(), bEnabled);
    } else if (Btn_Switch) {
        PaintControl(Img_Track, Btn_Switch, GetOptionIndex() > 0, bEnabled);
    } else if (Btn_Left || Btn_Right) {
        const int32 Index = GetOptionIndex();
        const int32 Count = Draft->GetAvailableOptions(Definition).Num();
        PaintControl(OptionFace, Btn_Value, Definition.SourceName == UMythicUserSettings::FocusColourKey(), bEnabled);
        PaintControl(Img_Left, Btn_Left, 0.f, bEnabled && Index > 0);
        PaintControl(Img_Right, Btn_Right, 1.f, bEnabled && Index + 1 < Count);
    }
}

void UMythicSettingRowBase::ApplyFocusVisuals(bool bFocused) {
    if (bFocused && !bRowFocused) FocusTime = float(FPlatformTime::Seconds() - GStartTime);
    bRowFocused = bFocused;
    if (Img_FocusBar) {
        UMythicUIManagerSubsystem::Transition(Img_FocusBar,
            bFocused ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    RefreshControl();
}

void UMythicSettingRowBase::Nudge(int32 Delta, int32 Repeats) {
    if (!IsAvailable() || (Screen.IsValid() && Screen->IsTurningPage())) return;
    switch (Definition.Control) {
        case EMythicSettingControl::Slider: {
            const float Current = ReadNumber();
            const float Next = Definition.StepValue(Current, Delta, Repeats);
            if (!FMath::IsNearlyEqual(Next, Current)) {
                WriteNumber(Next);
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
            if (PickerClass && Count >= ListThreshold) {
                auto *Picker = UCommonUIExtensions::PushContentToLayer_ForPlayer(GetOwningLocalPlayer(), UI_LAYER_MODAL, PickerClass);
                if (auto *List = Cast<UMythicValuePicker>(Picker)) {
                    List->Present(*this);
                    return;
                }
            }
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

void UMythicSettingRowBase::StackForPreview() {
    if (!FieldLayout) return;
    FieldLayout->SetOrientation(Orient_Vertical);
    for (UWidget *Field : FieldLayout->GetAllChildren()) {
        auto *LayoutSlot = CastChecked<UStackBoxSlot>(Field->Slot);
        LayoutSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        LayoutSlot->SetHorizontalAlignment(HAlign_Fill);
    }
}

void UMythicSettingRowBase::SetDefinition(const FMythicSettingDefinition &InDefinition,
                                          UMythicSettingsScreenBase *InScreen, UMythicSettingAccess *InDraft) {
    Local.Reset();
    OnLocalFocus.Unbind();
    CanFollowPointer.Unbind();
    Draft = InDraft;
    Definition = InDefinition;
    if (FieldMark) {
        UMythicUIManagerSubsystem::CancelTransition(FieldMark);
        FieldMark->SetVisibility(ESlateVisibility::Collapsed);
        if (Definition.Symbol.GetResourceObject()) FieldMark->SetBrush(Definition.Symbol);
    }
    Screen = InScreen;
    PushToWidgets();
    OnDefinitionSet();
}

void UMythicSettingRowBase::SetLocalSlider(const FMythicSettingDefinition& Field, float Value, float Original,
                                           FMythicNumberSample Changed) {
    check(Field.Control == EMythicSettingControl::Slider);
    if (DragPointer) EndDrag();
    Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(GetOwningLocalPlayer());
    Screen.Reset();
    Definition = Field;
    Local.Emplace(FLocalNumber{Value, Original, MoveTemp(Changed)});
    PushToWidgets();
    OnDefinitionSet();
}

float UMythicSettingRowBase::ReadNumber() const {
    return Local ? Local->Value : Draft->ReadValue(Definition);
}

void UMythicSettingRowBase::WriteNumber(float Value) {
    if (Local) {
        Local->Value = Value;
        Local->Sample.ExecuteIfBound(Value, true);
    } else {
        Draft->WriteValue(Definition, Value);
    }
}

FText UMythicSettingRowBase::GetValueText() const {
    if (Local) return UMythicSettingAccess::FormatNumber(Definition, Local->Value);
    if (!Draft) return FText::GetEmpty();
    if (Draft->IsPartySuspended(Definition)) return NSLOCTEXT("Mythic", "PartyPaused", "Paused");
    return Draft->GetDisplayText(Definition);
}

float UMythicSettingRowBase::GetNormalisedValue() const {
    if (Local) return Definition.SliderPosition(Local->Value);
    if (!Draft) return 0.f;
    return Definition.SliderPosition(Draft->ReadValue(Definition));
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
    if (Local) return GetIsEnabled() && Local->Sample.IsBound();
    return Draft && Draft->IsSettingAvailable(Definition) && !Draft->IsPartySuspended(Definition);
}

bool UMythicSettingRowBase::IsChangedFromDefault() const {
    if (Local) return !FMath::IsNearlyEqual(Local->Value, Definition.DefaultValue);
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
    const float Value = Definition.SliderValue(Normalised);
    if (FMath::IsNearlyEqual(ReadNumber(), Value)) {
        PushToWidgets();
        return;
    }
    WriteNumber(Value);
    NotifyChanged();
}

void UMythicSettingRowBase::ResetToDefault() {
    if (!IsAvailable()) return;
    if (Local) WriteNumber(Definition.DefaultValue);
    else Draft->StageDefault(Definition);
    NotifyChanged();
}

void UMythicSettingRowBase::NotifyChanged() {
    ActivationTime = float(FPlatformTime::Seconds() - GStartTime);
    const auto Sound = Definition.Control == EMythicSettingControl::Toggle
        ? (GetOptionIndex() > 0 ? EMythicInterfaceSound::Fasten : EMythicInterfaceSound::Release)
        : EMythicInterfaceSound::Adjust;
    if (!DragPointer && !AuditionChannel(*this, Definition.SourceName)) {
        UMythicInterfaceAudioSubsystem::Respond(this, Sound);
    }
    PushToWidgets();
    if (UMythicSettingsScreenBase *Owner = Screen.Get()) {
        Owner->MarkPendingApply();
        Owner->SetFocusedRow(Definition);
    } else {
        OnAdjustment.ExecuteIfBound();
    }
    OnValueChanged();
}
