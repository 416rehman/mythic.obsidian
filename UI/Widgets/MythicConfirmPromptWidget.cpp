#include "UI/Widgets/MythicConfirmPromptWidget.h"

#include "CommonActionWidget.h"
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

void UMythicConfirmPromptWidget::SetQuestion(FText Title, FText Body, FText Confirm, FText Decline) {
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    bAsking = true;
    ConfirmText = MoveTemp(Confirm);
    DeclineText = MoveTemp(Decline);
    TitleTextWidget->SetText(Title);
    DescriptionTextWidget->SetText(Body);
    ShowButtons();
    if (IsActivated()) RequestRefreshFocus();
}

void UMythicConfirmPromptWidget::Answer(const EMythicPromptAnswer Given) {
    if (!bAsking) return;
    Report(Given);
    if (!bAsking) DeactivateWidget();
}

void UMythicConfirmPromptWidget::Report(const EMythicPromptAnswer Given) {
    // Prompts are pooled, so nothing bound for this question may still be bound for the next one.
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
    return CloseBtn;
}
