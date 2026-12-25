#include "UI/Widgets/MythicConfirmPromptWidget.h"

#include "CommonButtonBase.h"
#include "CommonTextBlock.h"

void UMythicConfirmPromptWidget::Ask(const FText &Title, const FText &Body, const FText &Confirm, const FText &Decline,
                                     FMythicPromptAnswered Answered) {
    OnAnswered = MoveTemp(Answered);
    SetQuestion(Title, Body, Confirm, Decline);
}

void UMythicConfirmPromptWidget::SetQuestion(FText Title, FText Body, FText Confirm, FText Decline) {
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
    ConfirmBtn->OnClicked().AddUObject(this, &ThisClass::Answer, EMythicPromptAnswer::Confirmed);
    CloseBtn->OnClicked().AddUObject(this, &ThisClass::Answer, EMythicPromptAnswer::Declined);
}

void UMythicConfirmPromptWidget::NativeConstruct() {
    Super::NativeConstruct();
    // The buttons put their designed text back each time they are built.
    if (bAsking) ShowButtons();
}

void UMythicConfirmPromptWidget::NativeOnDeactivated() {
    Super::NativeOnDeactivated();
    if (bAsking) Report(EMythicPromptAnswer::Dismissed);
}

UWidget *UMythicConfirmPromptWidget::NativeGetDesiredFocusTarget() const {
    return CloseBtn;
}
