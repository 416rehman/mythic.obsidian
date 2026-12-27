// Copyright Stellar Games. All Rights Reserved.

#include "MythicJournalPageWidget.h"

#include "Blueprint/WidgetTree.h"
#include "CommonTextBlock.h"
#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "GameFramework/PlayerController.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "UI/MythicUIStyle.h"
#include "World/LivingWorld/LivingWorldReplication.h"

void UMythicQuestClickProxy::HandleClicked() {
    if (UMythicJournalPageWidget *Owner = Page.Get()) {
        if (Quest) Owner->SelectQuest(Quest);
        else Owner->SelectFaction(Faction);
    }
}


void UMythicJournalPageWidget::NativeConstruct() {
    if (!bPoolsBuilt) {
        bPoolsBuilt = true;

        if (QuestList) {
            for (int32 i = 0; i < PrewarmQuestCount; ++i) {
                GetOrCreateQuestRow(i);
            }
        }
        if (TaskList) {
            for (int32 i = 0; i < PrewarmTaskCount; ++i) {
                GetOrCreateTaskRow(i);
            }
        }
    }

    Super::NativeConstruct();
}

void UMythicJournalPageWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    Bind();
    RefreshQuestList();
    RefreshDetail();
}

void UMythicJournalPageWidget::NativeOnDeactivated() {
    Unbind();
    Super::NativeOnDeactivated();
}

void UMythicJournalPageWidget::NativeDestruct() {
    Unbind();
    Super::NativeDestruct();
}

UMythicQuestJournalComponent *UMythicJournalPageWidget::GetJournal() const {
    if (const APlayerController *PC = GetOwningPlayer()) {
        if (AMythicPlayerState *PS = PC->GetPlayerState<AMythicPlayerState>()) {
            return PS->GetQuestJournal();
        }
    }
    return nullptr;
}

UObjectiveTracker *UMythicJournalPageWidget::GetTracker() const {
    if (const AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwningPlayer())) {
        return PC->GetObjectiveTracker();
    }
    return nullptr;
}

UMythicReputationComponent *UMythicJournalPageWidget::GetReputation() const {
    const auto *PC = GetOwningPlayer();
    const auto *PS = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    return PS ? PS->GetReputation() : nullptr;
}

void UMythicJournalPageWidget::Bind() {
    if (bBound) {
        return;
    }
    if (UMythicQuestJournalComponent *Journal = GetJournal()) {
        Journal->OnQuestsChanged.AddDynamic(this, &UMythicJournalPageWidget::HandleJournalChanged);
    }
    if (UObjectiveTracker *Tracker = GetTracker()) {
        Tracker->OnObjectivesChanged.AddDynamic(this, &UMythicJournalPageWidget::HandleJournalChanged);
    }
    if (auto *Reputation = GetReputation()) {
        ReputationHandle = Reputation->OnChanged.AddUObject(this, &UMythicJournalPageWidget::HandleJournalChanged);
    }
    bBound = true;
}

void UMythicJournalPageWidget::Unbind() {
    if (!bBound) {
        return;
    }
    if (UMythicQuestJournalComponent *Journal = GetJournal()) {
        Journal->OnQuestsChanged.RemoveDynamic(this, &UMythicJournalPageWidget::HandleJournalChanged);
    }
    if (UObjectiveTracker *Tracker = GetTracker()) {
        Tracker->OnObjectivesChanged.RemoveDynamic(this, &UMythicJournalPageWidget::HandleJournalChanged);
    }
    if (auto *Reputation = GetReputation()) {
        Reputation->OnChanged.Remove(ReputationHandle);
    }
    bBound = false;
}

void UMythicJournalPageWidget::HandleJournalChanged() {
    RefreshQuestList();
    RefreshDetail();
}


FMythicJournalQuestRow &UMythicJournalPageWidget::GetOrCreateQuestRow(int32 Index) {
    if (QuestPool.IsValidIndex(Index)) {
        return QuestPool[Index];
    }

    FMythicJournalQuestRow Row;
    UCommonTextBlock *Title = nullptr;
    UCommonTextBlock *State = nullptr;
    Row.Button = FMythicUIStyle::MakeButton(this, EMythicTextRole::Body, Title, &State);
    Row.Title = Title;
    Row.State = State;

    Row.Proxy = NewObject<UMythicQuestClickProxy>(this);
    Row.Proxy->Page = this;
    FMythicUIStyle::BindButtonClicked(Row.Button, Row.Proxy,
                                      GET_FUNCTION_NAME_CHECKED(UMythicQuestClickProxy, HandleClicked));

    Row.Button->SetVisibility(ESlateVisibility::Collapsed);
    QuestList->AddChild(Row.Button);

    QuestPool.Add(Row);
    return QuestPool.Last();
}

FMythicJournalTaskRow &UMythicJournalPageWidget::GetOrCreateTaskRow(int32 Index) {
    if (TaskPool.IsValidIndex(Index)) {
        return TaskPool[Index];
    }

    FMythicJournalTaskRow Row;
    Row.Text = FMythicUIStyle::MakeText(this, EMythicTextRole::Body);
    Row.Text->SetVisibility(ESlateVisibility::Collapsed);
    TaskList->AddChild(Row.Text);

    TaskPool.Add(Row);
    return TaskPool.Last();
}


FText UMythicJournalPageWidget::DescribeState(EMythicQuestState State) {
    switch (State) {
        case EMythicQuestState::Active:
            return NSLOCTEXT("Mythic", "QuestActive", "In hand");
        case EMythicQuestState::Completed:
            return NSLOCTEXT("Mythic", "QuestDone", "Done");
        case EMythicQuestState::Failed:
            return NSLOCTEXT("Mythic", "QuestFailed", "Lost");
        default:
            return NSLOCTEXT("Mythic", "QuestNotStarted", "Not begun");
    }
}

void UMythicJournalPageWidget::RefreshQuestList() {
    if (!QuestList) {
        return;
    }
    const UMythicQuestJournalComponent *Journal = GetJournal();
    const TArray<FMythicQuestJournalEntry> Entries =
        Journal ? Journal->GetQuests() : TArray<FMythicQuestJournalEntry>();

    TArray<const FMythicQuestJournalEntry *> Ordered;
    Ordered.Reserve(Entries.Num());
    for (const FMythicQuestJournalEntry &E : Entries) {
        if (E.Quest) {
            Ordered.Add(&E);
        }
    }
    Ordered.Sort([](const FMythicQuestJournalEntry &A, const FMythicQuestJournalEntry &B) {
        const auto Rank = [](EMythicQuestState S) {
            return S == EMythicQuestState::Active ? 0 : (S == EMythicQuestState::NotStarted ? 1 : 2);
        };
        const int32 RA = Rank(A.State);
        const int32 RB = Rank(B.State);
        if (RA != RB) {
            return RA < RB;
        }
        return A.Quest->JournalTitle.CompareTo(B.Quest->JournalTitle) < 0;
    });

    int32 Used = 0;
    bool bSelectionStillListed = false;
    for (const FMythicQuestJournalEntry *E : Ordered) {
        FMythicJournalQuestRow &Row = GetOrCreateQuestRow(Used++);
        Row.Proxy->Quest = E->Quest;
        const bool bActive = (E->State == EMythicQuestState::Active);
        Row.Title->SetText(E->Quest->JournalTitle);
        Row.Title->SetColorAndOpacity(FSlateColor(bActive ? FMythicUIStyle::Get().Ink
                                                          : FMythicUIStyle::Get().InkSubtle));
        FMythicUIStyle::SetOptionalText(Row.State, DescribeState(E->State),
                                        bActive ? FMythicUIStyle::Get().Caution : FMythicUIStyle::Get().InkSubtle);
        Row.Button->SetVisibility(ESlateVisibility::Visible);

        if (E->Quest == SelectedQuest) {
            bSelectionStillListed = true;
        }
    }

    const int32 Quests = Used;
    if (Hdr_Quests) Hdr_Quests->SetVisibility(Quests > 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Used = AddFactionRows(Used);
    for (int32 i = Used; i < QuestPool.Num(); ++i) {
        QuestPool[i].Button->SetVisibility(ESlateVisibility::Collapsed);
        QuestPool[i].Proxy->Quest = nullptr;
    }

    const auto *Reputation = GetReputation();
    if (SelectedFaction.IsValid() && (!Reputation || !Reputation->Find(SelectedFaction))) SelectedFaction = {};
    if (!bSelectionStillListed && !SelectedFaction.IsValid()) {
        SelectedQuest = Quests > 0 ? Ordered[0]->Quest : nullptr;
        if (!SelectedQuest && Used > 0) SelectedFaction = QuestPool[0].Proxy->Faction;
    }

    const bool bEmpty = Used == 0;
    if (Txt_Empty) {
        Txt_Empty->SetText(NSLOCTEXT("Mythic", "JournalEmpty",
                                     "Undertakings you accept are written here, with what remains of each."));
        Txt_Empty->SetVisibility(bEmpty ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    FMythicUIStyle::ShowEmptyState(this, TEXT("EmptyState_Journal"), bEmpty);
    if (UWidget *Detail = GetWidgetFromName(TEXT("DetailRail"))) {
        Detail->SetVisibility(bEmpty ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
    }
}

void UMythicJournalPageWidget::RefreshDetail() {
    if (SelectedFaction.IsValid()) {
        ShowFaction();
        return;
    }
    const UMythicQuestDefinition *Quest = SelectedQuest;

    if (Hdr_Tasks) Hdr_Tasks->SetText(NSLOCTEXT("Mythic", "JournalTasks", "What remains"));
    if (Txt_QuestTitle) {
        Txt_QuestTitle->SetText(Quest ? Quest->JournalTitle
                                      : NSLOCTEXT("Mythic", "JournalNoQuestTitle", "Nothing taken on"));
    }
    if (Txt_QuestBody) {
        Txt_QuestBody->SetText(Quest ? Quest->JournalText
                                     : NSLOCTEXT("Mythic", "JournalNoQuestBody",
                                                 "Undertakings you accept are written here, with what remains of each."));
    }
    if (Txt_QuestState) {
        const UMythicQuestJournalComponent *Journal = GetJournal();
        Txt_QuestState->SetText(Quest && Journal ? DescribeState(Journal->GetQuestState(Quest)) : FText::GetEmpty());
    }

    if (!TaskList) {
        return;
    }

    const UObjectiveTracker *Tracker = GetTracker();
    int32 Used = 0;
    if (Quest) {
        for (const TObjectPtr<UObjectiveDefinition> &Task : Quest->Tasks) {
            if (!Task) {
                continue;
            }
            FObjectiveProgress Prog;
            const bool bTracked = Tracker && Tracker->FindObjectiveProgress(Task.Get(), Prog);
            const bool bDone = bTracked && Prog.bCompleted;

            FText Line = Task->DisplayText;
            if (bTracked && !bDone && Task->RequiredCount > 1) {
                Line = FText::Format(NSLOCTEXT("Mythic", "TaskProgress", "{0}   {1}/{2}"), Line,
                                     FText::AsNumber(Prog.CurrentCount), FText::AsNumber(Task->RequiredCount));
            }
            const auto &Style = FMythicUIStyle::Get();
            ShowLine(Used++, Line, bDone ? Style.Positive : bTracked ? Style.Ink : Style.InkSubtle);
        }
    }
    HideLinesFrom(Used);
}

void UMythicJournalPageWidget::ShowLine(int32 Index, const FText &Line, const FLinearColor &Colour) {
    auto &Row = GetOrCreateTaskRow(Index);
    Row.Text->SetText(Line);
    Row.Text->SetColorAndOpacity(FSlateColor(Colour));
    Row.Text->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UMythicJournalPageWidget::HideLinesFrom(int32 Index) {
    for (; Index < TaskPool.Num(); ++Index) TaskPool[Index].Text->SetVisibility(ESlateVisibility::Collapsed);
}

FText UMythicJournalPageWidget::NameFaction(FMythicFactionId Faction) const {
    const auto *World = AMythicLivingWorldReplicator::ForWorld(GetWorld());
    const auto *Known = World ? World->GetFactionProxy(Faction) : nullptr;
    return Known ? Known->DisplayName : NSLOCTEXT("Mythic", "UnknownFaction", "Unknown people");
}

int32 UMythicJournalPageWidget::AddFactionRows(int32 Used) {
    const auto *Reputation = GetReputation();
    const auto Rows = Reputation ? Reputation->GetRows() : TConstArrayView<FMythicReputationRow>();
    if (!StandingHeading) {
        StandingHeading = FMythicUIStyle::MakeText(this, EMythicTextRole::Heading);
        StandingHeading->SetText(NSLOCTEXT("Mythic", "JournalStanding", "Standing"));
    }
    StandingHeading->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    if (Rows.IsEmpty()) return Used;
    // The heading and the rows below it move behind however many quests there are.
    QuestList->RemoveChild(StandingHeading);
    QuestList->AddChild(StandingHeading);

    const auto &Style = FMythicUIStyle::Get();
    for (const auto &Known : Rows) {
        auto &Row = GetOrCreateQuestRow(Used++);
        QuestList->RemoveChild(Row.Button);
        QuestList->AddChild(Row.Button);
        Row.Proxy->Quest = nullptr;
        Row.Proxy->Faction = Known.Faction;
        const auto &Word = Reputation->GetWord(Known.Faction);
        Row.Title->SetText(NameFaction(Known.Faction));
        Row.Title->SetColorAndOpacity(FSlateColor(Style.Ink));
        const auto State = Known.bWanted ? NSLOCTEXT("Mythic", "FactionWanted", "Wanted")
            : Known.Bounty > 0 ? FText::Format(NSLOCTEXT("Mythic", "FactionBounty", "{0}, {1} {1}|plural(one=coin,other=coins) owed"), Word.Name, Known.Bounty) : Word.Name;
        FMythicUIStyle::SetOptionalText(Row.State, State, Known.bWanted || Word.Stance == EMythicStance::Hostile ? Style.Negative
            : Known.Bounty > 0 ? Style.Caution : Word.Stance == EMythicStance::Friendly ? Style.Positive : Style.InkSubtle);
        Row.Button->SetVisibility(ESlateVisibility::Visible);
    }
    return Used;
}

void UMythicJournalPageWidget::ShowFaction() {
    const auto &Style = FMythicUIStyle::Get();
    const auto &Known = *GetReputation()->Find(SelectedFaction);
    const auto &Word = GetReputation()->GetWord(SelectedFaction);
    if (Txt_QuestTitle) Txt_QuestTitle->SetText(NameFaction(SelectedFaction));
    if (Txt_QuestState) Txt_QuestState->SetText(Word.Name);
    if (Hdr_Tasks) Hdr_Tasks->SetText(NSLOCTEXT("Mythic", "JournalDeeds", "What they remember"));
    if (Txt_QuestBody) {
        Txt_QuestBody->SetText(Known.Bounty > 0
            ? FText::Format(Known.bWanted
                ? NSLOCTEXT("Mythic", "BountyWanted", "Their guards are after you for {0} {0}|plural(one=coin,other=coins). Give yourself up to one of them, or stay out of sight.")
                : NSLOCTEXT("Mythic", "BountyOwed", "You owe them {0} {0}|plural(one=coin,other=coins). Pay one of their guards before they come for it."), Known.Bounty)
            : NSLOCTEXT("Mythic", "BountyNone", "You owe them nothing."));
    }
    if (!TaskList) return;
    int32 Used = 0;
    for (const auto &Deed : Known.Deeds) {
        const auto Name = UMythicRelationsAndLawSettings::Get().NameDeed(Deed);
        if (Name.IsEmpty()) continue;
        FNumberFormattingOptions Signed;
        Signed.SetAlwaysSign(true).SetMaximumFractionalDigits(0);
        const auto Points = FText::AsNumber(Deed.Standing, &Signed);
        const auto Line = Deed.Coins > 0 ? FText::Format(NSLOCTEXT("Mythic", "DeedPriced", "{0}   {1} standing, {2} coins"), Name, Points, Deed.Coins)
            : FText::Format(NSLOCTEXT("Mythic", "Deed", "{0}   {1} standing"), Name, Points);
        ShowLine(Used++, Line, Deed.Standing < 0.f ? Style.Negative : Style.Positive);
    }
    if (!Used) ShowLine(Used++, NSLOCTEXT("Mythic", "NoDeeds", "They remember nothing in particular."), Style.InkSubtle);
    HideLinesFrom(Used);
}

void UMythicJournalPageWidget::SelectFaction(FMythicFactionId Faction) {
    SelectedQuest = nullptr;
    SelectedFaction = Faction;
    RefreshDetail();
}

void UMythicJournalPageWidget::SelectQuest(UMythicQuestDefinition *Quest) {
    if (SelectedQuest == Quest) {
        return;
    }
    SelectedFaction = {};
    SelectedQuest = Quest;
    RefreshDetail();
}
