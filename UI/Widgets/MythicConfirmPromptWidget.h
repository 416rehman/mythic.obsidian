#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicConfirmPromptWidget.generated.h"

class UCommonButtonBase;
class UCommonActionWidget;
class UCommonTextBlock;
class UMythicJourneyButton;
class UMaterialInterface;

struct FMythicPromptChoice {
    FText Caption;
    UMaterialInterface *Mark;
    FSimpleDelegate Selected;
};

enum class EMythicPromptAnswer : uint8 {
    Confirmed,
    Declined,
    /** The player backed out, or something else closed the prompt. */
    Dismissed,
};

DECLARE_DELEGATE_OneParam(FMythicPromptAnswered, EMythicPromptAnswer);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMythicPromptConfirmed);

/** The kit's question to the player. Each question gets one answer, and the answer can ask the next question. */
UCLASS(Abstract)
class MYTHIC_API UMythicConfirmPromptWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    /** Replaces the question on screen. An empty Confirm leaves Decline as the only button. */
    void Ask(const FText &Title, const FText &Body, const FText &Confirm, const FText &Decline,
             FMythicPromptAnswered Answered = {});

    /** Offer specific actions in place of a generic yes. Back still declines the entire question. */
    void AskChoices(const FText &Title, const FText &Body, const FText &Cancel, TArray<FMythicPromptChoice> Choices);

    /** Shows a question to the player. Bind On Confirm to hear a yes. Leave Confirm empty to show one button. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Prompt")
    void SetQuestion(FText Title, FText Body, FText Confirm, FText Decline);

    /** Runs when the player says yes to the current question. The binding ends with that question. */
    UPROPERTY(BlueprintAssignable, Category = "Mythic|Prompt")
    FMythicPromptConfirmed OnConfirm;

    /** A timed question always declines after the deadline, even with the world paused. */
    void SetDeadline(float Seconds, const FText &Remaining);
    void Answer(EMythicPromptAnswer Given);

    bool IsAsking() const { return bAsking; }
    FText GetConfirmText() const { return ConfirmText; }
    FText GetDeclineText() const { return DeclineText; }

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    /** Name of the text inside Confirm Btn and Close Btn that shows the button's words. Change it when those buttons use another button Blueprint. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Prompt")
    FName ButtonLabelName = TEXT("DisplayedText");

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> TitleTextWidget;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> DescriptionTextWidget;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonButtonBase> ConfirmBtn;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget))
    TObjectPtr<UCommonButtonBase> CloseBtn;

    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UVerticalBox> ChoiceList;
    /** Button for each named choice above Cancel in a question with more than one outcome. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Prompt") TSubclassOf<UMythicJourneyButton> ChoiceClass;

    /** Seconds between updates to the sand and time remaining. Lower values make the hourglass smoother. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Prompt", meta = (ClampMin = "0.01", ClampMax = "1", Units = "s"))
    float CountdownInterval = .1f;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> ChooseSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> DismissSymbol;

private:
    TWeakObjectPtr<UWidget> CoveredMenu;
    bool bMenuWasEnabled = false;

    void ShowButtons();
    void Report(EMythicPromptAnswer Given);

    FText ConfirmText;
    FText DeclineText;
    FMythicPromptAnswered OnAnswered;
    bool bAsking = false;

    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UImage> Hourglass;
    double Deadline = 0.;
    float QuestionDuration = 0.f;
    int32 LastSecond = INDEX_NONE;
    FText RemainingPattern;
    FTSTicker::FDelegateHandle Countdown;
    bool RefreshDeadline(float Delta);
    void ClearDeadline();
};
