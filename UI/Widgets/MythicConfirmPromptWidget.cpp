#include "UI/Widgets/MythicConfirmPromptWidget.h"

#include "CommonActionWidget.h"
#include "Components/VerticalBox.h"
#include "Components/SizeBox.h"
#include "Components/Image.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "CommonButtonBase.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "CommonLocalPlayer.h"
#include "PrimaryGameLayout.h"
#include "UI/MythicTags_UI.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "CommonTextBlock.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

void UMythicConfirmPromptWidget::Ask(const FText &Title, const FText &Body, const FText &Confirm, const FText &Decline,
                                     FMythicPromptAnswered Answered) {
    SetQuestion(Title, Body, Confirm, Decline);
    OnAnswered = MoveTemp(Answered);
}

void UMythicConfirmPromptWidget::AwaitSave(FText Title, FText Body, FText Stay, FMythicPromptAnswered Cancel) {
    if (bSaving && bAsking) return;
    bDeparting = false;
    bSaving = true;
    bAsking = true;
    OnAnswered = MoveTemp(Cancel);
    OnConfirm.Clear();
    ClearDeadline();
    auto *Panel = PromptWidth.Get();
    // Closing the window can start a save without a preceding question.
    if (!IsActivated() || ConfirmText.IsEmpty()) Panel->SetRenderOpacity(0.f);
    ConfirmText = FText();
    DeclineText = MoveTemp(Stay);
    UMythicUIManagerSubsystem::Transition(Panel, ESlateVisibility::Collapsed,
        FSimpleDelegate::CreateUObject(this, &ThisClass::ShowSave, MoveTemp(Title), MoveTemp(Body)));
}

void UMythicConfirmPromptWidget::ShowSave(FText Title, FText Body) {
    if (!bSaving || !bAsking) return;
    TitleTextWidget->SetText(Title);
    DescriptionTextWidget->SetText(Body);
    ShowButtons();
    UMythicUIManagerSubsystem::Transition(PromptWidth, ESlateVisibility::HitTestInvisible,
        FSimpleDelegate::CreateUObject(this, &ThisClass::OfferStay), 1.f, FMythicUIStyle::Get().RevealSeconds);
}

void UMythicConfirmPromptWidget::OfferStay() {
    PromptWidth->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    if (IsActivated()) RequestRefreshFocus();
}

void UMythicConfirmPromptWidget::CommitDeparture() {
    if (!bSaving && !IsActivated()) return;
    // A guest has no local checkpoint. Keep the prompt active over the menu on that path too.
    bDeparting = true;
    bAsking = false;
    OnAnswered.Unbind();
    // The shade would lose its width when the last button disappears.
    const float Width = MenuWash->GetCachedGeometry().GetLocalSize().X;
    MenuWash->SetMinDesiredWidth(FMath::Max(Width, PromptWidth->GetWidthOverride()));
    UMythicUIManagerSubsystem::Transition(PromptWidth, ESlateVisibility::Collapsed);
}

bool UMythicConfirmPromptWidget::NativeOnHandleBackAction() {
    if (bDeparting) return true;
    if (!bSaving) return Super::NativeOnHandleBackAction();
    Answer(EMythicPromptAnswer::Dismissed);
    return true;
}

void UMythicConfirmPromptWidget::AskChoices(const FText &Title, const FText &Body, const FText &Cancel,
                                            TArray<FMythicPromptChoice> Choices) {
    Ask(Title, Body, FText::GetEmpty(), Cancel);
    if (!ensure(ChoiceList && ChoiceClass && !Choices.IsEmpty())) return;
    UCommonButtonBase *Previous = nullptr;
    for (auto &Choice : Choices) {
        auto *Button = ChoicePool.GetOrCreateInstance<UMythicJourneyButton>(ChoiceClass);
        Button->SetChoice(Choice.Caption, Choice.Mark);
        if (!Button->OnClicked().IsBoundToObject(this)) {
            Button->OnClicked().AddUObject(this, &ThisClass::Choose, Button);
        }
        ChoiceActions.Add(MoveTemp(Choice.Selected));
        ChoiceList->AddChild(Button);
        if (Previous) {
            Previous->SetNavigationRuleExplicit(EUINavigation::Down, Button);
            Button->SetNavigationRuleExplicit(EUINavigation::Up, Previous);
        }
        Previous = Button;
    }
    Previous->SetNavigationRuleExplicit(EUINavigation::Down, CloseBtn);
    CloseBtn->SetNavigationRuleExplicit(EUINavigation::Up, Previous);
    ChoiceList->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    ShowHints();
    RequestRefreshFocus();
}

void UMythicConfirmPromptWidget::Choose(UMythicJourneyButton *Button) {
    const int32 Index = ChoiceList->GetChildIndex(Button);
    if (!bAsking || !ChoiceActions.IsValidIndex(Index)) return;
    // Answer may time out or the action may ask another question on this prompt.
    OnAnswered = FMythicPromptAnswered::CreateLambda([Action = MoveTemp(ChoiceActions[Index])](EMythicPromptAnswer Given) {
        if (Given == EMythicPromptAnswer::Confirmed) Action.ExecuteIfBound();
    });
    Answer(EMythicPromptAnswer::Confirmed);
}

void UMythicConfirmPromptWidget::SetQuestion(FText Title, FText Body, FText Confirm, FText Decline) {
    if (bSaving || bDeparting) {
        bSaving = false;
        bDeparting = false;
        UMythicUIManagerSubsystem::Transition(PromptWidth, ESlateVisibility::SelfHitTestInvisible);
    }
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    OnAnswered.Unbind();
    if (ChoiceList && ChoiceList->GetChildrenCount()) {
        ChoiceActions.Reset();
        for (auto *Button : ChoicePool.GetActiveWidgets()) {
            Button->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Escape);
        }
        ChoiceList->ClearChildren();
        ChoicePool.ReleaseAll();
        ChoiceList->SetVisibility(ESlateVisibility::Collapsed);
        CloseBtn->SetNavigationRuleBase(EUINavigation::Up, EUINavigationRule::Escape);
    }
    ClearDeadline();
    bAsking = true;
    ConfirmText = MoveTemp(Confirm);
    DeclineText = MoveTemp(Decline);
    TitleTextWidget->SetText(Title);
    DescriptionTextWidget->SetText(Body);
    ShowButtons();
    if (IsActivated()) RequestRefreshFocus();
}

void UMythicConfirmPromptWidget::SetDeadline(float Seconds, const FText &Remaining) {
    ClearDeadline();
    if (!bAsking || Seconds <= 0.f) return;
    QuestionDuration = Seconds;
    Deadline = FPlatformTime::Seconds() + Seconds;
    RemainingPattern = Remaining;
    if (Hourglass) {
        UMythicUIManagerSubsystem::Transition(Hourglass, ESlateVisibility::HitTestInvisible);
        if (auto *Ink = Hourglass->GetDynamicMaterial()) {
            const auto *Settings = UMythicUserSettings::Get();
            const auto *Draft = ULocalPlayer::GetSubsystem<UMythicSettingAccess>(GetOwningLocalPlayer());
            const bool bQuiet = Settings && Settings->GetReducedInterfaceMotion();
            Ink->SetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter,
                Draft ? Draft->ReadPreview(UMythicUserSettings::InterfaceMotionKey(), bQuiet) : bQuiet);
        }
    }
    RefreshDeadline(0.f);
    Countdown = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::RefreshDeadline), CountdownInterval);
}

bool UMythicConfirmPromptWidget::RefreshDeadline(float) {
    const double Left = Deadline - FPlatformTime::Seconds();
    if (Left <= 0.) {
        Countdown.Reset();
        Answer(EMythicPromptAnswer::Dismissed);
        return false;
    }
    const int32 Seconds = FMath::CeilToInt32(Left);
    if (Seconds != LastSecond) {
        LastSecond = Seconds;
        DescriptionTextWidget->SetText(FText::Format(RemainingPattern, Seconds));
    }
    if (auto *Ink = Hourglass ? Hourglass->GetDynamicMaterial() : nullptr) {
        const auto &Style = FMythicUIStyle::Get();
        Ink->SetVectorParameterValue(Style.ButtonStateParameter, FLinearColor(float(Left / QuestionDuration), 0.f, 0.f, 1.f));
    }
    return true;
}

void UMythicConfirmPromptWidget::ClearDeadline() {
    FTSTicker::RemoveTicker(Countdown);
    Countdown.Reset();
    Deadline = 0.;
    LastSecond = INDEX_NONE;
    if (Hourglass) Hourglass->SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicConfirmPromptWidget::Answer(EMythicPromptAnswer Given) {
    if (!bAsking || (bSaving && Given == EMythicPromptAnswer::Confirmed)) return;
    if (Deadline > 0. && FPlatformTime::Seconds() >= Deadline) Given = EMythicPromptAnswer::Dismissed;
    Report(Given);
    if (!bAsking && !bDeparting) DeactivateWidget();
}

void UMythicConfirmPromptWidget::Report(const EMythicPromptAnswer Given) {
    // Prompts are pooled, so nothing bound for this question may still be bound for the next one.
    ClearDeadline();
    bAsking = false;
    ChoiceActions.Reset();
    UMythicInterfaceAudioSubsystem::Respond(this, Given == EMythicPromptAnswer::Confirmed
        ? EMythicInterfaceSound::Accept : EMythicInterfaceSound::Back);
    const FMythicPromptAnswered Answered = MoveTemp(OnAnswered);
    OnAnswered.Unbind();
    const FMythicPromptConfirmed Confirmed = OnConfirm;
    OnConfirm.Clear();
    if (Given == EMythicPromptAnswer::Confirmed) Confirmed.Broadcast();
    Answered.ExecuteIfBound(Given);
}

void UMythicConfirmPromptWidget::ShowButtons() {
    if (auto *Label = Cast<UTextBlock>(ConfirmBtn->GetWidgetFromName(ButtonLabelName))) Label->SetText(ConfirmText);
    if (auto *Label = Cast<UTextBlock>(CloseBtn->GetWidgetFromName(ButtonLabelName))) Label->SetText(DeclineText);
    ConfirmBtn->SetVisibility(ConfirmText.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    ShowHints();
}

void UMythicConfirmPromptWidget::ShowHints() {
    const bool bOneAction = ConfirmText.IsEmpty() && ChoiceActions.IsEmpty() && CloseBtn->Shortcut;
    if (auto *Key = CloseBtn->Shortcut.Get()) {
        if (bOneAction && !Key->GetEnhancedInputAction()) FMythicActionRim::BindChoose(*Key);
        Key->SetHidden(!bOneAction);
        CloseBtn->ShowShortcut();
    }
    PageHints->SetVisibility(bOneAction ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UMythicConfirmPromptWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    ChoicePool.ReleaseAllSlateResources();
}

void UMythicConfirmPromptWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    FMythicActionRim::BindNavigation(*ChooseSymbol, *DismissSymbol);
    ConfirmBtn->OnClicked().AddUObject(this, &ThisClass::Answer, EMythicPromptAnswer::Confirmed);
    CloseBtn->OnClicked().AddUObject(this, &ThisClass::PressClose);
}

void UMythicConfirmPromptWidget::PressClose() {
    Answer(EMythicPromptAnswer::Declined);
}

void UMythicConfirmPromptWidget::NativeConstruct() {
    Super::NativeConstruct();
    // The buttons put their designed text back each time they are built.
    if (bAsking) ShowButtons();
}

void UMythicConfirmPromptWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    // A translucent prompt needs clear space. Keep the underlying page active so it can restore focus.
    auto *Player = Cast<UCommonLocalPlayer>(GetOwningLocalPlayer());
    auto *Layout = Player ? UPrimaryGameLayout::GetPrimaryGameLayout(Player) : nullptr;
    if (auto *Layer = Layout ? Layout->GetLayerWidget(UI_LAYER_MENU) : nullptr) {
        // A disconnect can open this prompt before the title arrives on the stack.
        if (Layer->GetActiveWidget() == this) return;
        CoveredMenu = Layer;
        bMenuWasEnabled = Layer->GetIsEnabled();
        Layer->SetIsEnabled(false);
        UMythicUIManagerSubsystem::Transition(Layer, Layer->GetVisibility(), {}, 0.f);
    }
}

void UMythicConfirmPromptWidget::NativeOnDeactivated() {
    if (auto *Menu = CoveredMenu.Get()) {
        Menu->SetIsEnabled(bMenuWasEnabled);
        UMythicUIManagerSubsystem::Transition(Menu, Menu->GetVisibility());
    }
    CoveredMenu.Reset();
    Super::NativeOnDeactivated();
    if (bAsking) Report(EMythicPromptAnswer::Dismissed);
    ConfirmText = FText();
    if (bSaving || bDeparting) UMythicUIManagerSubsystem::CancelTransition(PromptWidth);
    if (bDeparting) MenuWash->ClearMinDesiredWidth();
}

UWidget *UMythicConfirmPromptWidget::NativeGetDesiredFocusTarget() const {
    // Returning to a safe action avoids a second accept applying a preview by mistake.
    return CloseBtn;
}
