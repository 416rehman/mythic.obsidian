// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonRotator.h"
#include "UI/Widgets/MythicListEntry.h"
#include "OnlineSubsystemTypes.h"
#include "MVVMViewModelBase.h"
#include "UI/MythicActivatableWidget.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicTitleScreen.generated.h"

class UMaterialInterface;
class UMythicClothImage;
class UCommonSession_SearchResult;
class UCommonSession_SearchSessionRequest;
class UCommonTextBlock;
class UMythicTextEntry;
class UMythicAppearanceWidget;
class UImage;
class UListView;
class UStackBox;
class UMythicSaveGameSubsystem;
struct FOnlineResultInformation;

UENUM()
enum class EMythicHostAccess : uint8 { Private, Invitation, Friends, Public };

UENUM()
enum class EMythicBrowse : uint8 {
    Open, Friends, Servers, Code
};

enum class EMythicGameOrder : uint8 { Connection, Places, Name };

UENUM()
enum class EMythicJourneyPage : uint8 {
    Title, Comfort, Characters, Create, Host, Join, Credits
};

UENUM()
enum class EMythicJourneyRecord : uint8 {
    Character, Current, Fallen, World, Server, Invitation, Friend, Host, Local
};

UENUM()
enum class EMythicJourneyCommand : uint8 {
    Welcome, Settings, Create, Play, Host, SignIn, Join, Find, Refresh, Reveal, Conceal, Code
};

UCLASS(Abstract)
class MYTHIC_API UMythicJourneyButton : public UCommonButtonBase {
    GENERATED_BODY()

public:
    /** Picture beside this choice. Its destination repeats this exact print. */
    UPROPERTY(EditAnywhere, Category = "Journey")
    TObjectPtr<UMaterialInterface> Print;

    void SetChoice(const FText &Caption, UMaterialInterface *Picture, bool bEnabled = true);
    void ShowShortcut();
#if WITH_EDITOR
    void PreviewChoice(bool bCurrent);
#endif
    void MuteClick();
    void AllowStep(bool bAllowed);

    /** Optional device hint next to a choice with a direct shortcut. */
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UCommonActionWidget> Shortcut;

protected:
    virtual void NativePreConstruct() override;
    UFUNCTION() void RefreshPrint(bool bGamepad);
    UFUNCTION() void ShortcutReady();
    bool bShowShortcut = false;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<class UMythicButtonFeedback> ChoiceLight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Pictogram;
};

UCLASS(Abstract)
class MYTHIC_API UMythicJourneySelector : public UCommonRotator {
    GENERATED_BODY()

public:
    static TConstArrayView<EMythicHostAccess> HostChoices(bool bLocal);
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

/** One record for the lifetime of the list, including the result of its asynchronous file check. */
UCLASS(BlueprintType)
class MYTHIC_API UMythicJourneyVM : public UMVVMViewModelBase {
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, FieldNotify, Category = "Journey")
    FText Name;

    UPROPERTY(BlueprintReadOnly, FieldNotify, Category = "Journey")
    FText Detail;

    EMythicJourneyRecord Record = EMythicJourneyRecord::Character;
    FText SharedHostName;
    FString Id;
    FUniqueNetIdPtr FriendId;
    bool bAvailable = true;
    int32 Places = INDEX_NONE;
    int32 Capacity = 0;
    int32 Players = 0;
    int32 Latency = INDEX_NONE;

    void ReadGame(UCommonSession_SearchResult &Game, bool bInvitation);
    static void SortGames(TArray<UObject *> &Games, EMythicGameOrder Order);
    static void DistinguishHosts(TConstArrayView<UObject *> Entries);
    static UMythicJourneyVM *Preferred(TConstArrayView<UObject *> Entries, const FString &LastId);
    void SetDetail(const FText &Value) { UE_MVVM_SET_PROPERTY_VALUE(Detail, Value); }

    UPROPERTY(Transient)
    TObjectPtr<UCommonSession_SearchResult> Result;
};

UCLASS(Abstract)
class MYTHIC_API UMythicJourneyRow : public UMythicListEntry {
    GENERATED_BODY()

public:
    void ShowRecord(const UMythicJourneyVM &Entry);
    void MarkRecord(bool bSelected, bool bListFocused);

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;

    virtual void PaintSelection(bool bSelected) override;

    /** Printed identities shared by saved journeys, online worlds and the party roster. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TMap<EMythicJourneyRecord, TObjectPtr<UMaterialInterface>> Marks;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Pictogram;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> NameText;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> DetailText;
};

UCLASS(Abstract)
class MYTHIC_API UMythicGameRow : public UMythicJourneyRow {
    GENERATED_BODY()

public:
    void FitColumns(float ListWidth);
    bool IsNameClipped() const;

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;

    virtual void PaintSelection(bool bSelected) override;
    virtual void NativeOnEntryReleased() override;

    /** Minimum list width in logical units for player count and ping to share a line. A larger value gives names more room sooner. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey", meta = (ClampMin = "0"))
    float SideBySideWidth = 0.f;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UStackBox> TravelFacts;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ReadingLight;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> People;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> PeopleMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Restricted;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Response;
};

/** One stack entry keeps its focus when a player opens a platform keyboard, a prompt or Settings. */
UCLASS(Abstract)
class MYTHIC_API UMythicTitleScreen : public UMythicActivatableWidget {
    GENERATED_BODY()

protected:
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeOnInitialized() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual bool NativeOnHandleBackAction() override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry &Geometry, const FPointerEvent &Event) override;
    virtual void NativeOnFocusChanging(const FWeakWidgetPath &Previous, const FWidgetPath &Next, const FFocusEvent &Event) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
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
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicRowWindow> HostExplanations;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> PrivateHelp;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> InviteHelp;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> FriendsHelp;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> PublicHelp;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Commands;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UCommonActionWidget> ChooseSymbol;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TitleFit;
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
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Credits;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Footer;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ChooseSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> ChooseLabel;
    FText DefaultChoice;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicTextEntry> NameField;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicAppearanceWidget> Creator;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class USizeBox> TitleCloth;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> StandardCloth;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> ChapterWidth;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> WelcomeIndigo;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TitleFoot;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicRowWindow> RecordWindow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Records;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> BrowserPane;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> DirectoryWash;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicRowWindow> GameWindow;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> GameList;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> DirectoryTools;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> SearchNote;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> FullGameName;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> SearchMark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> OrderControls;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> PreviousOrder;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> NextOrder;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonButtonBase> CycleOrder;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> PreviousOrderKey;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonActionWidget> NextOrderKey;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> OrderLabel;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicCollectionBar> FindGame;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> Forward;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ClosedDoor;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> JoinSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Refusal;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> Alternate;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> Erase;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> ErasePrint;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> ReturnBtn;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Reservation;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> VisitProgress;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicJourneyButton> BreakAway;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Message;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> TitleNotice;

    /** The first visit uses the same definitions, options and input as the full settings screen. */
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<class UPanelWidget> ComfortRows;

    /** Ordered property names from the settings catalogue for the first visit. A shorter list leaves more room for larger type. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TArray<FName> ComfortOptions;

    /** A print for each action whose meaning changes as the player turns a page. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TMap<EMythicJourneyCommand, TObjectPtr<UMaterialInterface>> CommandPrints;

    /** Number of entries a player can see before Join needs a search field. Zero offers search for any results. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey", meta = (ClampMin = "0"))
    int32 JoinRowsWithoutSearch = 6;

    /** Maximum seconds to keep the travel lights up during roster restore. Zero reveals the title immediately. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey", meta = (ClampMin = "0", Units = "s"))
    float RosterWaitSeconds = 2.f;

    /** Settings used by both first launch and the title. */
    UPROPERTY(EditDefaultsOnly, Category = "Journey")
    TSubclassOf<UCommonActivatableWidget> SettingsScreen;


private:
    UPROPERTY(Transient) FUserWidgetPool ComfortPool{*this};

    friend struct FMythicCollectionStudy;
    void Show(EMythicJourneyPage Target, FText Reason = FText());
    void Present(EMythicJourneyPage Target, FText Reason);
    UWidget *ChapterBody() const;
    void UpdateTitle();
    void ReadStartupProfile();
    void ReleaseStartupProfile();

    void PrepareComfort();
    void ApplyComfort();
    UCommonTextBlock *Notice() const;
    void Remember(UWidget *Widget);
    void ReleaseRecordAction();
    UFUNCTION() void DeviceChanged(bool bGamepad);
    void RefreshChoiceCue(const FWidgetPath *Next = nullptr);
    void AcceptRecord();
    void OpenRecord(UObject *Object);
    void OpenSettings();
    void FinishCreation(bool bAccepted);
    void Continue();
    void Choose();
    void Other();
    void ConfirmErase();
    void CheckRecord(UMythicJourneyVM &Entry);
    void OpenCharacter(const FString &Id);
    void StartHost();
    void OpenWorld(const FString &Name);
    void StartSearch();
    void StopSearch();
    void ResolveCode();
    void FindFriend(const FUniqueNetId &Friend);
    UMythicJourneyVM *GameEntry(UCommonSession_SearchResult &Result, bool bInvitation = false);
    void BeginWait();
    void Timeout();
    UFUNCTION() void NameChanged(const FText &Text);
    UFUNCTION() void NameCommitted(const FText &Text, ETextCommit::Type Method);
    bool IsCodePage() const;
    bool OfferCode() const;
    FTimerHandle Wait;
    FDelegateHandle FriendSearch;
    int32 FriendUserIndex = INDEX_NONE;
    uint32 SearchGeneration = 0;
    EMythicBrowse Browse = EMythicBrowse::Open;
    void RefreshVisitor();
    void StartJoin();
    void CancelJoin();
    bool RetireListing(const FText &Reason);
    void RequestListings(uint32 Revision);
    void ListingsReady(bool bSuccess, const FText &Error, uint32 Revision);
    UListView *ActiveList() const;
    void PrepareDirectory(TArray<UObject *> Entries);
    void ReportGames(const FText &Feedback);
    void FitGameRows();
    void QueueGameRead();
    void ReadGameName();
    void RefreshOrder();
    void ChangeOrder(int32 Direction);
    bool RevealHiddenRecord();
    void FilterDirectory();
    void SearchFinished(bool bSuccess, const FText &Error, const UCommonSession_SearchSessionRequest *Listing = nullptr);
    void SessionFinished(const FOnlineResultInformation &Result);
    void RefreshButtons();
    void ShowHostHelp();
    void SetPending(bool bPending, const FText &Progress = FText());
    void Explain(const FText &Reason);
    void OnSelection(UObject *Object);
    void OnItemChosen(UObject *Object);
    UMythicJourneyVM *Add(EMythicJourneyRecord Record, const FString &Id, const FText &Name, const FText &Detail);
    UMythicJourneyVM *Selected() const;
    void Select(const FString &Id);
    UMythicSaveGameSubsystem *Saves() const;
    bool CanUseOnlinePlay() const;
    bool OnLocalNetwork() const;
    bool NeedsRosterRetry() const;
    void ShowInvitation();
    void HandleError(const FText &Reason, bool bAtJoin = false);
    void RefreshIdentity();
    FDelegateHandle IdentityChange;

    UPROPERTY(Transient)
    TObjectPtr<class ULoadingProcessTask> StartupProfile;
    FTimerHandle ProfileDeadline;

    UPROPERTY(Transient)
    TObjectPtr<UCommonSession_SearchSessionRequest> ActiveListing;

    EMythicJourneyPage Page = EMythicJourneyPage::Title;
    EMythicJourneyPage AfterCreation = EMythicJourneyPage::Characters;
    TWeakObjectPtr<UWidget> TitleFocus;
    TWeakObjectPtr<UWidget> PageFocus;
    FUIActionBindingHandle RecordAction;
    FText JoinProblem;
    FString BeforeCreation;
    EMythicJourneyPage AfterRoster = EMythicJourneyPage::Title;
    FString VisitorId;
    FText VisitNote;
    bool bCanChangeVisitor = false;
    uint32 TitleRevision = 0;
    uint32 OpenRevision = 0;
    // Search choices are weak. Keep the hidden records alive until the player leaves this source.
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMythicJourneyVM>> BrowseResults;
    TMap<EMythicBrowse, FString> LastSession;
    TMap<EMythicBrowse, FText> LastQuery;
    EMythicBrowse ListedSource = EMythicBrowse::Open;
    bool bWaiting = false;
    TWeakObjectPtr<UMythicJourneyVM> OffscreenGame;
    TWeakObjectPtr<UMythicJourneyVM> PressedGame;
    bool bGameReadQueued = false;
    bool bSearching = false;
    FText ListingNote;
    EMythicGameOrder GameOrder = EMythicGameOrder::Connection;
    TArray<EMythicGameOrder> Orders;
    bool bChangingPage = false;
    TOptional<EMythicJourneyPage> TurningTo;
    bool bFirstActivation = true;
    EMythicHostAccess Hosting = EMythicHostAccess::Private;
};
