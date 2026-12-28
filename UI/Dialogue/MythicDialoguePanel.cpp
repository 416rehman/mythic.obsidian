// Copyright Stellar Games. All Rights Reserved.

#include "UI/Dialogue/MythicDialoguePanel.h"

#include "CommonTextBlock.h"
#include "Components/ListView.h"
#include "Components/ScrollBox.h"
#include "Components/Spacer.h"
#include "GameFramework/PlayerController.h"
#include "ICommonInputModule.h"
#include "Input/CommonUIInputTypes.h"
#include "UI/Widgets/MythicGoldAmount.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

#define LOCTEXT_NAMESPACE "MythicDialoguePanel"

void UMythicReplyRow::NativeOnListItemObjectSet(UObject *Object) {
    Super::NativeOnListItemObjectSet(Object);
    const auto &Reply = *CastChecked<UMythicReply>(Object);
    const auto &Option = Reply.Option;
    Breath->SetVisibility(Reply.bStartsGroup ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    const auto &Style = FMythicUIStyle::Get();
    const bool bLeave = Reply.Index == INDEX_NONE;
    const bool bService = Option.Tone == EMythicReplyTone::Service;
    auto Face = bLeave ? ExitStyle : OrdinaryStyle;
    if (bService) Face = ServiceStyle;
    if (Option.Tone == EMythicReplyTone::Company) Face = CompanyStyle;
    Answer->SetStyle(Face);
    FLinearColor Colour = bLeave ? Style.InkSubtle : Style.Ink;
    if (Option.Tone == EMythicReplyTone::Provocation) Colour = Style.Negative;
    if (bService) Colour = Style.Caution;
    Answer->SetColorAndOpacity(Option.bAvailable ? Colour : Style.InkSubtle);
    Answer->SetText(Option.Text);
    Cost->SetPrice(Option.Price, Option.bAvailable);
}

void UMythicDialoguePanel::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Choices->OnItemClicked().AddUObject(this, &ThisClass::Choose);
    if (const auto *Accept = ICommonInputModule::GetSettings().GetEnhancedInputClickAction()) {
        FBindUIActionArgs Args(Accept, true, FSimpleDelegate::CreateUObject(this, &ThisClass::Confirm));
        Args.InputMode = ECommonInputMode::Menu;
        ReplyBinding = RegisterUIActionBinding(Args);
        ReplyBinding.SetDisplayName(LOCTEXT("Choose", "Choose"));
    }
}

void UMythicDialoguePanel::ShowNode(UMythicDialogueComponent *Dialogue, const FMythicDialogueClientNode &Node) {
    if (!Dialogue || !Node.bActive || !IsActivated()) return;
    auto *PC = GetOwningPlayer();
    const bool bOpening = !OpenDialogue.IsValid();
    const bool bUpdate = !bOpening && DisplayedLine == Node.LineRevision;
    const bool bContinue = !bOpening && bChatting && Node.NodeId.IsEmpty();
    bChatting = Node.NodeId.IsEmpty();
    DisplayedLine = Node.LineRevision;
    if (bOpening) BeginReading(Node.PublicSpeaker);
    OpenDialogue = Dialogue;
    PendingRevision = INDEX_NONE;
    if (!bUpdate) {
        Speaker->SetText(Node.SpeakerName);
        Speaker->SetVisibility(Node.SpeakerName.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
        Line->SetText(Node.Line);
        Outcome->SetText(Node.Feedback);
        Outcome->SetVisibility(Node.Feedback.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
        if (!bOpening) {
            Transcript->ScrollToStart();
            Transcript->SetRenderOpacity(0.f);
            UMythicUIManagerSubsystem::Transition(Transcript, ESlateVisibility::Visible);
            UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
        }
    }

    const auto *Selected = Cast<UMythicReply>(Choices->GetSelectedItem());
    TArray<UMythicReply *> Replies;
    Replies.Reserve(Node.Choices.Num() + 1);
    const auto Group = [](EMythicReplyTone Tone) {
        return Tone == EMythicReplyTone::Company ? EMythicReplyTone::Service : Tone;
    };
    const auto Add = [&](const FMythicDialogueOption &Option, int32 Index) {
        const bool bBreak = !Replies.IsEmpty() && (Index == INDEX_NONE || Group(Replies.Last()->Option.Tone) != Group(Option.Tone));
        const auto *Found = Choices->GetListItems().FindByPredicate([&](const UObject *Item) {
            const auto *Row = CastChecked<UMythicReply>(Item);
            return Row->Option.FocusKey == Option.FocusKey && Row->bStartsGroup == bBreak;
        });
        auto *Reply = Found ? CastChecked<UMythicReply>(*Found) : NewObject<UMythicReply>(this);
        Reply->Option = Option;
        Reply->bStartsGroup = bBreak;
        Reply->Index = Index;
        Reply->Revision = Node.Revision;
        Replies.Add(Reply);
    };
    for (int32 Index = 0; Index < Node.Choices.Num(); ++Index) {
        if (!Node.Choices[Index].Text.IsEmpty()) Add(Node.Choices[Index], Index);
    }
    Add({LOCTEXT("Leave", "Leave conversation")}, INDEX_NONE);

    // Closing the stall must never turn Confirm into an invitation or a payment.
    const int32 Position = bContinue ? Replies.IndexOfByPredicate([Selected](const auto *Reply) {
        return Selected && Selected->Option.FocusKey == Reply->Option.FocusKey;
    }) : 0;
    const int32 Target = Position == INDEX_NONE ? Replies.Num() - 1 : Position;
    Choices->SetListItems(Replies);
    Choices->SetSelectedIndex(Target);
    Choices->ScrollIndexIntoView(Target);
    if (PC) {
        EntryOrList(Choices)->SetUserFocus(PC);
        Choices->NavigateToIndex(Target);
    }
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
    return EntryOrList(Choices);
}

void UMythicDialoguePanel::CloseFromServer() {
    OpenDialogue.Reset();
    DeactivateWidget();
}

void UMythicDialoguePanel::NativeOnDeactivated() {
    UMythicUIManagerSubsystem::CancelTransition(Transcript);
    Transcript->SetRenderOpacity(1.f);
    const auto Previous = OpenDialogue;
    OpenDialogue.Reset();
    Choices->ClearListItems();
    Super::NativeOnDeactivated();
    if (auto *Dialogue = Previous.Get()) Dialogue->ServerEndDialogue(Dialogue->GetCurrentNode().Conversation);
}

#undef LOCTEXT_NAMESPACE
