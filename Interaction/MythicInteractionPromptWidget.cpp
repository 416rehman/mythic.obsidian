#include "MythicInteractionPromptWidget.h"

#include "Blueprint/WidgetTree.h"
#include "CommonTextBlock.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Engine/World.h"
#include "Input/MythicControlsSettings.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicInteractionColors.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInteractionPromptTransition.h"

namespace {
constexpr float UnavailableNudgeDuration = 0.22f;
constexpr float UnavailableNudgeDistance = 2.0f;

bool AreActionsEqual(const FMythicInteractionAction &Left, const FMythicInteractionAction &Right) {
    return Left.Label.EqualTo(Right.Label) && Left.HoldDurationSeconds == Right.HoldDurationSeconds
        && Left.bAvailable == Right.bAvailable && Left.UnavailableReason.EqualTo(Right.UnavailableReason);
}
}

void UMythicInteractionPromptWidget::NativeDestruct() {
    ClearUnavailableNudge();
    ResetReveal();
    Super::NativeDestruct();
}

bool UMythicInteractionPromptWidget::EnsureActionRow(FActionRow &Row) {
    if (Row.Container.IsValid()) {
        return true;
    }
    if (!WidgetTree || !VerticalBox || !ActionButtonClass) {
        return false;
    }
    UMythicBoundActionButton *Button = Cast<UMythicBoundActionButton>(
        CreateWidget<UCommonButtonBase>(this, ActionButtonClass));
    if (!Button) {
        return false;
    }
    Button->SetMinDimensions(0, 0);
    UCommonTextBlock *Reason = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
    Reason->SetColorAndOpacity(FSlateColor(FMythicUIStyle::Get().Negative));
    Reason->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);

    UHorizontalBox *Container = WidgetTree->ConstructWidget<UHorizontalBox>();
    Container->SetVisibility(ESlateVisibility::HitTestInvisible);
    Container->AddChildToHorizontalBox(Button)->SetVerticalAlignment(VAlign_Center);
    UHorizontalBoxSlot *ReasonSlot = Container->AddChildToHorizontalBox(Reason);
    ReasonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    ReasonSlot->SetPadding(FMargin(FMythicUIStyle::Get().SpaceXS, 0.0f, 0.0f, 0.0f));
    ReasonSlot->SetVerticalAlignment(VAlign_Center);
    VerticalBox->AddChildToVerticalBox(Container);

    Row.Container = Container;
    Row.Button = Button;
    Row.Reason = Reason;
    return true;
}

void UMythicInteractionPromptWidget::ShowAction(const int32 Index, const FMythicInteractionAction &Action) {
    if (!Action.IsOffered()) {
        return;
    }
    FActionRow &Row = ActionRows[Index];
    if (!EnsureActionRow(Row)) {
        return;
    }

    const bool bAvailable = Action.IsAvailable();
    Row.Container->SetVisibility(ESlateVisibility::HitTestInvisible);
    Row.Button->SetGlyphGameplayControl(EMythicControl::Interact);
    Row.Button->SetLabelOverride(bAvailable ? Action.Label : FText::GetEmpty());
    Row.Button->SetActionBarPromptOnly(true);
    Row.Button->SetGameplayRequiresHold(Action.HoldDurationSeconds > 0.0f);
    Row.Reason->SetVisibility(bAvailable ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (!bAvailable) {
        Row.Reason->SetText(Action.UnavailableReason.IsEmpty()
            ? NSLOCTEXT("MythicInteraction", "Unavailable", "Unavailable") : Action.UnavailableReason);
    }
}

void UMythicInteractionPromptWidget::SetHoldProgress(const bool bSecondary, const float Progress) {
    const FActionRow &Row = ActionRows[bSecondary ? 1 : 0];
    if (UMythicBoundActionButton *Button = Row.Button.Get()) {
        const FMythicInteractionAction &Action = bSecondary ? DisplayedData.SecondaryAction : DisplayedData.PrimaryAction;
        Button->SetGameplayHoldProgress(Row.Reason->IsVisible() ? 0.0f : Progress, Action.HoldDurationSeconds);
    }
}

void UMythicInteractionPromptWidget::NudgeUnavailableAction(const bool bSecondary) {
    const int32 Index = bSecondary ? 1 : 0;
    const FActionRow &Row = ActionRows[Index];
    UWorld *World = GetWorld();
    if (!World || !Row.Container.IsValid() || !Row.Container->IsVisible() || !Row.Reason->IsVisible()) {
        return;
    }

    ClearUnavailableNudge();
    UnavailableNudgeIndex = Index;
    UnavailableNudgeStart = FPlatformTime::Seconds();
    UpdateUnavailableNudge();
    World->GetTimerManager().SetTimer(UnavailableNudgeTimer, this, &ThisClass::UpdateUnavailableNudge, 1.0f / 60.0f, true);
}

void UMythicInteractionPromptWidget::UpdateUnavailableNudge() {
    if (UnavailableNudgeIndex == INDEX_NONE) {
        return;
    }
    UCommonTextBlock *Reason = ActionRows[UnavailableNudgeIndex].Reason.Get();
    const float Elapsed = static_cast<float>(FPlatformTime::Seconds() - UnavailableNudgeStart);
    if (!Reason || Elapsed >= UnavailableNudgeDuration) {
        ClearUnavailableNudge();
        return;
    }
    const float Pulse = 1.0f - FMath::SmoothStep(0.0f, UnavailableNudgeDuration, Elapsed);
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const bool bReducedMotion = Settings && Settings->GetReducedNameplateMotion();
    Reason->SetRenderTranslation(FVector2D(0.0f, bReducedMotion ? 0.0f : -UnavailableNudgeDistance * Pulse));
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    Reason->SetColorAndOpacity(FSlateColor(FMath::Lerp(Style.Negative, MythicInteractionColors::Text, 0.3f * Pulse)));
}

void UMythicInteractionPromptWidget::ClearUnavailableNudge() {
    if (UnavailableNudgeIndex == INDEX_NONE) {
        return;
    }
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(UnavailableNudgeTimer);
    }
    if (UCommonTextBlock *Reason = ActionRows[UnavailableNudgeIndex].Reason.Get()) {
        Reason->SetRenderTranslation(FVector2D::ZeroVector);
        Reason->SetColorAndOpacity(FSlateColor(FMythicUIStyle::Get().Negative));
    }
    UnavailableNudgeIndex = INDEX_NONE;
}

void UMythicInteractionPromptWidget::SetInteractionData(
    const FMythicInteractionData &InteractionData, AActor *InteractableActor) {
    if (DisplayedActor.Get() == InteractableActor && DisplayedData.ComplimentaryWidget == InteractionData.ComplimentaryWidget
        && AreActionsEqual(DisplayedData.PrimaryAction, InteractionData.PrimaryAction)
        && AreActionsEqual(DisplayedData.SecondaryAction, InteractionData.SecondaryAction)) {
        return;
    }
    if (DisplayedActor.Get() != InteractableActor) {
        ResetReveal();
    }
    ClearActionData();
    DisplayedActor = InteractableActor;
    DisplayedData = InteractionData;
    if (InteractionData.ComplimentaryWidget && VerticalBox) {
        VerticalBox->AddChildToVerticalBox(InteractionData.ComplimentaryWidget);
    }
    ShowAction(0, InteractionData.PrimaryAction);
    if (InteractionData.PrimaryAction.IsOffered() && InteractionData.PrimaryAction.HoldDurationSeconds == 0.0f
        && InteractionData.SecondaryAction.HoldDurationSeconds > 0.0f) {
        ShowAction(1, InteractionData.SecondaryAction);
    }
    OnInteractionDataUpdated(InteractionData, InteractableActor);
}

bool UMythicInteractionPromptWidget::IsDisplaying(const AActor *Actor) const {
    const auto IsShown = [](const UWidget *Widget) {
        return Widget && Widget->GetVisibility() != ESlateVisibility::Collapsed
            && Widget->GetVisibility() != ESlateVisibility::Hidden;
    };
    return IsValid(Actor) && DisplayedActor.Get() == Actor && IsShown(this)
        && (IsShown(ActionRows[0].Container.Get()) || IsShown(DisplayedData.ComplimentaryWidget));
}

void UMythicInteractionPromptWidget::BeginReveal() {
    ResetReveal();
    UWorld *World = GetWorld();
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    if (!World || (Settings && Settings->GetReducedNameplateMotion())) {
        return;
    }

    RestingRevealScale = GetRenderTransform().Scale;
    RestingRevealOpacity = GetRenderOpacity();
    RevealStartSeconds = FPlatformTime::Seconds();
    RevealProgress = 0.0f;
    SetRenderScale(RestingRevealScale * MythicInteractionPromptTransition::Scale(RevealProgress));
    SetRenderOpacity(0.0f);
    World->GetTimerManager().SetTimer(RevealTimer, this, &ThisClass::UpdateReveal, 1.0f / 60.0f, true);
}

void UMythicInteractionPromptWidget::UpdateReveal() {
    const UMythicUserSettings *Settings = UMythicUserSettings::Get();
    const float Progress = MythicInteractionPromptTransition::Progress(
        FPlatformTime::Seconds(), RevealStartSeconds, Settings && Settings->GetReducedNameplateMotion());
    if (Progress >= 1.0f) {
        ResetReveal();
        return;
    }

    RevealProgress = Progress;
    SetRenderScale(RestingRevealScale * MythicInteractionPromptTransition::Scale(RevealProgress));
    SetRenderOpacity(RestingRevealOpacity * RevealProgress);
}

void UMythicInteractionPromptWidget::ResetReveal() {
    if (RevealProgress >= 1.0f) {
        return;
    }
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(RevealTimer);
    }
    RevealTimer.Invalidate();
    RevealProgress = 1.0f;
    SetRenderScale(RestingRevealScale);
    SetRenderOpacity(RestingRevealOpacity);
}

void UMythicInteractionPromptWidget::Clear() {
    ResetReveal();
    ClearActionData();
}

void UMythicInteractionPromptWidget::ClearActionData() {
    ClearUnavailableNudge();
    for (const FActionRow &Row : ActionRows) {
        if (UHorizontalBox *Container = Row.Container.Get()) {
            Row.Button->SetGameplayRequiresHold(false);
            Container->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
    if (DisplayedData.ComplimentaryWidget && VerticalBox) {
        VerticalBox->RemoveChild(DisplayedData.ComplimentaryWidget);
    }
    DisplayedData = {};
    DisplayedActor.Reset();
}
