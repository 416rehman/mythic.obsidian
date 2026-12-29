// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonRotator.h"
#include "UI/Widgets/MythicListEntry.h"
#include "OnlineSubsystemTypes.h"
#include "MVVMViewModelBase.h"
#include "UI/MythicActivatableWidget.h"
#include "MythicTitleScreen.generated.h"

class UMaterialInterface;
class UMythicClothImage;
class UCommonSession_SearchResult;
class UCommonSession_SearchSessionRequest;
class UCommonTextBlock;
class UEditableTextBox;
class UImage;
class UListView;
class UMythicSaveGameSubsystem;
struct FOnlineResultInformation;

UENUM()
enum class EMythicHostAccess : uint8 { Private, Invitation, Friends, Public };

UENUM()
enum class EMythicBrowse : uint8 {
    Open, Friends, Servers, Code
};

UENUM()
enum class EMythicJourneyPage : uint8 {
    Title, Comfort, Characters, Create, Host, Join, Credits
};

UCLASS(Abstract)
class MYTHIC_API UMythicJourneyButton : public UCommonButtonBase {
    GENERATED_BODY()

public:
    /** Picture beside this choice. Its destination repeats this exact print. */
    UPROPERTY(EditAnywhere, Category = "Journey")
    TObjectPtr<UMaterialInterface> Print;

protected:
    virtual void NativePreConstruct() override;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Pictogram;
};

UCLASS(Abstract)
class MYTHIC_API UMythicJourneySelector : public UCommonRotator {
    GENERATED_BODY()

public:
    void ShowAccess(EMythicHostAccess Policy);
    void ShowBrowse(EMythicBrowse Source);

protected:
    /** One print for each way of opening a world. Party uses the same prints as Host. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TMap<EMythicHostAccess, TObjectPtr<UMaterialInterface>> Policies;

    /** One print for each way to find a world, in the same style as the access choices. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TMap<EMythicBrowse, TObjectPtr<UMaterialInterface>> Sources;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Pictogram;
};

/** Immutable list snapshot. A recycled entry receives its new identity and text together. */
UCLASS(BlueprintType)
class MYTHIC_API UMythicJourneyVM : public UMVVMViewModelBase {
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, FieldNotify, Category = "Journey")
    FText Name;

    UPROPERTY(BlueprintReadOnly, FieldNotify, Category = "Journey")
    FText Detail;

    FString Id;
    FUniqueNetIdPtr FriendId;
    bool bAvailable = true;

    UPROPERTY(Transient)
    TObjectPtr<UCommonSession_SearchResult> Result;
};

UCLASS(Abstract)
class MYTHIC_API UMythicJourneyRow : public UMythicListEntry {
    GENERATED_BODY()

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> NameText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> DetailText;
};

/** One stack entry keeps its focus when a player opens a platform keyboard, a prompt or Settings. */
UCLASS(Abstract)
class MYTHIC_API UMythicTitleScreen : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> ContinueBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> CharactersBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> HostBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> JoinBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> OptionsBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> CreditsBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> QuitBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> AccessControls;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneySelector> AccessChoice;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UButton> AccessLeft;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UButton> AccessRight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> AccessNote;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Commands;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> DismissCue;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> DismissLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonActionWidget> ChooseSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonActionWidget> DismissSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Choices;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> LastCharacter;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Connection;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Lamp;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> ChapterPrint;

    /** Lamp material input. Red lights the glass online. Green shows the flame catching during sign-in. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    FName ServiceParameter;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Journey;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> JourneyTitle;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> JourneyNote;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UEditableTextBox> CharacterName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Records;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> Forward;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> Alternate;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> Erase;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> ReturnBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Message;

    /** The first visit uses the same definitions, options and input as the full settings screen. */
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<class UVerticalBox> ComfortRows;

    /** Ordered property names from the settings catalogue for the first visit. A shorter list leaves more room for larger type. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TArray<FName> ComfortOptions;

    /** First-visit preference control. Leave room for its label at the largest text size. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TSubclassOf<class UMythicSettingRowBase> ComfortControl;

    /** Optional shared chapter change. Set to a subtle reveal that leaves input geometry unchanged. */
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> Turn;

    /** Settings used by both first launch and the title. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TSubclassOf<UCommonActivatableWidget> SettingsScreen;


private:
    void Show(EMythicJourneyPage Target);
    void UpdateTitle();
    void PrepareComfort();
    void ApplyComfort();
    void Remember(UWidget *Widget);
    void OpenSettings();
    void Continue();
    void Choose();
    void Other();
    void ConfirmErase();
    void StartHost();
    void StartSearch();
    void StopSearch();
    void ResolveCode();
    void FindFriend(const FUniqueNetId &Friend);
    void ShowResult(UCommonSession_SearchResult *Result, bool bInvitation = false);
    void BeginWait();
    void Timeout();
    UFUNCTION() void NameChanged(const FText &Text);
    bool IsCodePage() const;
    FTimerHandle Wait;
    FDelegateHandle FriendSearch;
    int32 FriendUserIndex = INDEX_NONE;
    uint32 SearchGeneration = 0;
    EMythicBrowse Browse = EMythicBrowse::Open;
    void StartJoin();
    void SearchFinished(bool bSuccess, const FText &Error);
    void SessionFinished(const FOnlineResultInformation &Result);
    void RefreshButtons();
    void SetPending(bool bPending, const FText &Progress = FText());
    void Explain(const FText &Reason);
    void OnSelection(UObject *Object);
    void OnItemChosen(UObject *Object);
    UMythicJourneyVM *Add(const FString &Id, const FText &Name, const FText &Detail);
    UMythicJourneyVM *Selected() const;
    void Select(const FString &Id);
    UMythicSaveGameSubsystem *Saves() const;
    bool CanUseOnlinePlay() const;
    void ShowInvitation();
    void HandleError(const FText &Reason);
    void RefreshIdentity();
    FDelegateHandle IdentityChange;

    UPROPERTY(Transient)
    TObjectPtr<UCommonSession_SearchSessionRequest> Search;

    EMythicJourneyPage Page = EMythicJourneyPage::Title;
    EMythicJourneyPage AfterCreation = EMythicJourneyPage::Characters;
    TWeakObjectPtr<UWidget> TitleFocus;
    TWeakObjectPtr<UWidget> PageFocus;
    FString LastSession;
    bool bWaiting = false;
    bool bSearching = false;
    bool bChangingPage = false;
    bool bFirstActivation = true;
    EMythicHostAccess Hosting = EMythicHostAccess::Private;
};
