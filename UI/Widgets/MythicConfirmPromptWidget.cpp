#include "UI/Widgets/MythicConfirmPromptWidget.h"

#include "CommonActionWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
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
    OnAnswered = MoveTemp(Answered);
    SetQuestion(Title, Body, Confirm, Decline);
}

void UMythicConfirmPromptWidget::AskChoices(const FText &Title, const FText &Body, const FText &Cancel,
                                            TArray<FMythicPromptChoice> Choices) {
    Ask(Title, Body, FText::GetEmpty(), Cancel);
    if (!ensure(ChoiceList && ChoiceClass && !Choices.IsEmpty())) return;
    UCommonButtonBase *Previous = nullptr;
    for (auto &Choice : Choices) {
        auto *Button = WidgetTree->ConstructWidget<UMythicJourneyButton>(ChoiceClass);
        Button->SetChoice(Choice.Caption, Choice.Mark);
        Button->OnClicked().AddWeakLambda(this, [this, Button, Selected = MoveTemp(Choice.Selected)] {
            if (!bAsking || Button->GetParent() != ChoiceList.Get()) return;
            OnAnswered = FMythicPromptAnswered::CreateLambda([Selected](EMythicPromptAnswer Given) {
                if (Given == EMythicPromptAnswer::Confirmed) Selected.ExecuteIfBound();
            });
            Answer(EMythicPromptAnswer::Confirmed);
        });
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
    RequestRefreshFocus();
}

void UMythicConfirmPromptWidget::SetQuestion(FText Title, FText Body, FText Confirm, FText Decline) {
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    if (ChoiceList && ChoiceList->GetChildrenCount()) {
        ChoiceList->ClearChildren();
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
    if (!bAsking) return;
    if (Deadline > 0. && FPlatformTime::Seconds() >= Deadline) Given = EMythicPromptAnswer::Dismissed;
    Report(Given);
    if (!bAsking) DeactivateWidget();
}

void UMythicConfirmPromptWidget::Report(const EMythicPromptAnswer Given) {
    // Prompts are pooled, so nothing bound for this question may still be bound for the next one.
    ClearDeadline();
    bAsking = false;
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
}

void UMythicConfirmPromptWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    FMythicActionRim::BindNavigation(*ChooseSymbol, *DismissSymbol);
    ConfirmBtn->OnClicked().AddUObject(this, &ThisClass::Answer, EMythicPromptAnswer::Confirmed);
    CloseBtn->OnClicked().AddUObject(this, &ThisClass::Answer, EMythicPromptAnswer::Declined);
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
}

UWidget *UMythicConfirmPromptWidget::NativeGetDesiredFocusTarget() const {
    // Returning to a safe action avoids a second accept applying a preview by mistake.
    return CloseBtn;
}
