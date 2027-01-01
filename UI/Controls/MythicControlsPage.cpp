#include "MythicControlsPage.h"
#include "UI/Controls/MythicModalInputProcessor.h"
#include "UI/Controls/MythicUIActionRouter.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "CommonActionWidget.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicControlUserSettings.h"
#include "EnhancedInputSubsystems.h"
#include "CommonInputSubsystem.h"
#include "CommonTextBlock.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/Widgets/MythicListEntry.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "Components/VerticalBox.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "UI/MythicUIStyle.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/Controls/MythicGameplayWheel.h"
#include "UI/Widgets/MythicIllustration.h"

namespace {
bool OpensThroughGear(EMythicControl Control, bool bPad) {
    return bPad && (Control == EMythicControl::WorldMap || Control == EMythicControl::Journal);
}

FText ControlGroup(EMythicControl C) {
    if (C<=EMythicControl::MoveRight || C==EMythicControl::Jump || C==EMythicControl::Dash || C==EMythicControl::Crouch) return NSLOCTEXT("Mythic","ControlsMovement","Movement");
    if (C == EMythicControl::Heal || C == EMythicControl::Ping || C == EMythicControl::Interact ||
        C == EMythicControl::Whistle) return NSLOCTEXT("Mythic", "FieldActions", "Field");
    if (C<=EMythicControl::SkillT || C==EMythicControl::LockTarget) return NSLOCTEXT("Mythic","ControlsCombat","Combat");
    if (C == EMythicControl::Inspect || C == EMythicControl::CameraMode || C == EMythicControl::ShowHUD) return NSLOCTEXT("Mythic","ControlsCamera","Camera");
    return NSLOCTEXT("Mythic","ControlsMenus","Menus");
}
}

void UMythicBindingRow::SetHeading(const FText &Name) {
    GroupName->SetText(Name);
    ActionPrint->SetVisibility(ESlateVisibility::Collapsed);
    ActionName->SetVisibility(ESlateVisibility::Collapsed);
    Keyboard->SetVisibility(ESlateVisibility::Collapsed);
    Gamepad->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicBindingRow::SetAction(const FMythicControlBinding &Binding, const FSlateBrush *Art) {
    Control = Binding.Control;
    ActionName->SetText(Binding.Label);
    GroupName->SetVisibility(ESlateVisibility::Collapsed);
    if (!Art) {
        ActionPrint->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    auto Print = *Art;
    Print.SetImageSize(ActionPrint->GetBrush().GetImageSize());
    ActionPrint->SetBrush(Print);
    switch (Control) {
    case EMythicControl::MoveForward: ActionPrint->SetRenderTransformAngle(-90.f); break;
    case EMythicControl::MoveBackward: ActionPrint->SetRenderTransformAngle(90.f); break;
    case EMythicControl::MoveLeft: ActionPrint->SetRenderTransformAngle(180.f); break;
    default: break;
    }
}

UMythicControlsPage::UMythicControlsPage(const FObjectInitializer &Initializer) : Super(Initializer) {
    SetIsFocusable(true);
    // A stale Slate focus path would bypass the current device on re-entry.
    bAutoRestoreFocus = false;
    InputConfig = EMythicWidgetInputMode::Menu;
    GameMouseCaptureMode = EMouseCaptureMode::NoCapture;
}

void UMythicControlsPage::NativeOnInitialized() { Super::NativeOnInitialized(); Build(); }
void UMythicControlsPage::InitializeControls(UMythicControlsComponent* Owner) {
    if (Controls.IsValid()) Controls->OnControlsChanged.Remove(Changed);
    Controls=Owner; Changed.Reset();
    if (Owner) Changed=Owner->OnControlsChanged.AddUObject(this,&ThisClass::Refresh);
    Build();
    BindSaveState();
    Refresh();
}
void UMythicControlsPage::NativeOnDeactivated() {
    CancelCaptureInternal(false);
    ClearSavedNote();
    Super::NativeOnDeactivated();
}

FReply UMythicControlsPage::NativeOnFocusReceived(const FGeometry &Geometry, const FFocusEvent &Event) {
    // Unreal can return focus to the recorder even after the window switch cancelled it.
    if (IsActivated() && !IsCapturing()) {
        if (auto *Target = NativeGetDesiredFocusTarget()) {
            if (const auto Button = Target->GetCachedWidget()) return FReply::Handled().SetUserFocus(Button.ToSharedRef());
        }
    }
    return Super::NativeOnFocusReceived(Geometry, Event);
}
void UMythicControlsPage::NativeDestruct() {
    CancelCaptureInternal(false);
    if (Controls.IsValid()) Controls->OnControlsChanged.Remove(Changed);
    Changed.Reset();
    if (ControlUserSettings.IsValid()) ControlUserSettings->OnSaveState.Remove(SaveStateChanged);
    SaveStateChanged.Reset();
    ControlUserSettings.Reset();
    Super::NativeDestruct();
}

void UMythicControlsPage::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    RowPool.ReleaseAllSlateResources();
}

void UMythicControlsPage::Build() {
    if (!BindingList || !RowClass || !Rows.IsEmpty()) return;
    ReadingScroll->SetVisibility(ESlateVisibility::Visible);
    BindingList->SetVisibility(ESlateVisibility::Visible);
    ReviewScroll->SetVisibility(ESlateVisibility::Collapsed);
    for (auto *List : {ReadingScroll.Get(), ReviewScroll.Get()}) {
        List->SetScrollWhenFocusChanges(EScrollWhenFocusChanges::AnimatedScroll);
        List->SetNavigationDestination(EDescendantScrollDestination::IntoView);
    }
    const auto &Bindings = GetDefault<UMythicControlsSettings>()->Bindings;
    for (const auto &Binding : Bindings) {
        if (!UMythicControlsSettings::IsAvailable(Binding.Control)) continue;
        const FText Group = ControlGroup(Binding.Control);
        if (!BindingSections.ContainsByPredicate([&](const FText &Other) { return Group.EqualTo(Other); })) BindingSections.Add(Group);
    }
    const auto AddRow = [this]() {
        auto *Row = RowPool.GetOrCreateInstance<UMythicBindingRow>(RowClass);
        BindingList->AddChild(Row);
        return Row;
    };
    for (const FText &Group : BindingSections) {
        UMythicBindingRow *Header = nullptr;
        if (!Rows.IsEmpty()) {
            Header = AddRow();
            Header->SetHeading(Group);
            Headings.Add(Header);
        }
        for (const auto &Binding : Bindings) {
            if (!UMythicControlsSettings::IsAvailable(Binding.Control) || !ControlGroup(Binding.Control).EqualTo(Group)) continue;
            auto *Row = AddRow();
            if (Header) {
                if (auto *Band = Cast<UMythicScrollRow>(Header->GetRootWidget())) Band->KeepWithNext(Row);
                Header = nullptr;
            }
            const auto *Road = UMythicGameplayWheel::RoadMark(Binding.Control);
            Row->SetAction(Binding, Road ? Road : ActionPrints.Find(Binding.Control));
            for (bool bPad : {false, true}) {
                UCommonButtonBase *Cell = Row->Cell(bPad);
                Cell->OnClicked().AddUObject(this, &ThisClass::BeginCapture, Binding.Control, bPad);
                Cell->OnFocusReceived().AddUObject(this, &ThisClass::PublishFocusHelp, Cell);
            }
            Rows.Add(Row);
        }
    }

    if (Confirm->Shortcut && Cancel->Shortcut) {
        FMythicActionRim::BindNavigation(*Confirm->Shortcut, *Cancel->Shortcut);
        Confirm->ShowShortcut();
        Cancel->ShowShortcut();
    }
    for (UCommonButtonBase *Command : {Confirm.Get(), Cancel.Get(), Reset.Get(), Retry.Get()}) {
        Command->OnFocusReceived().AddUObject(this, &ThisClass::PublishFocusHelp, Command);
    }
    Confirm->OnClicked().AddUObject(this, &ThisClass::ConfirmCapture);
    Cancel->OnClicked().AddUObject(this, &ThisClass::CancelCapture);
    Reset->OnClicked().AddUObject(this, &ThisClass::ResetAll);
    Retry->OnClicked().AddUObject(this, &ThisClass::RetrySave);
    FMythicUIStyle::SetCommand(Retry, NSLOCTEXT("Mythic", "RetryBindingsSave", "Retry save"));
    Retry->SetVisibility(ESlateVisibility::Collapsed);
}

bool UMythicControlsPage::UsingGamepad() const {
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    return Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad;
}

UWidget *UMythicControlsPage::FindBindingSection(const FText &Section) const {
    const bool bPad = UsingGamepad();
    UWidget *FirstVisible = nullptr;
    for (const auto &Row : Rows) {
        if (!ControlGroup(Row->Control).EqualTo(Section)) continue;
        auto *Cell = Row->Cell(bPad);
        if (!Cell->IsVisible()) continue;
        if (!Cell->GetLocked()) return Cell;
        if (!FirstVisible) FirstVisible = Cell;
    }
    return FirstVisible;
}

void UMythicControlsPage::AppendBindingTargets(TArray<UWidget *> &Targets) const {
    for (const auto &Row : Rows) {
        UWidget *Cell = Row->Cell(bLastPad);
        Targets.Add(Cell->IsVisible() ? Cell : Row->Cell(!bLastPad));
    }
    Targets.Add(Reset);
}

void UMythicControlsPage::ShowDeviceLegend(bool bReadingBindings) {
    UMythicUIManagerSubsystem::Transition(DeviceLegend, bReadingBindings && !IsCapturing()
        ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

FText UMythicControlsPage::CurrentBindingSection() const {
    const auto Control = SelectedControl();
    return Control != EMythicControl::Count ? ControlGroup(Control) : FText::GetEmpty();
}

UMythicBindingKey *UMythicControlsPage::FindRowButton(EMythicControl C, bool bPad) const {
    for (const auto &Row : Rows) if (Row->Control == C) return Row->Cell(bPad);
    return nullptr;
}

void UMythicControlsPage::SetRailFocus(UWidget *Rail, UWidget *NextSetting) {
    FollowingSetting = NextSetting;
    if (NextSetting) NextSetting->SetNavigationRuleExplicit(EUINavigation::Up, Reset);

    for (bool bPad : {false, true}) {
        UWidget *Previous = nullptr;
        for (const auto &Row : Rows) {
            auto *Cell = Row->Cell(bPad);
            if (!Cell->IsVisible()) continue;
            auto *Other = Row->Cell(!bPad);
            if (bPad && Other->IsVisible()) Cell->SetNavigationRuleExplicit(EUINavigation::Left, Other);
            else if (Rail) Cell->SetNavigationRuleExplicit(EUINavigation::Left, Rail);
            if (Previous) {
                Previous->SetNavigationRuleExplicit(EUINavigation::Down, Cell);
                Cell->SetNavigationRuleExplicit(EUINavigation::Up, Previous);
            } else {
                Cell->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Stop);
            }
            Previous = Cell;
        }
        if (Previous) Previous->SetNavigationRuleExplicit(EUINavigation::Down, Reset);
    }
    RefreshFooterNavigation();
}

void UMythicControlsPage::RefreshFooterNavigation() {
    TArray<UCommonButtonBase*> Enabled;
    for (auto* Button:{Confirm.Get(),Cancel.Get(),Reset.Get(),Retry.Get()}) {
        if (!Button) continue;
        for (const auto Direction:{EUINavigation::Left,EUINavigation::Right,EUINavigation::Up,EUINavigation::Down})
            Button->SetNavigationRuleBase(Direction,EUINavigationRule::Stop);
        const bool bDecision = Button == Confirm || Button == Cancel;
        if (bDecision == IsCapturing() && Button->GetIsEnabled() && Button->IsVisible()) Enabled.Add(Button);
    }
    for (int32 Index=0;Index<Enabled.Num();++Index) {
        auto* Button=Enabled[Index];
        if (Button == Retry && LastKey.IsValid()) {
            Button->SetNavigationRuleExplicit(EUINavigation::Left, LastKey.Get());
            Button->SetNavigationRuleExplicit(EUINavigation::Up, LastKey.Get());
            continue;
        }
        if (Index>0) Button->SetNavigationRuleExplicit(EUINavigation::Left,Enabled[Index-1]);
        if (Index+1<Enabled.Num()) Button->SetNavigationRuleExplicit(EUINavigation::Right,Enabled[Index+1]);
        if (!IsCapturing() && !Rows.IsEmpty()) {
            for (int32 Row = Rows.Num() - 1; Row >= 0; --Row) {
                auto *Cell = Rows[Row]->Cell(bLastPad);
                if (!Cell->IsVisible() || !Cell->GetIsEnabled()) continue;
                Button->SetNavigationRuleExplicit(EUINavigation::Up, Cell);
                break;
            }
            if (Button==Reset && FollowingSetting.IsValid()) Button->SetNavigationRuleExplicit(EUINavigation::Down,FollowingSetting.Get());
        }
    }
}

void UMythicControlsPage::PublishFocusHelp(UCommonButtonBase* Button) {
    if (!IsActivated() && !Button) return;
    auto* Player=GetOwningPlayer();
    if (Button && (!Player || !Button->GetIsEnabled() ||
        (!Button->HasUserFocus(Player) && !Button->HasUserFocusedDescendants(Player)))) return;
    const auto *Settings = GetDefault<UMythicControlsSettings>();
    const auto *Previous = LastCommand.IsValid() ? LastCommand.Get() : LastKey.Get();
    if (!Button || Button != Previous) ClearSavedNote();
    bKeySelected = false;
    if (!Button) {
        if (IsCapturing()) {
            const auto Device = bCaptureGamepad ? NSLOCTEXT("Mythic", "PadDevice", "Controller")
                                               : NSLOCTEXT("Mythic", "KeyDevice", "Keyboard and mouse");
            OnFocusHelp.Broadcast(Device, FText::GetEmpty());
        }
        return;
    }
    for (const auto &Row : Rows) {
        if (Button != Row->Keyboard && Button != Row->Gamepad) continue;
        bSelectedWithGamepad = UsingGamepad();
        bLastPad = Button == Row->Gamepad;
        LastCommand.Reset();
        LastKey = Row->Cell(bLastPad);
        bKeySelected = true;
        RefreshFooterNavigation();
        const auto *Binding = Settings->Find(Row->Control);
        const auto Title = Binding ? Binding->Label : Row->ActionName->GetText();
        const FText Section = ControlGroup(Row->Control);
        for (const auto &Header : Headings) {
            if (!Header.IsValid()) continue;
            auto *Name = Header->GroupName.Get();
            const bool bCurrent = Name->GetText().EqualTo(Section);
            if (auto *Band = Cast<UMythicScrollRow>(Header->GetRootWidget())) {
                // Preserve the measured gap while the section rail carries the name.
                if (bCurrent && Name->IsVisible()) Band->SetMinDesiredHeight(Band->GetDesiredSize().Y);
                else if (!bCurrent) Band->ClearMinDesiredHeight();
            }
            UMythicUIManagerSubsystem::Transition(Name, bCurrent
                ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
        }
        if (!Settings->CanAssign(Row->Control, bLastPad)) {
            if (OpensThroughGear(Row->Control, bLastPad)) {
                const bool bBound = Controls.IsValid() && Controls->GetEffectiveKey(EMythicControl::CharacterMenu, true).IsValid();
                OnFocusHelp.Broadcast(Title, bBound
                    ? FText::Format(NSLOCTEXT("Mythic", "ReachThroughGear", "Open Gear, then switch tabs to {0}."), Title)
                    : NSLOCTEXT("Mythic", "RestoreGear", "Assign a controller button to Gear to reach this tab."));
                return;
            }
            const auto Help = UMythicGameplayWheel::RoadMark(Row->Control)
                ? NSLOCTEXT("Mythic", "RoadBinding", "Aim the right stick on Road. Change the button under Inspect.")
                : NSLOCTEXT("Mythic", "StickBinding", "Movement follows the stick. Its directions are fixed.");
            OnFocusHelp.Broadcast(Title, Help);
            return;
        }
        FText Current = Controls.IsValid() ? Controls->GetBindingLabel(Row->Control, bLastPad) : FText::GetEmpty();
        if (Current.IsEmpty()) Current = NSLOCTEXT("Mythic", "NotAssigned", "No key assigned");
        const auto Pattern = bLastPad ? NSLOCTEXT("Mythic", "PadBinding", "{0} on the controller. Choose a button to change it.")
                                      : NSLOCTEXT("Mythic", "KeyBinding", "{0}. Choose a key or mouse button to change it.");
        OnFocusHelp.Broadcast(Title, FText::Format(Pattern, Current));
        return;
    }
    if (Button == Reset || Button == Retry) LastCommand = Button;
    if (Button == Reset) {
        LastKey.Reset();
        RefreshFooterNavigation();
    }
    if (Button==Reset) OnFocusHelp.Broadcast(NSLOCTEXT("Mythic","BindReset","Reset mappings"),
        NSLOCTEXT("Mythic","ControlsResetFocusHelp","Restore all keyboard and controller bindings to their defaults."));
    else if (Button==Retry) OnFocusHelp.Broadcast(NSLOCTEXT("Mythic","RetryBindingsSave","Retry save"),
        NSLOCTEXT("Mythic","ControlsRetryFocusHelp","Try saving your current bindings again."));
    else if (Button == Confirm && !ReviewIssue.IsEmpty()) {
        OnFocusHelp.Broadcast(NSLOCTEXT("Mythic", "BindTryAgain", "Try again"),
            NSLOCTEXT("Mythic", "ChooseAnother", "Choose a different binding. No changes have been made."));
    }
    else if (Button == Confirm) {
        const auto *Other = Settings->Find(Conflict);
        if (Other) {
            OnFocusHelp.Broadcast(NSLOCTEXT("Mythic", "ReviewSwap", "Swap"),
                FText::Format(NSLOCTEXT("Mythic", "SwapResult", "{0} will use\u00a0{1}."), Other->Label,
                    Controls->DescribeKey(Original)));
        } else {
            OnFocusHelp.Broadcast(NSLOCTEXT("Mythic", "ReviewApply", "Apply"),
                                  NSLOCTEXT("Mythic", "BindingTakesEffect", "This change takes effect immediately."));
        }
    }
    else if (Button==Cancel) OnFocusHelp.Broadcast(NSLOCTEXT("Mythic","BindCancel","Cancel"),
        NSLOCTEXT("Mythic","ControlsCancelFocusHelp","Discard the pending binding change and return to the selected action."));

}

void UMythicControlsPage::BindSaveState() {
    if (ControlUserSettings.IsValid()) ControlUserSettings->OnSaveState.Remove(SaveStateChanged);
    SaveStateChanged.Reset(); ControlUserSettings.Reset(); bObservedSaveSuccess=false;
    if (const auto* LP=GetOwningLocalPlayer()) if (const auto* Subsystem=LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
        ControlUserSettings=Cast<UMythicControlUserSettings>(Subsystem->GetUserSettings());
    if (ControlUserSettings.IsValid()) SaveStateChanged=ControlUserSettings->OnSaveState.AddUObject(this,&ThisClass::HandleSaveState);
    RefreshSaveState();
}
void UMythicControlsPage::HandleSaveState(bool bSaving,bool bSuccess) {
    bObservedSaveSuccess = !bSaving && bSuccess && IsActivated();
    RefreshSaveState();
}

void UMythicControlsPage::ClearSavedNote() {
    if (!bObservedSaveSuccess) return;
    bObservedSaveSuccess = false;
    SaveStatus = FText::GetEmpty();
}
void UMythicControlsPage::RefreshSaveState() {
    if (!Retry) return;
    const bool Saving=ControlUserSettings.IsValid() && ControlUserSettings->IsSaving();
    const bool Failed=ControlUserSettings.IsValid() && ControlUserSettings->DidSaveFail();
    SaveStatus = Saving ? NSLOCTEXT("Mythic","BindingsSaving","Saving bindings…"):
        Failed ? NSLOCTEXT("Mythic","BindingsSaveFailed","Bindings apply now, but could not be saved. Retry saving."):
        bObservedSaveSuccess ? NSLOCTEXT("Mythic","BindingsSaved","Bindings saved."):FText::GetEmpty();
    const bool bRetry = Failed && !Saving && !IsCapturing();
    Retry->SetIsEnabled(bRetry);
    UMythicUIManagerSubsystem::Transition(Retry, bRetry ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    for (const auto &Row : Rows) {
        auto *Right = Row->Keyboard.Get();
        if (Row->Gamepad->IsVisible()) {
            Right->SetNavigationRuleExplicit(EUINavigation::Right, Row->Gamepad);
            Right = Row->Gamepad;
        }
        if (bRetry) Right->SetNavigationRuleExplicit(EUINavigation::Right, Retry);
        else Right->SetNavigationRuleBase(EUINavigation::Right, EUINavigationRule::Stop);
    }
    RefreshFooterNavigation();
    OnSaveNoteChanged.ExecuteIfBound();
}
void UMythicControlsPage::RetrySave() {
    if (!ControlUserSettings.IsValid() || ControlUserSettings->IsSaving() || IsCapturing()) return;
    // Starting the save removes Retry from the focus path.
    if (LastKey.IsValid()) ReturnToKey();
    else Reset->SetUserFocus(GetOwningPlayer());
    ControlUserSettings->AsyncSaveSettings();
}

void UMythicControlsPage::Refresh() {
    const auto *Settings = GetDefault<UMythicControlsSettings>();
    const auto *Owner = Controls.Get();
    const auto *Profile = ControlUserSettings.Get();
    for (const auto &Row : Rows) {
        for (bool bPad : {false, true}) {
            const bool bAssignable = Settings->CanAssign(Row->Control, bPad);
            const bool bViaGear = !bAssignable && OpensThroughGear(Row->Control, bPad);
            FKey Direction;
            const bool bRoad = !bAssignable && bPad && UMythicGameplayWheel::RoadMark(Row->Control, &Direction);
            FKey Key;
            if (bAssignable && Owner) Key = Owner->GetEffectiveKey(Row->Control, bPad);
            else if (bViaGear && Owner) Key = Owner->GetEffectiveKey(EMythicControl::CharacterMenu, true);
            else if (bRoad && Owner) Key = Owner->GetEffectiveKey(EMythicControl::Inspect, true);
            else if (bPad && Profile) Key = Settings->GetStickDirection(Row->Control, Profile->GetActiveKeyProfileId());

            auto *Cell = Row->Cell(bPad);
            if (Direction.IsValid()) Cell->Turn->ShowKey(Row->Control, true, Direction);
            Cell->Turn->SetVisibility(Direction.IsValid() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
            Cell->SetVisibility(bAssignable || bViaGear || Key.IsValid() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
            Cell->ViaGear->SetVisibility(bViaGear ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
            Cell->KeyMark->SetVisibility(bViaGear && !Key.IsValid() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
            Cell->FixedMark->SetVisibility(!bAssignable && !bRoad && !bViaGear ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
            Cell->SetIsEnabled(Owner != nullptr);
            Cell->SetIsLocked(!bAssignable);
            Cell->KeyMark->ShowKey(Row->Control, bPad, Key);
            Cell->KeyMark->SetGesture(bRoad, false);
        }
    }
    FMythicUIStyle::SetCommand(Reset, NSLOCTEXT("Mythic", "BindReset", "Reset mappings"), Owner && !IsCapturing());
    RefreshSaveState();
    if (IsCapturing()) UpdateReview();
}

void UMythicControlsPage::ShowReview(bool bReview) {
    if (bReview) {
        ReviewScroll->ScrollToStart();
        PadDevice->SetVisibility(bCaptureGamepad ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
        KeysDevice->SetVisibility(bCaptureGamepad ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    }
    UMythicUIManagerSubsystem::Transition(ReadingScroll, bReview ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    UMythicUIManagerSubsystem::Transition(ReviewScroll, bReview ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    OnCaptureStateChanged.Broadcast(bReview);
}

void UMythicControlsPage::RefreshCancelHint() {
    if (!IsCapturing() || !Cancel->Shortcut) return;
    // Escape cancels immediately. A short Back press is still available for a controller assignment.
    const bool bSustained = bCaptureGamepad && UsingGamepad() && !Candidate.IsValid();
    FMythicActionRim::SetGesture(*Cancel->Shortcut, bSustained);
}

void UMythicControlsPage::UpdateReview() {
    if (!Controls.IsValid() || !IsCapturing()) return;
    const auto *Settings = GetDefault<UMythicControlsSettings>();
    const auto *Other = Settings->Find(Conflict);
    const bool bReady = IsCaptureReviewReady();
    const bool bReleased = CaptureConsumedDowns.IsEmpty() && !bCancelCaptureQueued;
    RefreshCancelHint();
    if (const auto *Action = Settings->Find(CaptureControl)) ReviewTitle->SetText(Action->Label);
    CurrentKey->ShowKey(CaptureControl, bCaptureGamepad, Original);
    ProposedKey->ShowKey(CaptureControl, bCaptureGamepad, Candidate);
    UMythicUIManagerSubsystem::Transition(ProposedKey, Candidate.IsValid() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::Transition(Waiting, Candidate.IsValid() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);

    FText Message;
    if (bCancelCaptureQueued) Message = NSLOCTEXT("Mythic", "ReleaseToLeave", "Release to cancel.");
    else if (!ReviewIssue.IsEmpty()) Message = ReviewIssue;
    else if (!Candidate.IsValid()) Message = bCaptureGamepad ? NSLOCTEXT("Mythic", "AwaitPad", "Press a controller button.")
        : NSLOCTEXT("Mythic", "AwaitKey", "Press a key or mouse button.");
    else if (!bReady) Message = NSLOCTEXT("Mythic", "AwaitRelease", "Release to review.");
    else if (Other) Message = FText::Format(NSLOCTEXT("Mythic", "SwitchWith", "Swap with {0}?"), Other->Label);
    else Message = NSLOCTEXT("Mythic", "UseNewKey", "Use this binding?");
    Status->SetText(Message);

    const FText Primary = !ReviewIssue.IsEmpty() ? NSLOCTEXT("Mythic", "BindTryAgain", "Try again")
        : Other ? NSLOCTEXT("Mythic", "ReviewSwap", "Swap") : NSLOCTEXT("Mythic", "ReviewApply", "Apply");
    FMythicUIStyle::SetCommand(Confirm, Candidate.IsValid() ? Primary : FText::GetEmpty(), bReady);
    FMythicUIStyle::SetCommand(Cancel, NSLOCTEXT("Mythic", "BindCancel", "Cancel"), bReleased);
    RefreshFooterNavigation();
}

void UMythicControlsPage::BeginCapture(EMythicControl C, bool Pad) {
    if (!Controls.IsValid() || IsCapturing() || !GetDefault<UMythicControlsSettings>()->CanAssign(C, Pad)) return;
    Controls->CancelHeldInput();
    CaptureControl = C;
    bCaptureGamepad = Pad;
    Original = Controls->GetEffectiveKey(C, Pad);
    Candidate = EKeys::Invalid;
    Conflict = EMythicControl::Count;
    bCandidateReleased = false;
    ReviewIssue = FText::GetEmpty();
    LastCommand.Reset();
    bSelectedWithGamepad = UsingGamepad();
    bLastPad = Pad;
    LastKey = FindRowButton(C, Pad);

    IgnoreUntilRelease.Reset();
    TArray<FKey> Keys;
    EKeys::GetAllKeys(Keys);
    if (auto *PC = GetOwningPlayer()) {
        for (const FKey &Key : Keys) if (PC->IsInputKeyDown(Key)) IgnoreUntilRelease.Add(Key);
    }
    ShowReview(true);
    Refresh();
    PublishFocusHelp(nullptr);
    SetUserFocus(GetOwningPlayer());
    if (!StartCaptureInput()) {
        CancelCaptureInternal(true);
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        OnFocusHelp.Broadcast(NSLOCTEXT("Mythic", "RecordingStopped", "Recording stopped"),
            NSLOCTEXT("Mythic", "FocusToRetry", "Focus Controls and choose the key again."));
    }
}
bool UMythicControlsPage::StartCaptureInput() {
    StopCaptureInput();
    const TWeakObjectPtr<UMythicControlsPage> Weak(this);
    FMythicModalInputProcessor::FRoutes Routes;
    Routes.Key=[Weak](FKey Key,EInputEvent Event,bool Repeat) {
        auto* Self=Weak.Get(); return Self && Self->CaptureEvent(Key,Event,Repeat).IsEventHandled();
    };
    Routes.MouseButton=[Weak](const FPointerEvent& Event,EInputEvent Input) {
        auto* Self=Weak.Get(); return Self && Self->CapturePointerEvent(Event,Input).IsEventHandled();
    };
    Routes.Analog=[Weak](const FAnalogInputEvent&) {
        auto* Self=Weak.Get(); return Self && Self->IsCapturing() && !Self->IsCaptureReviewReady();
    };
    Routes.WhileFocused = [Weak]() {
        if (auto *Self = Weak.Get()) Self->UpdateCancelGesture();
    };
    Routes.FocusLost=[Weak]() { if (auto* Self=Weak.Get()) Self->CancelCaptureInternal(false); };
    CaptureProcessor=MakeShared<FMythicModalInputProcessor>(this,MoveTemp(Routes));
    return CaptureProcessor->Start();
}
void UMythicControlsPage::UpdateCancelGesture() {
    if (!PendingBack.IsValid() || bCancelCaptureQueued) return;
    const float Progress = FMath::Clamp(float(FPlatformTime::Seconds() - BackPressedAt) / CancelSeconds, 0.f, 1.f);
    if (Cancel->Shortcut) FMythicActionRim::Fill(*Cancel->Shortcut, *Cancel, Progress, CancelSeconds);
    if (Progress >= 1.f) CancelCapture();
}

void UMythicControlsPage::ResetCancelGesture() {
    if (!PendingBack.IsValid()) return;
    PendingBack = EKeys::Invalid;
    if (Cancel && Cancel->Shortcut) FMythicActionRim::Fill(*Cancel->Shortcut, *Cancel, 0.f, CancelSeconds);
}

void UMythicControlsPage::StopCaptureInput() {
    ResetCancelGesture();
    auto Previous=MoveTemp(CaptureProcessor); CaptureProcessor.Reset();
    if (Previous) Previous->KeepOwnedReleases(MoveTemp(CaptureConsumedDowns));
    PassthroughCaptureMouse.Reset(); CaptureConsumedDowns.Reset();
}
FReply UMythicControlsPage::CapturePointerEvent(const FPointerEvent& Event,EInputEvent Input) {
    const FKey Key=Event.GetEffectingButton();
    if (Input==IE_Released && PassthroughCaptureMouse.Remove(Key)>0) return FReply::Unhandled();
    // Cancel needs its own click while every other mouse press is a possible binding.
    const auto Over=[&](const UCommonButtonBase* Button) {
        return Button && Button->GetIsEnabled() && Button->IsVisible()
            && Button->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition());
    };
    if (Input == IE_Pressed && Key == EKeys::LeftMouseButton && !IsCaptureReviewReady() && Over(Cancel)) {
        PassthroughCaptureMouse.Add(Key); return FReply::Unhandled();
    }
    return CaptureEvent(Key,Input);
}
void UMythicControlsPage::CaptureKey(FKey Key) {
    if (!Controls.IsValid() || !IsCapturing() || Key.IsGamepadKey() != bCaptureGamepad || Key.IsAnalog()) return;
    Candidate = Key;
    bCandidateReleased = false;
    ReviewIssue = Controls->ReviewBinding(CaptureControl, bCaptureGamepad, Candidate, Conflict);
    UMythicInterfaceAudioSubsystem::Respond(this, ReviewIssue.IsEmpty() ? EMythicInterfaceSound::Change : EMythicInterfaceSound::Denied);
    UpdateReview();
}

void UMythicControlsPage::ConfirmCapture() {
    if (!Controls.IsValid() || !IsCaptureReviewReady() || !IsCapturing()) return;
    if (!ReviewIssue.IsEmpty()) {
        ReviewIssue = FText::GetEmpty();
        Candidate = EKeys::Invalid;
        Conflict = EMythicControl::Count;
        bCandidateReleased = false;
        UpdateReview();
        PublishFocusHelp(nullptr);
        SetUserFocus(GetOwningPlayer());
        return;
    }
    if (Controls->GetEffectiveKey(CaptureControl, bCaptureGamepad) != Original ||
        (Conflict != EMythicControl::Count && Controls->GetEffectiveKey(Conflict, bCaptureGamepad) != Candidate)) {
        CancelCapture();
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        OnFocusHelp.Broadcast(NSLOCTEXT("Mythic", "KeyUnchanged", "Binding unchanged"),
            NSLOCTEXT("Controls", "SwapChanged", "The binding changed. Choose the key again."));
        return;
    }
    const bool bApplied = Conflict == EMythicControl::Count
        ? Controls->RemapControl(CaptureControl, bCaptureGamepad, Candidate, ReviewIssue)
        : Controls->SwapControls(CaptureControl, Conflict, bCaptureGamepad, ReviewIssue);
    if (bApplied) {
        CancelCapture();
    } else {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        UpdateReview();
        PublishFocusHelp(Confirm);
    }
}

EMythicControl UMythicControlsPage::SelectedControl() const {
    if (bKeySelected && LastKey.IsValid() && !IsCapturing()) {
        for (const auto &Row : Rows) if (Row->Cell(bLastPad) == LastKey.Get()) return Row->Control;
    }
    return EMythicControl::Count;
}

bool UMythicControlsPage::CanClearKey() const {
    const auto C = SelectedControl();
    if (!Controls.IsValid() || !Controls->GetEffectiveKey(C, bLastPad).IsValid()) return false;
    EMythicControl Other;
    return Controls->ReviewBinding(C, bLastPad, EKeys::Invalid, Other).IsEmpty();
}

bool UMythicControlsPage::CanRestoreKey() const {
    const auto C = SelectedControl();
    const auto *Binding = GetDefault<UMythicControlsSettings>()->Find(C);
    if (!Binding || !Controls.IsValid()) return false;
    const auto &Key = bLastPad ? Binding->Gamepad : Binding->Keyboard;
    return Key.IsValid() && Key != Controls->GetEffectiveKey(C, bLastPad);
}

void UMythicControlsPage::RestoreKey() {
    if (!CanRestoreKey()) return;
    const auto C = SelectedControl();
    const auto *Binding = GetDefault<UMythicControlsSettings>()->Find(C);
    const FKey Key = bLastPad ? Binding->Gamepad : Binding->Keyboard;
    BeginCapture(C, bLastPad);
    if (!IsCapturing()) return;
    CaptureKey(Key);
    bCandidateReleased = true;
    UpdateReview();
    Confirm->SetUserFocus(GetOwningPlayer());
}

void UMythicControlsPage::AskToClear() {
    if (!CanClearKey()) return;
    const auto C = SelectedControl();
    const bool bPad = bLastPad;
    const FKey Key = Controls->GetEffectiveKey(C, bPad);
    const auto *Binding = GetDefault<UMythicControlsSettings>()->Find(C);
    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer());
    if (!Prompt) {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
        return;
    }
    Prompt->Ask(FText::Format(NSLOCTEXT("Mythic", "ClearKeyFor", "Clear {0}?"), Binding->Label),
        FText::Format(NSLOCTEXT("Mythic", "ClearKeyDetail", "Remove {0} from this action. Your other bindings will stay as they are."),
            Controls->DescribeKey(Key)),
        NSLOCTEXT("Mythic", "BindClear", "Clear"), NSLOCTEXT("Mythic", "KeepKey", "Keep"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this, C, bPad, Key](EMythicPromptAnswer Answer) {
            if (!IsActivated() || !Controls.IsValid() || IsCapturing()) return;
            if (Answer == EMythicPromptAnswer::Confirmed && Controls->GetEffectiveKey(C, bPad) == Key) {
                FText Reason;
                if (!Controls->RemapControl(C, bPad, EKeys::Invalid, Reason)) {
                    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
                    OnFocusHelp.Broadcast(NSLOCTEXT("Mythic", "KeyUnchanged", "Binding unchanged"), Reason);
                    return;
                }
            }
            RequestRefreshFocus();
        }));
}

void UMythicControlsPage::CancelCapture() {
    if (IsCapturing() && !CaptureConsumedDowns.IsEmpty()) {
        bCancelCaptureQueued = true;
        UpdateReview();
        return;
    }
    CancelCaptureInternal(true);
}
void UMythicControlsPage::CancelCaptureInternal(bool bRestoreFocus) {
    StopCaptureInput(); bCancelCaptureQueued=false;
    if (!IsCapturing()) return;
    CaptureControl = EMythicControl::Count;
    Candidate = EKeys::Invalid;
    Conflict = EMythicControl::Count;
    IgnoreUntilRelease.Reset();
    ShowReview(false);
    Refresh();
    if (bRestoreFocus) ReturnToKey();
}

void UMythicControlsPage::ReturnToKey() {
    if (LastKey.IsValid() && IsActivated() && !IsCapturing()) LastKey->SetUserFocus(GetOwningPlayer());
}

void UMythicControlsPage::ResetAll() {
    if (IsCapturing() || !Controls.IsValid()) return;
    LastCommand = Reset;
    if (auto *Prompt = FMythicUIStyle::PushConfirmPrompt(GetOwningLocalPlayer())) {
        Prompt->Ask(NSLOCTEXT("Mythic", "ResetAllBindings", "Reset all bindings?"),
            NSLOCTEXT("Mythic", "ResetAllBindingsDetail", "Restore the original keyboard, mouse and controller bindings. Other settings will stay as they are."),
            NSLOCTEXT("Mythic", "ResetBindingsYes", "Reset all"), NSLOCTEXT("Mythic", "KeepBindings", "Keep bindings"),
            FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
                if (!IsActivated() || !Controls.IsValid() || IsCapturing()) return;
                if (Answer == EMythicPromptAnswer::Confirmed) Controls->ResetMappings();
                RequestRefreshFocus();
            }));
    } else {
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
    }
}
bool UMythicControlsPage::TryHandleNestedBackAction() { if (!IsCapturing()) return false; CancelCapture(); return true; }
UWidget* UMythicControlsPage::NativeGetDesiredFocusTarget() const {
    // A device switch requests focus before the first direction is processed.
    if (IsCapturing() && !IsCaptureReviewReady()) return const_cast<UMythicControlsPage*>(this);
    auto* Player=GetOwningPlayer();
    const auto IsCurrentFocus=[Player](const UCommonButtonBase* Button) {
        return Player && Button && Button->GetIsEnabled() && Button->IsVisible()
            && (Button->HasUserFocus(Player) || Button->HasUserFocusedDescendants(Player));
    };
    if (!IsCapturing()) {
        for (const auto &Row : Rows) {
            if (IsCurrentFocus(Row->Keyboard)) return Row->Keyboard;
            if (IsCurrentFocus(Row->Gamepad)) return Row->Gamepad;
        }
    }
    for (auto* Button:{Confirm.Get(),Cancel.Get(),Reset.Get(),Retry.Get()}) {
        if (IsCurrentFocus(Button)) return Button;
    }
    if (IsCapturing()) return Confirm ? static_cast<UWidget*>(Confirm.Get()):const_cast<UMythicControlsPage*>(this);
    if (LastCommand.IsValid()) return LastCommand->IsVisible() ? LastCommand.Get() : Reset.Get();
    const bool bPad = UsingGamepad();
    if (LastKey.IsValid()) {
        if (bPad == bSelectedWithGamepad && LastKey->IsVisible()) return LastKey.Get();
        for (const auto &Row : Rows) {
            if (Row->Cell(bLastPad) != LastKey.Get()) continue;
            auto *Cell = Row->Cell(bPad);
            if (Cell->IsVisible() && !Cell->GetLocked()) return Cell;
            if (auto *Entry = FindBindingSection(ControlGroup(Row->Control))) return Entry;
            break;
        }
    }
    for (const auto &Row : Rows) {
        auto *Cell = Row->Cell(bPad);
        if (Cell->IsVisible() && !Cell->GetLocked()) return Cell;
    }
    return Reset;

}
bool UMythicControlsPage::OwnsUser(int32 Index) const { const auto* LP=GetOwningLocalPlayer(); const auto User=LP ? LP->GetSlateUser():nullptr; return User && User->GetUserIndex()==Index; }
FReply UMythicControlsPage::CaptureEvent(FKey Key,EInputEvent Event,bool Repeat) {
    if (!IsCapturing()) return FReply::Unhandled();
    // Drain an owned press before allowing CommonUI to interpret review input. In particular an A-up
    // cannot synthesize a mouse release after its A-down was swallowed while a different key was held.
    if (CaptureConsumedDowns.Contains(Key)) {
        if (Event==IE_Released) {
            if (Key == PendingBack) {
                // Check wall time again on release in case a slow frame crossed the threshold.
                UpdateCancelGesture();
                ResetCancelGesture();
                if (!bCancelCaptureQueued) CaptureKey(Key);
            }
            CaptureConsumedDowns.Remove(Key); IgnoreUntilRelease.Remove(Key);
            if (Candidate==Key) bCandidateReleased=true;
            if (bCancelCaptureQueued && CaptureConsumedDowns.IsEmpty()) { CancelCaptureInternal(true); return FReply::Handled(); }
            UpdateReview();
            if (IsCaptureReviewReady() && Confirm) Confirm->SetUserFocus(GetOwningPlayer());
        }
        return FReply::Handled();
    }
    if (IsCaptureReviewReady()) return FReply::Unhandled();
    if (Event==IE_Released) { IgnoreUntilRelease.Remove(Key); return FReply::Handled(); }
    CaptureConsumedDowns.Add(Key);
    if (bCancelCaptureQueued || Repeat || IgnoreUntilRelease.Contains(Key)) return FReply::Handled();
    if (Key == EKeys::Escape || (!bCaptureGamepad && Key == EKeys::Gamepad_FaceButton_Right)) {
        CancelCapture();
        return FReply::Handled();
    }
    if (Candidate.IsValid() || PendingBack.IsValid()) return FReply::Handled();
    const auto *Router = ULocalPlayer::GetSubsystem<UMythicUIActionRouter>(GetOwningLocalPlayer());
    if (Key.IsGamepadKey() && (Router ? Router->IsBackKey(Key) : Key == EKeys::Gamepad_FaceButton_Right)) {
        if (!bCaptureGamepad) {
            CancelCapture();
            return FReply::Handled();
        }
        // A tap still binds Back.
        PendingBack = Key;
        BackPressedAt = FPlatformTime::Seconds();
    } else {
        CaptureKey(Key);
    }
    return FReply::Handled();
}
FReply UMythicControlsPage::NativeOnPreviewKeyDown(const FGeometry& G,const FKeyEvent& E) { if (CaptureProcessor) return Super::NativeOnPreviewKeyDown(G,E); const auto R=OwnsUser(E.GetUserIndex()) ? CaptureEvent(E.GetKey(),IE_Pressed,E.IsRepeat()):FReply::Unhandled(); return R.IsEventHandled() ? R:Super::NativeOnPreviewKeyDown(G,E); }
FReply UMythicControlsPage::NativeOnKeyUp(const FGeometry& G,const FKeyEvent& E) { if (CaptureProcessor) return Super::NativeOnKeyUp(G,E); const auto R=OwnsUser(E.GetUserIndex()) ? CaptureEvent(E.GetKey(),IE_Released):FReply::Unhandled(); return R.IsEventHandled() ? R:Super::NativeOnKeyUp(G,E); }
FReply UMythicControlsPage::NativeOnMouseButtonDown(const FGeometry& G,const FPointerEvent& E) { if (CaptureProcessor) return Super::NativeOnMouseButtonDown(G,E); const auto R=OwnsUser(E.GetUserIndex()) ? CaptureEvent(E.GetEffectingButton(),IE_Pressed):FReply::Unhandled(); return R.IsEventHandled() ? R:Super::NativeOnMouseButtonDown(G,E); }
FReply UMythicControlsPage::NativeOnMouseButtonUp(const FGeometry& G,const FPointerEvent& E) { if (CaptureProcessor) return Super::NativeOnMouseButtonUp(G,E); const auto R=OwnsUser(E.GetUserIndex()) ? CaptureEvent(E.GetEffectingButton(),IE_Released):FReply::Unhandled(); return R.IsEventHandled() ? R:Super::NativeOnMouseButtonUp(G,E); }
