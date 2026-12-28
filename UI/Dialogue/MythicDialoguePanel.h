// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "UI/Dialogue/MythicSpeakerPage.h"
#include "UI/Widgets/MythicListEntry.h"
#include "MythicDialoguePanel.generated.h"

class UCommonTextBlock;
class UListView;
class UMythicGoldAmount;
class UCommonTextStyle;

UCLASS()
class MYTHIC_API UMythicReply : public UObject {
    GENERATED_BODY()

public:
    FMythicDialogueOption Option;
    bool bStartsGroup = false;
    int32 Index = INDEX_NONE;
    int32 Revision = 0;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicReplyRow : public UMythicListEntry {
    GENERATED_BODY()

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<class USpacer> Breath;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Answer;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UMythicGoldAmount> Cost;
    /** Use a stronger weight for practical help and trade. */
    UPROPERTY(EditDefaultsOnly, Category = "Dialogue") TSubclassOf<UCommonTextStyle> ServiceStyle;
    /** Use a quieter text style for leaving the conversation without replying. */
    UPROPERTY(EditDefaultsOnly, Category = "Dialogue") TSubclassOf<UCommonTextStyle> ExitStyle;

    /** Text style for ordinary responses, including story choices and greetings. */
    UPROPERTY(EditDefaultsOnly, Category = "Dialogue") TSubclassOf<UCommonTextStyle> OrdinaryStyle;
    /** Distinguishes inviting a companion or parting ways from a social remark. */
    UPROPERTY(EditDefaultsOnly, Category = "Dialogue") TSubclassOf<UCommonTextStyle> CompanyStyle;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicDialoguePanel : public UMythicSpeakerPage {
    GENERATED_BODY()

public:
    void ShowNode(UMythicDialogueComponent *Dialogue, const FMythicDialogueClientNode &Node);
    void CloseFromServer();

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Speaker;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Line;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Outcome;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Choices;

private:
    void Choose(UObject *Object);
    void Confirm();
    TWeakObjectPtr<UMythicDialogueComponent> OpenDialogue;
    int32 PendingRevision = INDEX_NONE;
    int32 DisplayedLine = INDEX_NONE;
    bool bChatting = false;
    FUIActionBindingHandle ReplyBinding;
};
