// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonActivatableWidget.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicJournalPageWidget.generated.h"

class UButton;
class UCommonTextBlock;
class UMythicJournalPageWidget;
class UMythicQuestDefinition;
class UMythicQuestJournalComponent;
class UMythicReputationComponent;
class UObjectiveTracker;
class UPanelWidget;

UCLASS()
class MYTHIC_API UMythicQuestClickProxy : public UObject {
    GENERATED_BODY()

public:
    UPROPERTY()
    TWeakObjectPtr<UMythicJournalPageWidget> Page;

    /** Null for a row that shows a faction. */
    UPROPERTY()
    TObjectPtr<UMythicQuestDefinition> Quest;

    FMythicFactionId Faction;

    UFUNCTION()
    void HandleClicked();
};

USTRUCT()
struct FMythicJournalQuestRow {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UWidget> Button;

    UPROPERTY()
    TObjectPtr<UCommonTextBlock> Title;

    UPROPERTY()
    TObjectPtr<UCommonTextBlock> State;

    UPROPERTY()
    TObjectPtr<UMythicQuestClickProxy> Proxy;
};

USTRUCT()
struct FMythicJournalTaskRow {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UCommonTextBlock> Text;
};

UCLASS()
class MYTHIC_API UMythicJournalPageWidget : public UCommonActivatableWidget {
    GENERATED_BODY()

public:
    /** Show a quest in the detail pane. Called by a row's click proxy. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Journal")
    void SelectQuest(UMythicQuestDefinition *Quest);

    /** Shows what a faction thinks of the player, and why. */
    void SelectFaction(FMythicFactionId Faction);

protected:
    virtual void NativeConstruct() override;
    virtual void NativeOnActivated() override;
    virtual void NativeOnDeactivated() override;
    virtual void NativeDestruct() override;

    /** Quest rows go here, followed by a row for each faction that knows the player. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> QuestList;

    /** Stands above the quests and hides when there are none. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Hdr_Quests;

    /** Says what the lines below it are. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Hdr_Tasks;

    /** Task lines for the selected quest go here, or the deeds that a faction remembers. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UPanelWidget> TaskList;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_QuestTitle;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_QuestBody;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_QuestState;

    /** Shown when the player has no quests at all. */
    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_Empty;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Journal", meta = (ClampMin = "0"))
    int32 PrewarmQuestCount = 24;

    UPROPERTY(EditDefaultsOnly, Category = "Mythic|Journal", meta = (ClampMin = "0"))
    int32 PrewarmTaskCount = 12;

private:
    UMythicQuestJournalComponent *GetJournal() const;
    UObjectiveTracker *GetTracker() const;
    UMythicReputationComponent *GetReputation() const;
    FText NameFaction(FMythicFactionId Faction) const;

    void Bind();
    void Unbind();

    UFUNCTION()
    void HandleJournalChanged();

    void RefreshQuestList();
    /** Adds the faction rows after the first Used rows and returns how many are in use then. */
    int32 AddFactionRows(int32 Used);
    void RefreshDetail();
    void ShowFaction();
    void ShowLine(int32 Index, const FText &Line, const FLinearColor &Colour);
    void HideLinesFrom(int32 Index);

    FMythicJournalQuestRow &GetOrCreateQuestRow(int32 Index);
    FMythicJournalTaskRow &GetOrCreateTaskRow(int32 Index);

    static FText DescribeState(EMythicQuestState State);

    UPROPERTY()
    TArray<FMythicJournalQuestRow> QuestPool;

    UPROPERTY()
    TArray<FMythicJournalTaskRow> TaskPool;

    UPROPERTY()
    TObjectPtr<UMythicQuestDefinition> SelectedQuest;

    /** Valid while the detail pane shows a faction instead of a quest. */
    FMythicFactionId SelectedFaction;

    /** Stands between the quests and the factions. */
    UPROPERTY()
    TObjectPtr<UCommonTextBlock> StandingHeading;

    FDelegateHandle ReputationHandle;

    bool bBound = false;
    bool bPoolsBuilt = false;
};
