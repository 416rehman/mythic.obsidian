// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidgetPool.h"
#include "CommonButtonBase.h"
#include "GameplayTagContainer.h"
#include "MVVMViewModelBase.h"
#include "UI/MythicActivatableWidget.h"
#include "UI/Widgets/MythicListEntry.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicJournalPageWidget.generated.h"

class UCommonTextBlock;
class UMythicClothImage;
class UMythicQuestDefinition;
class UMythicQuestJournalComponent;
class UMythicReputationComponent;
class UObjectiveTracker;
class UPanelWidget;
class UScrollBox;
struct FMythicQuestJournalEntry;
struct FObjectiveProgress;

namespace MythicJournal {
    enum class EMark : uint8 { Quill, Pin, Complete, Faction, Lost, Gain, Optional };

    struct FLine {
        FText Caption;
        FText Detail;
        int32 Current = 0;
        int32 Required = 0;
        FGameplayTag Activity;
        EMark Mark = EMark::Quill;
        uint32 Task = 0;
        int32 Coins = 0;
        bool bOptional = false;

        FText DetailText() const;
        FText GoalText() const;
    };

    struct FPageRange {
        int32 First = 0;
        int32 Last = 0;
        int32 Total = 0;

        bool IsEmpty() const { return Total == 0; }
        FText Text() const;
    };

    /** A task without a quest or faction belongs to the shared list. */
    struct FSubject {
        TWeakObjectPtr<UMythicQuestDefinition> Quest;
        FMythicFactionId Faction;
        int32 Sheet = 0;
        bool operator==(const FSubject &) const = default;
        friend uint32 GetTypeHash(const FSubject &Value) {
            return HashCombine(HashCombine(GetTypeHash(Value.Quest), GetTypeHash(Value.Faction)), ::GetTypeHash(Value.Sheet));
        }
    };

    struct FTaskPress {
        uint32 Task = 0;
        uint32 Pressed = 0;

        void Display(uint32 Id) {
            if (Task != Id) Pressed = 0;
            Task = Id;
        }

        void Begin() { Pressed = Task; }

        uint32 Take() {
            const uint32 Result = Task == Pressed ? Task : 0;
            Pressed = 0;
            return Result;
        }
    };

    struct FPage {
        FSubject Subject;
        FLine Title;
        FText Story;
        FPageRange Range;
        TArray<FLine> Lines;
    };

    void Paginate(TArray<FPage> &Book, int32 PerSheet);
    TArray<FPage> Read(TConstArrayView<FMythicQuestJournalEntry> Journal, TConstArrayView<FObjectiveProgress> Tasks);
}

UCLASS()
class MYTHIC_API UMythicJournalLeaf : public UMVVMViewModelBase {
    GENERATED_BODY()

public:
    MythicJournal::FSubject Subject;
    MythicJournal::FLine Heading;
    MythicJournal::FPageRange Range;
    int32 Page = INDEX_NONE;
    int32 MatchingLine = INDEX_NONE;
    bool bStartsStanding = false;

    bool Match(const MythicJournal::FPage &Source, TConstArrayView<FString> Words);
};

UCLASS(Abstract)
class MYTHIC_API UMythicJournalIndexRow : public UMythicListEntry {
    GENERATED_BODY()

public:
    void Write(const UMythicJournalLeaf &Leaf);

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Caption;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Detail;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Mark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> StandingHeading;
};

UCLASS(Abstract)
class MYTHIC_API UMythicJournalLine : public UCommonButtonBase {
    GENERATED_BODY()

public:
    void Write(const MythicJournal::FLine &Line);
    uint32 TaskId() const { return Press.Task; }
    uint32 TakeTask() { return Press.Take(); }
    void Retire();

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnPressed() override;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Caption;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Detail;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicClothImage> Mark;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Goal;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UCommonTextBlock> Optional;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UCommonTextBlock> Coins;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> CoinGroup;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<class UCommonActionWidget> Glyph;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UCommonTextBlock> Verb;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> KeyRoom;
    UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UWidget> Command;

    /** Read across the action sheet from zero. Leave an event unmapped for the open task mark. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Journal", meta = (Categories = "GAS.Event", ClampMin = "0", ClampMax = "15"))
    TMap<FGameplayTag, int32> ActivityCells;

    MythicJournal::FTaskPress Press;

    void RefreshCommand(bool bFocused);
};

UCLASS()
class MYTHIC_API UMythicJournalPageWidget : public UMythicReadingPage {
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category = "Mythic|Journal")
    void SelectQuest(UMythicQuestDefinition *Quest);

    void SelectFaction(FMythicFactionId Faction);
    virtual bool TryHandleNestedBackAction() override;

protected:
    virtual void NativeOnInitialized() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Event) override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UPanelWidget> TaskList;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Hdr_Quests;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Hdr_Tasks;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Txt_QuestTitle;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Txt_QuestBody;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Txt_QuestState;
    UPROPERTY(BlueprintReadOnly, meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Txt_Empty;

    /** Start a new group after this many entries. Long text still wraps in the reading column. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Journal", meta = (ClampMin = "1", ClampMax = "12"))
    int32 LinesPerLeaf = 6;

    /** Task or deed on the right, with room for a count, coins and a follow command. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Journal") TSubclassOf<UMythicJournalLine> StepClass;

private:
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Card_Quests;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> LeadingSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> TrailingSpace;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UListView> Index;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class UMythicCollectionBar> Find;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> SheetNumber;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Title_Journal;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> IndexCount;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> EmptyState_Journal;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> DetailRail;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> ChapterQuill;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Chapter;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UWidget> Debt;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Bounty;

    UPROPERTY(Transient) FUserWidgetPool LinePool{*this};
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicJournalLeaf>> Leaves;
    UPROPERTY(Transient) TArray<TObjectPtr<UMythicJournalLine>> Steps;

    TArray<MythicJournal::FPage> Pages;
    TOptional<MythicJournal::FSubject> Selection;
    int32 Current = INDEX_NONE;
    TWeakObjectPtr<UMythicQuestJournalComponent> Journal;
    TWeakObjectPtr<UMythicReputationComponent> Reputation;
    TWeakObjectPtr<UObjectiveTracker> Tracker;
    bool bUpdating = false;
    bool bReadPending = false;

    UFUNCTION()
    void HandleJournalChanged();

    void ReadJournal();

    void Unbind();
    void AppendStanding();
    int32 FindPage(const MythicJournal::FSubject &Subject) const;
    void BuildIndex();
    UMythicJournalLine *FirstStep() const;
    void RefreshMatches(bool bRebuilt);
    void OnPageSelected(UObject *Item);
    void TurnTo(int32 Page);
    void ShowEntry(bool bTurning, bool bSearching = false);
    void Follow(UMythicJournalLine *Line);
    void OpenSubject(UObject *Item);
    UMythicJournalLine &LineAt(int32 Position);
};
