#pragma once

#include "UI/MythicActivatableWidget.h"
#include "MythicDialoguePanel.generated.h"

class UMythicDialogueComponent;
class UVerticalBox;
struct FMythicDialogueClientNode;

UCLASS()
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

private:
    void AddButton(const FText &Label, TFunction<void()> OnSelect);

    UPROPERTY(Transient)
    TObjectPtr<UVerticalBox> Contents;

    TWeakObjectPtr<UWidget> FirstButton;
    TWeakObjectPtr<UMythicDialogueComponent> OpenDialogue;
};
