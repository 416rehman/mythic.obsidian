#pragma once

#include "CoreMinimal.h"
#include "System/MythicGameInstance.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "MythicLeaveTestGame.generated.h"

/** A game with a prompt but no screen, which counts how often it would have closed. Test-only. */
UCLASS(NotBlueprintable, Hidden, Transient)
class UMythicLeaveTestGame : public UMythicGameInstance {
    GENERATED_BODY()

public:
    UPROPERTY()
    TObjectPtr<UMythicConfirmPromptWidget> Prompt;

    int32 Quits = 0;
    int32 Confirmed = 0;

    UFUNCTION()
    void CountConfirmed() { ++Confirmed; }

    UMythicConfirmPromptWidget *MakePrompt();

    virtual void QuitToDesktop() override { ++Quits; }
    virtual UMythicConfirmPromptWidget *OpenLeavePrompt() override;
};
