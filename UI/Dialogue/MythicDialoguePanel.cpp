// Copyright Stellar Games. All Rights Reserved.

#include "UI/Dialogue/MythicDialoguePanel.h"

#include "CommonTextBlock.h"
#include "Components/ListView.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "GameFramework/PlayerController.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/MythicControlsComponent.h"
#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "Player/MythicLocalPlayer.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "World/Entity/MythicEntityPresentationView.h"

#define LOCTEXT_NAMESPACE "MythicDialoguePanel"

void UMythicReplyRow::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    Answer->SetText(CastChecked<UMythicReply>(Object)->Text);
}

UMythicDialoguePanel::UMythicDialoguePanel(const FObjectInitializer &Initializer) : Super(Initializer) {
    InputConfig = EMythicWidgetInputMode::Menu;
    bIsBackHandler = true;
    SetIsFocusable(true);
}

void UMythicDialoguePanel::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Conversation->SetWidthOverride(FMythicUIStyle::Get().DialogueWidth);
    Choices->OnItemClicked().AddUObject(this, &ThisClass::Choose);
    if (const auto *Accept = ICommonInputModule::GetSettings().GetEnhancedInputClickAction()) {
        FBindUIActionArgs Args(Accept, true, FSimpleDelegate::CreateUObject(this, &ThisClass::Confirm));
        Args.InputMode = ECommonInputMode::Menu;
        ReplyBinding = RegisterUIActionBinding(Args);
        ReplyBinding.SetDisplayName(LOCTEXT("Reply", "Reply"));
    }
}

void UMythicDialoguePanel::ShowNode(UMythicDialogueComponent *Dialogue, const FMythicDialogueClientNode &Node) {
    if (!Dialogue || !Node.bActive || !IsActivated()) return;
    auto *PC = GetOwningPlayer();
    const bool bOpening = !OpenDialogue.IsValid();
    if (bOpening && PC) {
        if (auto *Controls = PC->FindComponentByClass<UMythicControlsComponent>()) Controls->CancelHeldInput();
    }
    const FMythicEntityPresentationView Person(GetWorld(), Node.PublicSpeaker);
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer()); Local && Person.IsVisible()) {
        const FVector Point = Person.GetPresentationAnchorWorldLocation() - FVector::UpVector * FMythicUIStyle::Get().SpeakerDrop;
        Local->FrameConversation(*this, Point, Node.PublicSpeaker);
    }
    OpenDialogue = Dialogue;
    PendingRevision = INDEX_NONE;
    Speaker->SetText(Node.SpeakerName);
    Speaker->SetVisibility(Node.SpeakerName.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Line->SetText(Node.Line);
    Outcome->SetText(Node.Feedback);
    Outcome->SetVisibility(Node.Feedback.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Transcript->ScrollToStart();

    TArray<UMythicReply *> Replies;
    Replies.Reserve(Node.ChoiceTexts.Num() + 1);
    for (int32 Index = 0; Index < Node.ChoiceTexts.Num(); ++Index) {
        if (Node.ChoiceTexts[Index].IsEmpty()) continue;
        auto *Reply = NewObject<UMythicReply>(this);
        Reply->Text = Node.ChoiceTexts[Index];
        Reply->Index = Index;
        Reply->Revision = Node.Revision;
        Replies.Add(Reply);
    }
    auto *Leave = NewObject<UMythicReply>(this);
    Leave->Text = LOCTEXT("Leave", "Leave conversation");
    Leave->Revision = Node.Revision;
    Replies.Add(Leave);
    Choices->SetListItems(Replies);
    Choices->SetSelectedIndex(0);
    Choices->ScrollIndexIntoView(0);
    if (PC) Choices->SetUserFocus(PC);
    const auto *Settings = UMythicUserSettings::Get();
    if (Read && (!Settings || !Settings->GetReducedInterfaceMotion())) PlayAnimation(Read);
    UMythicInterfaceAudioSubsystem::Respond(this, bOpening ? EMythicInterfaceSound::Open : EMythicInterfaceSound::Page);
}

void UMythicDialoguePanel::Choose(UObject *Object) {
    auto *Dialogue = OpenDialogue.Get();
    const auto *Reply = Cast<UMythicReply>(Object);
    if (!IsActivated() || !Dialogue || !Reply || Reply->Revision != Dialogue->GetCurrentNode().Revision) return;
    if (Reply->Index == INDEX_NONE) {
        DeactivateWidget();
        return;
    }
    if (PendingRevision == Reply->Revision) return;
    PendingRevision = Reply->Revision;
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Accept);
    Dialogue->ServerPickChoice(Reply->Index, Reply->Revision);
}

void UMythicDialoguePanel::Confirm() {
    Choose(Choices->GetSelectedItem());
}

UWidget *UMythicDialoguePanel::NativeGetDesiredFocusTarget() const {
    return Choices;
}

FReply UMythicDialoguePanel::NativeOnAnalogValueChanged(const FGeometry &Geometry, const FAnalogInputEvent &Event) {
    if (Event.GetKey() == EKeys::Gamepad_RightY && FMath::Abs(Event.GetAnalogValue()) > FMythicUIStyle::Get().DetailStickThreshold) {
        const float Offset = Transcript->GetScrollOffset() - Event.GetAnalogValue() * FMythicUIStyle::Get().DetailScrollSpeed * GetWorld()->GetDeltaSeconds();
        Transcript->SetScrollOffset(FMath::Clamp(Offset, 0.f, Transcript->GetScrollOffsetOfEnd()));
        return FReply::Handled();
    }
    return Super::NativeOnAnalogValueChanged(Geometry, Event);
}

void UMythicDialoguePanel::CloseFromServer() {
    OpenDialogue.Reset();
    DeactivateWidget();
}

void UMythicDialoguePanel::NativeOnDeactivated() {
    if (auto *Local = Cast<UMythicLocalPlayer>(GetOwningLocalPlayer())) Local->ReleaseMenuView(*this);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    const auto Previous = OpenDialogue;
    OpenDialogue.Reset();
    Choices->ClearListItems();
    Super::NativeOnDeactivated();
    if (auto *Dialogue = Previous.Get()) Dialogue->ServerEndDialogue(Dialogue->GetCurrentNode().Revision);
}

#undef LOCTEXT_NAMESPACE
