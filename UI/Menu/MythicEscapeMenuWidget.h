// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicEscapeMenuWidget.generated.h"

class UCommonActivatableWidgetStack;
class UCommonButtonBase;
class UCommonTextBlock;

/** The stack keeps menu input active while Settings or Party replaces the action column. */
UCLASS()
class MYTHIC_API UMythicEscapeMenuWidget : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    void OpenSettings();

    UFUNCTION(BlueprintPure, Category = "Mythic|Escape")
    TSubclassOf<UCommonActivatableWidget> GetSettingsScreenClass() const { return SettingsScreenClass; }
    TSubclassOf<UCommonActivatableWidget> GetPartyScreenClass() const { return PartyScreenClass; }

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActivatableWidgetStack> ContentStack;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PausePlate;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Txt_Title;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonActionWidget> ChooseSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonActionWidget> DismissSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> ResumeBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> PartyBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> SettingsBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> MainMenuBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> QuitBtn;
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional)) TObjectPtr<UWidgetAnimation> Unfold;

    /** Settings shared with the title. Opens over the game and returns to the Settings command. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Escape")
    TSubclassOf<UCommonActivatableWidget> SettingsScreenClass;

    /** Party roster, invitations and session access. Opens inside the menu so movement remains blocked. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Escape")
    TSubclassOf<UCommonActivatableWidget> PartyScreenClass;

private:
    void OpenPage(TSubclassOf<UCommonActivatableWidget> Page);
    void HandleStackTransition();
    void Reveal();
    bool bPausedHere = false;
    TWeakObjectPtr<UWidget> ReturnFocus;
};
