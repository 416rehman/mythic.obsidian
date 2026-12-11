#include "UI/Dialogue/MythicDialoguePanel.h"

#include "Blueprint/WidgetTree.h"
#include "CommonBorder.h"
#include "CommonTextBlock.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "UI/MythicUIStyle.h"
#include "UI/Widgets/MythicBoundActionButton.h"

#define LOCTEXT_NAMESPACE "MythicDialoguePanel"

namespace {
constexpr float DialoguePanelWidth = 580.0f;
}

UMythicDialoguePanel::UMythicDialoguePanel(const FObjectInitializer &Initializer) : Super(Initializer) {
    InputConfig = EMythicWidgetInputMode::Menu;
    bIsBackHandler = true;
    SetIsFocusable(true);
}

void UMythicDialoguePanel::NativeOnInitialized() {
    Super::NativeOnInitialized();
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    UOverlay *Root = WidgetTree->ConstructWidget<UOverlay>();
    WidgetTree->RootWidget = Root;
    USizeBox *Width = WidgetTree->ConstructWidget<USizeBox>();
    Width->SetWidthOverride(DialoguePanelWidth);
    UOverlaySlot *Placement = Root->AddChildToOverlay(Width);
    Placement->SetHorizontalAlignment(HAlign_Center);
    Placement->SetVerticalAlignment(VAlign_Center);

    UCommonBorder *Panel = WidgetTree->ConstructWidget<UCommonBorder>();
    if (UClass *BorderStyle = Style.PanelBorderStyle.LoadSynchronous()) {
        Panel->SetStyle(BorderStyle);
    } else {
        Panel->SetBrushColor(Style.Surface);
    }
    Panel->SetPadding(FMargin(Style.SpaceL));
    Width->SetContent(Panel);
    Contents = WidgetTree->ConstructWidget<UVerticalBox>();
    Panel->SetContent(Contents);
}

void UMythicDialoguePanel::ShowNode(UMythicDialogueComponent *Dialogue, const FMythicDialogueClientNode &Node) {
    if (!Contents || !Dialogue) {
        return;
    }
    APlayerController *PC = GetOwningPlayer();
    if (!OpenDialogue.IsValid() && PC) {
        if (UMythicControlsComponent *Controls = PC->FindComponentByClass<UMythicControlsComponent>()) {
            Controls->CancelHeldInput();
        }
    }
    OpenDialogue = Dialogue;
    Contents->ClearChildren();
    FirstButton.Reset();

    UCommonTextBlock *Line = FMythicUIStyle::MakeText(this, EMythicTextRole::Body);
    Line->SetAutoWrapText(true);
    Line->SetText(Node.Line);
    Contents->AddChildToVerticalBox(Line);
    if (!Node.Feedback.IsEmpty()) {
        UCommonTextBlock *Feedback = FMythicUIStyle::MakeText(this, EMythicTextRole::Subtle);
        Feedback->SetAutoWrapText(true);
        Feedback->SetText(Node.Feedback);
        Contents->AddChildToVerticalBox(Feedback);
    }
    for (int32 Index = 0; Index < Node.ChoiceTexts.Num() && Node.ChoiceIndices.IsValidIndex(Index); ++Index) {
        AddButton(Node.ChoiceTexts[Index], [WeakDialogue = OpenDialogue, NodeId = Node.NodeId,
                  Choice = Node.ChoiceIndices[Index], Revision = Node.Revision]() {
            if (UMythicDialogueComponent *Component = WeakDialogue.Get()) {
                Component->ServerPickChoice(NodeId, Choice, Revision);
            }
        });
    }
    AddButton(LOCTEXT("Leave", "Leave conversation"), [this]() { DeactivateWidget(); });
    if (PC) {
        NativeGetDesiredFocusTarget()->SetUserFocus(PC);
    }
}

void UMythicDialoguePanel::AddButton(const FText &Label, TFunction<void()> OnSelect) {
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    UClass *ButtonClass = Style.ActionButtonClass.LoadSynchronous();
    if (!ButtonClass) {
        return;
    }
    UMythicBoundActionButton *Button = WidgetTree->ConstructWidget<UMythicBoundActionButton>(ButtonClass);
    if (UClass *ButtonStyle = Style.SecondaryActionButtonStyle.LoadSynchronous()) {
        Button->SetStyle(ButtonStyle);
    }
    Button->SetActionBarPromptOnly(false);
    Button->SetLabelOverride(Label);
    Button->OnClicked().AddLambda([Select = MoveTemp(OnSelect)]() { Select(); });
    Contents->AddChildToVerticalBox(Button)->SetPadding(FMargin(0.0f, Style.SpaceS, 0.0f, 0.0f));
    if (!FirstButton.IsValid()) {
        FirstButton = Button;
    }
}

UWidget *UMythicDialoguePanel::NativeGetDesiredFocusTarget() const {
    return FirstButton.IsValid() ? FirstButton.Get() : const_cast<UMythicDialoguePanel *>(this);
}

void UMythicDialoguePanel::CloseFromServer() {
    OpenDialogue.Reset();
    DeactivateWidget();
}

void UMythicDialoguePanel::NativeOnDeactivated() {
    const TWeakObjectPtr<UMythicDialogueComponent> Previous = OpenDialogue;
    OpenDialogue.Reset();
    Super::NativeOnDeactivated();
    if (UMythicDialogueComponent *Dialogue = Previous.Get()) {
        Dialogue->ServerEndDialogue();
    }
}

#undef LOCTEXT_NAMESPACE
