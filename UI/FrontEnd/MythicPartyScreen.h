// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicPartyScreen.generated.h"

class UCommonButtonBase;
class UCommonTextBlock;
class UListView;
class UMythicCombatComponent;
class AMythicGameState;

/** A local view of this world's players. The online subsystem owns invitations and lobby permissions. */
UCLASS(Abstract)
class MYTHIC_API UMythicPartyScreen : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;
    virtual void NativeOnFocusChanging(const FWeakWidgetPath &Previous, const FWidgetPath &Next, const FFocusEvent &Event) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Roster;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class USizeBox> PartyListBounds;
    /** Maximum scroll area in design units. Raise to show more party members before scrolling. */
    UPROPERTY(EditDefaultsOnly, Category = "Party", meta = (ClampMin = "1"))
    float RosterHeight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> PartyNote;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ResultText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> InviteBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> ShowCodeBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> CopyCodeBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicBoundActionButton> ReturnBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonActionWidget> ChooseSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ChooseHint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> AccessControls;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicJourneySelector> AccessChoice;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UButton> AccessLeft;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UButton> AccessRight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> AccessNote;
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Unfold;

private:
    void RebuildRoster();
    void UpdateChooseHint();
    void SessionChanged(FName SessionName);
    void RefreshSession();
    void Invite();
    void ToggleCode();
    void CopyCode();
    void ChangeAccess(int32 Value, bool bFromNavigation);
    void AccessChanged(FName SessionName, bool bSuccess);
    void Result(const FText &Text, bool bSuccess);
    void ReleaseSubscriptions();
    void ClearUpdate();
    void HandleCondition(FGameplayTag Tag, int32 Count);

    FString SessionCode;
    bool bShowCode = false;
    bool bRefreshing = false;
    FDelegateHandle LobbyChanged;
    FDelegateHandle LobbyClosed;
    FDelegateHandle Update;
    FTimerHandle ResponseDeadline;
    TWeakObjectPtr<AMythicGameState> Game;
    TArray<TWeakObjectPtr<UMythicCombatComponent>> Listeners;
    TWeakObjectPtr<UWidget> Focus;
};
