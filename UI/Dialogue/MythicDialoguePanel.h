// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "UI/MythicActivatableWidget.h"
#include "UI/Widgets/MythicListEntry.h"
#include "MythicDialoguePanel.generated.h"

class UCommonTextBlock;
class UListView;
class UMythicDialogueComponent;
class UScrollBox;
class USizeBox;
struct FMythicDialogueClientNode;

/** A response carries only the index and revision of the line the local player actually read. */
UCLASS()
class MYTHIC_API UMythicReply : public UObject {
    GENERATED_BODY()

public:
    FText Text;
    int32 Index = INDEX_NONE;
    int32 Revision = 0;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicReplyRow : public UMythicListEntry {
    GENERATED_BODY()

protected:
    virtual void NativeOnListItemObjectSet(UObject *Object) override;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Answer;
};

UCLASS(Abstract, meta = (DisableNativeTick))
class MYTHIC_API UMythicDialoguePanel : public UMythicActivatableWidget {
    GENERATED_BODY()

public:
    UMythicDialoguePanel(const FObjectInitializer &Initializer);
    void ShowNode(UMythicDialogueComponent *Dialogue, const FMythicDialogueClientNode &Node);
    void CloseFromServer();

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeOnDeactivated() override;
    virtual UWidget *NativeGetDesiredFocusTarget() const override;
    virtual FReply NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) override;

    UPROPERTY(meta = (BindWidget)) TObjectPtr<USizeBox> Conversation;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Speaker;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Line;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UCommonTextBlock> Outcome;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UScrollBox> Transcript;
    UPROPERTY(meta = (BindWidget)) TObjectPtr<UListView> Choices;
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional)) TObjectPtr<UWidgetAnimation> Read;

private:
    void Choose(UObject *Object);
    void Confirm();
    TWeakObjectPtr<UMythicDialogueComponent> OpenDialogue;
    int32 PendingRevision = INDEX_NONE;
    FUIActionBindingHandle ReplyBinding;
};
