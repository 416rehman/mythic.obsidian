
#include "MythicDialogueComponent.h"

#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Vendor/MythicWorldVendors.h"
#include "MythicDialogueCore.h"
#include "MythicDialogueGraphTypes.h"
#include "Mythic.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Algo/StableSort.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicReputationComponent.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Narrative/MythicNarrativeImportSubsystem.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Narrative/MythicNarrativeGrant.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicStorylineDefinition.h"
#include "Player/MythicPlayerState.h"
#include "UI/Dialogue/MythicDialoguePanel.h"
#include "UI/MythicHUDLayout.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"

#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "PrimaryGameLayout.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/MythicPeople.h"

#define LOCTEXT_NAMESPACE "MythicDialogue"

namespace {
FText FindPersonName(const UWorld &World, const FMythicEntityId &Id) {
    const auto *Players = World.GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (const auto *Player = Players ? Players->GetPlayerStateForEntity(Id) : nullptr) return FText::FromString(Player->GetPlayerName());
    const auto *People = World.GetSubsystem<UMythicLivingWorldSubsystem>()->GetPersistentNPCRegistry();
    const auto *Record = People->FindIdentityRecord(Id);
    return Record ? FText::FromString(FMythicNPCGenerator::ResolveName(People, Id, Record->NameSeed, Record->Origin.Faction)) : FText();
}

FMythicDialogueOption DescribeOffer(const UWorld &World, const FMythicWorldActionOffer &Offer, bool bBusiness) {
    const auto &Effect = Offer.Effect;
    FText Label = Offer.Definition->DisplayName;
    if (Effect.Helps.IsValid()) Label = FText::Format(LOCTEXT("ActFor", "{0} for {1}"), Label, FindPersonName(World, Effect.Helps));
    const bool bProvokes = Effect.Pleases < 0.f || Effect.Frightens > 0.f;
    auto Tone = bProvokes ? EMythicReplyTone::Provocation : EMythicReplyTone::Ordinary;
    if (bBusiness) Tone = EMythicReplyTone::Service;
    return {Label, Tone, Effect.Pays, Offer.IsAvailable()};
}
}

UMythicDialogueComponent::UMythicDialogueComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UMythicDialogueComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicDialogueComponent, ClientNode, COND_OwnerOnly);
}

bool UMythicDialogueComponent::TryStartDialogue(const FMythicEntityId &Speaker, FGameplayTag Named, FGameplayTag Role,
                                                 FGameplayTag Faction, const FText &Name, TFunctionRef<FText()> Greeting) {
    auto *Player = Cast<AMythicPlayerState>(GetOwner());
    if (!Player || !Player->HasAuthority() || ClientNode.bActive || !Speaker.IsValid()) return false;

    auto *Import = ResolveImportSubsystem();
    auto *Graph = Import ? Import->ResolveGraphForNpc(Named, Role, Faction) : nullptr;
    const auto Owned = Graph ? GatherOwnedTags(Speaker) : FGameplayTagContainer();
    const auto *Entry = Graph ? FMythicDialogueCore::ResolveEntryNode(*Graph, Owned) : nullptr;
    const auto Line = Entry ? FText::GetEmpty() : Greeting();
    if (auto *Acquaintance = Player->GetAcquaintanceComponent()) {
        Acquaintance->ServerRecordInteraction(Speaker, Faction, EMythicNpcInteraction::Met);
    }
    if (auto *Dossier = Player->GetDossierComponent()) {
        Dossier->ServerObserveNpc(Speaker, Name, Faction, Role);
    }
    ClientNode.SpeakerName = Name;
    if (auto *Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Registry->FindAuthorityInstance(Speaker, ClientNode.PublicSpeaker);
    }
    ActiveNpcId = Speaker;
    ActiveGraph = Entry ? Graph : nullptr;
    ActiveNodeId = Entry ? Entry->Id : FString();
    const auto *Justice = GetWorld()->GetSubsystem<UMythicJusticeSubsystem>();
    const auto Demand = Justice ? Justice->FindDemand(Player->GetPersistentEntityId(), Speaker) : FText();
    // An officer has no work and no small talk for somebody who still owes.
    if (!Demand.IsEmpty()) {
        ShowChat(*Player, Demand);
    } else if (Entry) {
        WriteClientNode(*Entry, Owned);
    } else {
        ShowChat(*Player, Line.IsEmpty() ? UMythicRelationsAndLawSettings::Get().People.Hello : Line);
    }
    return true;
}

bool UMythicDialogueComponent::ServerPickChoice_Validate(int32 ReplyIndex, int32 Revision) {
    return ReplyIndex >= 0 && Revision > 0;
}

void UMythicDialogueComponent::ServerPickChoice_Implementation(int32 ReplyIndex, int32 Revision) {
    auto *MythicPS = Cast<AMythicPlayerState>(GetOwner());
    if (!MythicPS || !MythicPS->HasAuthority() || !ClientNode.bActive
        || Revision != ClientNode.Revision || !Replies.IsValidIndex(ReplyIndex)) return;
    if (!UMythicCognitiveBrainSubsystem::CanConverse(MythicPS, ActiveNpcId)) {
        EndDialogueInternal();
        return;
    }
    const auto Reply = Replies[ReplyIndex];
    if (Reply.Kind != EReply::Story) {
        Answer(*MythicPS, Reply);
        return;
    }

    const auto *Node = ActiveGraph ? ActiveGraph->FindNode(ActiveNodeId) : nullptr;
    const int32 ChoiceIndex = Reply.Index;
    const FGameplayTagContainer Owned = GatherOwnedTags(ActiveNpcId);
    if (!Node || !FMythicStoryCondition::Evaluate(Node->EntryCondition, Owned)) {
        EndDialogueInternal();
        return;
    }
    const auto &NodeId = ActiveNodeId;
    if (!FMythicDialogueCore::IsChoiceValid(*Node, ChoiceIndex, Owned)) {
        WriteClientNode(*Node, Owned);
        return;
    }

    const FMythicDialogueChoice &Choice = Node->Choices[ChoiceIndex];
    const FMythicDialogueConsequencePlan Plan = FMythicDialogueCore::PlanChoiceConsequences(Choice);

    UMythicNarrativeImportSubsystem *Import = ResolveImportSubsystem();
    UMythicQuestDefinition *OfferedQuest = Import && !Plan.QuestOfferId.IsEmpty() ? Import->GetQuestById(Plan.QuestOfferId) : nullptr;
    UMythicQuestJournalComponent *Journal = MythicPS->GetQuestJournal();
    const bool bNeedsAuthorization = OfferedQuest && OfferedQuest->FactionAuthorization.IsConfigured();
    if (bNeedsAuthorization && (!Journal || !Journal->StartQuestFromDialogue(OfferedQuest, ActiveNpcId))) {
        WriteClientNode(*Node, Owned, LOCTEXT("OrderUnavailable", "These orders are unavailable."));
        return;
    }

    FMythicNarrativeGrant::RouteGrants(this, MythicPS->GetNarrativeState(), Plan.GrantTags);

    if (Plan.bHasRewards || !Choice.WorldChanges.IsEmpty()) {
        const FString ConsumedKey = FMythicDialogueCore::MakeChoiceConsumedKey(
            ActiveGraph->GraphId, ActiveNodeId, ChoiceIndex);
        if (ConsumedRewardChoiceKeys.Contains(ConsumedKey)) {
            UE_LOG(Myth, Log, TEXT("Dialogue: reward choice %d on node '%s' already consumed for %s — reward skipped (idempotent)."),
                   ChoiceIndex, *NodeId, *GetNameSafe(MythicPS));
        }
        else if (APlayerController *PC = MythicPS->GetPlayerController()) {
            Choice.Rewards.Give(PC);
            if (auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                Living->ChangeAll(Choice.WorldChanges, {MythicPS->GetPersistentEntityId(), TAG_LIVINGWORLD_ACTION_SERVICE_QUEST,
                    MythicCurrency::ResolveNpcFaction(*GetWorld(), ActiveNpcId), PC->GetFocalLocation()});
            }
            ConsumedRewardChoiceKeys.Add(ConsumedKey);
        }
    }

    if (!Plan.QuestOfferId.IsEmpty() && !bNeedsAuthorization) {
        if (OfferedQuest && Journal) {
            Journal->StartQuestFromDialogue(OfferedQuest, ActiveNpcId);
        } else if (!OfferedQuest) {
            UE_LOG(Myth, Warning, TEXT("Dialogue: unknown questOfferId '%s' on node '%s' — no quest started."),
                   *Plan.QuestOfferId, *NodeId);
        }
    }

    if (Import && !Plan.StorylineOfferId.IsEmpty()) {
        if (UMythicStorylineDefinition *Storyline = Import->GetStorylineById(Plan.StorylineOfferId)) {
            if (Journal) {
                Journal->ServerStartStoryline(Storyline);
            }
        } else {
            UE_LOG(Myth, Warning, TEXT("Dialogue: unknown storylineOfferId '%s' on node '%s' — no storyline started."),
                   *Plan.StorylineOfferId, *NodeId);
        }
    }

    if (Plan.bEnds) {
        EndDialogueInternal();
        return;
    }
    if (!Plan.GotoNodeId.IsEmpty()) {
        if (const FMythicDialogueNode *Next = ActiveGraph->FindNode(Plan.GotoNodeId)) {
            const FGameplayTagContainer OwnedNow = GatherOwnedTags(ActiveNpcId);
            if (FMythicStoryCondition::Evaluate(Next->EntryCondition, OwnedNow)) {
                ActiveNodeId = Next->Id;
                WriteClientNode(*Next, OwnedNow);
                return;
            }
            UE_LOG(Myth, Log, TEXT("Dialogue: goto '%s' entry-gated off for %s — ending conversation."),
                   *Plan.GotoNodeId, *GetNameSafe(MythicPS));
        }
        else {
            UE_LOG(Myth, Warning, TEXT("Dialogue: unknown gotoNodeId '%s' on node '%s' — ending conversation."),
                   *Plan.GotoNodeId, *NodeId);
        }
    }
    EndDialogueInternal();
}

void UMythicDialogueComponent::ServerEndDialogue_Implementation(int32 Conversation) {
    if (GetOwner() && GetOwner()->HasAuthority() && ClientNode.bActive && Conversation == ClientNode.Conversation) EndDialogueInternal();
}


FGameplayTagContainer UMythicDialogueComponent::GatherOwnedTags(const FMythicEntityId &Speaker) const {
    FGameplayTagContainer Owned;
    const AMythicPlayerState *MythicPS = Cast<AMythicPlayerState>(GetOwner());
    if (MythicPS) {
        if (const UMythicNarrativeStateComponent *Ledger = MythicPS->GetNarrativeState()) {
            Owned.AppendTags(Ledger->GetOwnedTags());
        }
    }
    if (const UWorld *World = GetWorld()) {
        if (const UMythicWorldStateSubsystem *WorldState = World->GetSubsystem<UMythicWorldStateSubsystem>()) {
            Owned.AppendTags(WorldState->GetWorldFlags());
        }
    }
    if (MythicPS && Speaker.IsValid()) {
        if (const auto *Acquaintance = MythicPS->GetAcquaintanceComponent()) {
            const auto Tier = Acquaintance->GetWarmthTierForEntity(Speaker);
            const auto Warmth = FMythicAcquaintanceRules::TagForTier(Tier);
            if (Warmth.IsValid()) Owned.AddTag(Warmth);
        }
        const auto Side = MythicCurrency::ResolveNpcFaction(*GetWorld(), Speaker);
        if (Side.IsValid()) Owned.AddTag(MythicPS->GetReputation()->GetWord(Side).Word);
        // A story can ask whether the speaker knows what this player did.
        const auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        if (const auto *Mind = Living ? Living->GetMinds()->Find(Speaker) : nullptr) {
            for (const auto &Fact : Mind->Beliefs) {
                if (Fact.Culprit == MythicPS->GetPersistentEntityId()) Owned.AddTag(Fact.EventTag);
            }
        }
    }
    return Owned;
}

void UMythicDialogueComponent::BeginReplies(FText Line, const FMythicDialogueNode *Node, const FText &Feedback) {
    Replies.Reset();
    ClientNode.Choices.Reset();
    ClientNode.NodeId = Node ? Node->Id : FString();
    ClientNode.Speaker = Node ? Node->Speaker : FGameplayTag();
    ClientNode.Line = MoveTemp(Line);
    ClientNode.Feedback = Feedback;
}

void UMythicDialogueComponent::WriteClientNode(const FMythicDialogueNode &Node, const FGameplayTagContainer &Owned, const FText &Feedback) {
    BeginReplies(Node.Line, &Node, Feedback);
    for (const int32 Index : FMythicDialogueCore::FilterValidChoices(Node, Owned)) {
        AddReply(EReply::Story, {Node.Choices[Index].Text}, Index);
    }
    AddReply(EReply::Chat, {LOCTEXT("Chat", "Talk about something else")});
    SendReplies();
}

void UMythicDialogueComponent::AddReply(EReply Kind, FMythicDialogueOption Option, int32 Index) {
    Replies.Add({Kind, Index});
    ClientNode.Choices.Add(MoveTemp(Option));
}

void UMythicDialogueComponent::SendReplies(bool bRefresh) {
    for (auto &Choice : ClientNode.Choices) {
        if (!Choice.FocusKey) {
            NextFocusKey = NextFocusKey == MAX_uint32 ? 1 : NextFocusKey + 1;
            Choice.FocusKey = NextFocusKey;
        }
    }
    NodeRevision = NodeRevision == MAX_int32 ? 1 : NodeRevision + 1;
    if (!ClientNode.bActive) ClientNode.Conversation = NodeRevision;
    if (!bRefresh) ClientNode.LineRevision = NodeRevision;
    ClientNode.Revision = NodeRevision;
    ClientNode.bActive = true;
    NotifyClientNodeChanged();
}

TArray<UMythicDialogueComponent::FAct> UMythicDialogueComponent::FindActs(const AMythicPlayerState &Player) const {
    TArray<FAct> Found;
    const auto &World = *GetWorld();
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living) return Found;
    const auto Listener = FMythicParticipant::Find(*GetWorld(), Player.GetPersistentEntityId());
    if (!Listener) return Found;
    const auto Add = [&](const FMythicEntityId &Subject, const FMythicWorldActionOffer &Offer, bool bBusiness) {
        Found.Add({Subject, Offer.Definition, Offer.Revision, Offer.Choice, Offer.Refusal, Offer.Effect.Helps,
                   DescribeOffer(World, Offer, bBusiness)});
    };
    FMythicEntityId Stall;
    if (const auto Trade = Living->GetVendors()->FindTrade(ActiveNpcId, *Listener, Stall)) {
        Add(Stall, *Trade, true);
    }
    TArray<FMythicWorldActionOffer> Offers;
    Living->GetWorldActions()->Gather(*Listener, ActiveNpcId, Offers);
    Algo::StableSort(Offers, [](const auto &A, const auto &B) { return A.Definition->PresentationPriority > B.Definition->PresentationPriority; });
    for (const auto &Offer : Offers) {
        const auto &Definition = *Offer.Definition;
        if (Definition.WorldPresentationPolicy != EMythicContextActionWorldPresentationPolicy::Conversation) continue;
        if (!Offer.IsAvailable() && !Definition.bExplainWhenUnavailable) continue;
        const bool bBusiness = Definition.PresentationSemantic == EMythicContextActionPresentationSemantic::Service
            || Definition.PresentationSemantic == EMythicContextActionPresentationSemantic::Assist;
        Add(ActiveNpcId, Offer, bBusiness);
    }
    return Found;
}

void UMythicDialogueComponent::AddActs(bool bBusiness) {
    for (int32 Index = 0; Index < Acts.Num(); ++Index) {
        const auto &Option = Acts[Index].Option;
        if ((Option.Tone == EMythicReplyTone::Service) == bBusiness) AddReply(EReply::Act, Option, Index);
    }
}

void UMythicDialogueComponent::Refresh() {
    auto *Player = Cast<AMythicPlayerState>(GetOwner());
    if (Player && ClientNode.bActive && ClientNode.NodeId.IsEmpty()) ShowChat(*Player, ClientNode.Line, ClientNode.Feedback, true);
}

void UMythicDialogueComponent::ShowChat(AMythicPlayerState &Player, FText Line, const FText &Feedback, bool bRefresh) {
    auto Next = FindActs(Player);
    const auto *Parties = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    const auto Offer = Parties ? Parties->GetOffer(Player, ActiveNpcId) : EMythicPartyOffer::None;
    if (bRefresh && Next == Acts && Offer == PartyOffer) return;

    const bool bContinuing = ClientNode.bActive && ClientNode.NodeId.IsEmpty();
    const auto Previous = MoveTemp(Replies);
    const auto Options = MoveTemp(ClientNode.Choices);
    BeginReplies(MoveTemp(Line), nullptr, Feedback);
    auto Before = MoveTemp(Acts);
    Acts = MoveTemp(Next);
    AddActs(true);
    if (Offer == EMythicPartyOffer::Dismiss) {
        AddReply(EReply::Dismiss, {LOCTEXT("Dismiss", "Part ways"), EMythicReplyTone::Company});
    } else if (Offer != EMythicPartyOffer::None) {
        AddReply(EReply::Invite, {LOCTEXT("Invite", "Travel with me"), EMythicReplyTone::Company});
    }
    AddActs(false);
    if (ActiveGraph) AddReply(EReply::Return, {LOCTEXT("Return", "Back to our discussion")});

    if (bContinuing) {
        for (int32 I = 0; I < Replies.Num(); ++I) {
            const auto &Reply = Replies[I];
            const int32 Former = Previous.IndexOfByPredicate([&](const FReply &Old) {
                if (Old.Kind != Reply.Kind) return false;
                if (Old.Kind == EReply::Act) return Before[Old.Index] == Acts[Reply.Index];
                return Old.Kind == EReply::Return || PartyOffer == Offer;
            });
            if (Former != INDEX_NONE) ClientNode.Choices[I].FocusKey = Options[Former].FocusKey;
        }
    }
    PartyOffer = Offer;
    SendReplies(bRefresh);
}

void UMythicDialogueComponent::Answer(AMythicPlayerState &Player, FReply Reply) {
    if (Reply.Kind == EReply::Chat) {
        ShowChat(Player, ClientNode.Line);
        return;
    }
    if (Reply.Kind == EReply::Return) {
        const auto *Node = ActiveGraph ? ActiveGraph->FindNode(ActiveNodeId) : nullptr;
        const auto Owned = GatherOwnedTags(ActiveNpcId);
        if (Node && FMythicStoryCondition::Evaluate(Node->EntryCondition, Owned)) WriteClientNode(*Node, Owned);
        else EndDialogueInternal();
        return;
    }
    if (Reply.Kind == EReply::Act) {
        const auto Act = Acts[Reply.Index];
        auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        const auto Speaker = ActiveNpcId;
        const auto &Listener = Player.GetPersistentEntityId();
        FGameplayTag Failure;
        const bool bPresent = Act.Subject == Speaker || Living->GetVendors()->GetKeeper(Act.Subject) == Speaker;
        if (!bPresent || !Act.Definition.IsValid()
            || !Living->GetWorldActions()->Perform(Listener, Act.Subject, Act.Definition->ActionTag, Act.Revision, Failure, Act.Choice)) {
            ShowChat(Player, ClientNode.Line, UMythicContextActionDefinition::DescribeRefusal(Act.Definition.Get(), Failure));
            return;
        }
        if (Act.Subject != Speaker) {
            EndDialogueInternal();
            return;
        }
        const auto Said = Living->GetPeople()->TakeAnswer(Speaker, Listener);
        if (Said && !Said->bLeaves) {
            ShowChat(Player, Said->Line);
            return;
        }
        EndDialogueInternal();
        auto *PC = Said ? Cast<AMythicPlayerController>(Player.GetPlayerController()) : nullptr;
        if (!PC) return;
        FMythicHudNotice Notice;
        Notice.Kind = EMythicNoticeKind::Dialogue;
        Notice.Text = Said->Line;
        PC->ClientRaiseHudNotice(Notice);
        return;
    }
    auto *Parties = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    const bool bLeaving = Reply.Kind == EReply::Dismiss;
    const auto Expected = bLeaving ? EMythicPartyOffer::Dismiss : EMythicPartyOffer::Invite;
    if (Parties && Parties->AnswerOffer(Player, ActiveNpcId, Expected)) {
        ShowChat(Player, bLeaving ? LOCTEXT("Parted", "Safe travels.") : LOCTEXT("Joined", "I'll come with you."));
    } else if (Parties && Parties->GetOffer(Player, ActiveNpcId) == EMythicPartyOffer::Standing) {
        const auto *Word = UMythicRelationsAndLawSettings::Get().FindRecruitWord();
        const FText Required = Word ? FText::Format(LOCTEXT("TravelStanding", "Standing needed · {0}"), Word->Name) : FText();
        ShowChat(Player, LOCTEXT("TravelTrust", "Out there, I need to know I can count on you."), Required);
    } else {
        ShowChat(Player, LOCTEXT("NotReady", "I can't leave my duties right now."));
    }
}

void UMythicDialogueComponent::EndDialogueInternal() {
    Replies.Reset();
    Acts.Reset();
    ActiveGraph = nullptr;
    ActiveNodeId.Reset();
    ActiveNpcId = FMythicEntityId();
    ClientNode = FMythicDialogueClientNode();
    NotifyClientNodeChanged();
}

void UMythicDialogueComponent::OnRep_ClientNode() {
    NotifyClientNodeChanged();
}

void UMythicDialogueComponent::NotifyClientNodeChanged() {
    const APlayerState *Player = Cast<APlayerState>(GetOwner());
    APlayerController *PC = Player ? Player->GetPlayerController() : nullptr;
    if (PC && PC->IsLocalController()) {
        if (ClientNode.bActive) {
            if (!LocalPanel.IsValid()) {
                if (UPrimaryGameLayout *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(PC)) {
                    const FGameplayTag Layer = FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Modal"));
                    auto *Controller = Cast<AMythicPlayerController>(PC);
                    auto *HUD = Controller ? Controller->FindLocalHUDLayout() : nullptr;
                    if (HUD && HUD->DialoguePanelClass) {
                        LocalPanel = Layout->PushWidgetToLayerStack<UMythicDialoguePanel>(Layer, HUD->DialoguePanelClass);
                    }
                }
            }
            if (UMythicDialoguePanel *Panel = LocalPanel.Get()) {
                Panel->ShowNode(this, ClientNode);
            }
        } else if (UMythicDialoguePanel *Panel = LocalPanel.Get()) {
            LocalPanel.Reset();
            Panel->CloseFromServer();
        }
    }
    if (ClientNode.bActive) {
        bLastNotifiedActive = true;
        OnDialogueNodeChanged.Broadcast(ClientNode);
    }
    else if (bLastNotifiedActive) {
        bLastNotifiedActive = false;
        OnDialogueEnded.Broadcast();
    }
}

UMythicNarrativeImportSubsystem *UMythicDialogueComponent::ResolveImportSubsystem() const {
    const UWorld *World = GetWorld();
    UGameInstance *GI = World ? World->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<UMythicNarrativeImportSubsystem>() : nullptr;
}

#undef LOCTEXT_NAMESPACE
