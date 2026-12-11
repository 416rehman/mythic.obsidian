
#include "MythicDialogueComponent.h"

#include "MythicDialogueCore.h"
#include "MythicDialogueGraphTypes.h"
#include "Mythic.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Narrative/MythicNarrativeImportSubsystem.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Narrative/MythicNarrativeGrant.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicStorylineDefinition.h"
#include "Player/MythicPlayerState.h"
#include "UI/Dialogue/MythicDialoguePanel.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"

#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "PrimaryGameLayout.h"

#define LOCTEXT_NAMESPACE "MythicDialogue"

namespace {
constexpr float MaxTalkDistanceSquared = 500.0f * 500.0f;

bool CanTalkTo(const APlayerState *Player, const AActor *Speaker) {
    const APawn *Pawn = Player ? Player->GetPawn() : nullptr;
    if (!IsValid(Speaker) || !Pawn || Speaker->GetWorld() != Pawn->GetWorld() || Speaker->IsHidden()) {
        return false;
    }
    if (const AMythicNPCCharacter *NPC = Cast<AMythicNPCCharacter>(Speaker)) {
        return NPC->IsActorInTradeRange(Pawn) && NPC->LifeComponent && NPC->LifeComponent->IsInitialized()
            && !NPC->LifeComponent->IsDead() && !NPC->LifeComponent->IsDowned() && NPC->LifeComponent->GetHealth() > 0.0f;
    }
    return FVector::DistSquared(Pawn->GetActorLocation(), Speaker->GetActorLocation()) <= MaxTalkDistanceSquared;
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


bool UMythicDialogueComponent::ServerStartDialogue_Validate(AActor *NPC) {
    return NPC != nullptr;
}

void UMythicDialogueComponent::ServerStartDialogue_Implementation(AActor *NPC) {
    TryStartDialogue(NPC);
}

bool UMythicDialogueComponent::TryStartDialogue(AActor *NPC) {
    const APlayerState *PS = Cast<APlayerState>(GetOwner());
    if (!PS || !PS->HasAuthority() || !CanTalkTo(PS, NPC)) {
        return false;
    }

    const AMythicNPCCharacter *NpcChar = Cast<AMythicNPCCharacter>(NPC);
    UMythicNarrativeImportSubsystem *Import = ResolveImportSubsystem();
    if (!Import) {
        return false;
    }

    const FGameplayTag NamedTag = NpcChar ? NpcChar->GetQuestNpcTag() : FGameplayTag();
    FGameplayTag RoleTag;
    FGameplayTag FactionTag;
    const UMythicCognitiveBrainComponent *Brain = NPC->FindComponentByClass<UMythicCognitiveBrainComponent>();
    if (Brain) {
        RoleTag = Brain->GetRole();
        if (const UGameInstance *GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr) {
            if (const UMythicLivingWorldSubsystem *LW = GI->GetSubsystem<UMythicLivingWorldSubsystem>()) {
                FMythicFactionData FactionData;
                if (LW->GetFactionDatabase() && LW->GetFactionDatabase()->GetFaction(Brain->GetFaction(), FactionData)) {
                    FactionTag = FactionData.FactionTag;
                }
            }
        }
    }

    UMythicDialogueGraph *Graph = Import->ResolveGraphForNpc(NamedTag, RoleTag, FactionTag);
    if (!Graph) {
        return false;
    }

    const FGameplayTagContainer Owned = GatherOwnedTags(NPC);
    const FMythicDialogueNode *Entry = FMythicDialogueCore::ResolveEntryNode(*Graph, Owned);
    if (!Entry) {
        EndDialogueInternal();
        return false;
    }

    ActiveGraph = Graph;
    ActiveNodeId = Entry->Id;
    ActiveNpc = NPC;
    ActiveNpcId = NpcChar ? NpcChar->GetNPCDataRef().EntityId : FMythicEntityId();
    WriteClientNode(*Entry, Owned);

    if (AMythicPlayerState *MPS = Cast<AMythicPlayerState>(GetOwner())) {
        const uint32 NpcNameHash = GetTypeHash(NPC->GetFName());
        if (UMythicAcquaintanceComponent *Acquaintance = MPS->GetAcquaintanceComponent()) {
            Acquaintance->ServerRecordInteraction(NpcNameHash, FactionTag, EMythicNpcInteraction::Met);
        }
        if (UMythicDossierComponent *DossierComp = MPS->GetDossierComponent()) {
            DossierComp->ServerObserveNpc(NpcNameHash, Brain ? Brain->GetDisplayName() : FText(), FactionTag, RoleTag);
        }
    }
    return true;
}

bool UMythicDialogueComponent::ServerPickChoice_Validate(const FString &NodeId, int32 ChoiceIndex, int32 Revision) {
    return ChoiceIndex >= 0 && ChoiceIndex < 256 && NodeId.Len() <= 256 && Revision > 0;
}

void UMythicDialogueComponent::ServerPickChoice_Implementation(const FString &NodeId, int32 ChoiceIndex, int32 Revision) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    if (!ClientNode.bActive || !ActiveGraph || NodeId != ActiveNodeId || Revision != ClientNode.Revision) {
        return;
    }
    AMythicPlayerState *MythicPS = Cast<AMythicPlayerState>(GetOwner());
    AMythicNPCCharacter *Issuer = Cast<AMythicNPCCharacter>(ActiveNpc.Get());
    if (!CanTalkTo(Cast<APlayerState>(Owner), ActiveNpc.Get())
        || (Issuer && ActiveNpcId != Issuer->GetNPCDataRef().EntityId)) {
        EndDialogueInternal();
        return;
    }
    const FMythicDialogueNode *Node = ActiveGraph->FindNode(ActiveNodeId);
    if (!Node) {
        EndDialogueInternal();
        return;
    }
    const FGameplayTagContainer Owned = GatherOwnedTags(ActiveNpc.Get());
    if (!FMythicDialogueCore::IsChoiceValid(*Node, ChoiceIndex, Owned)) {
        UE_LOG(Myth, Warning, TEXT("Dialogue: %s sent invalid choice %d on node '%s' (stale or forged) — dropped."),
               *GetNameSafe(Owner), ChoiceIndex, *NodeId);
        return;
    }

    const FMythicDialogueChoice &Choice = Node->Choices[ChoiceIndex];
    const FMythicDialogueConsequencePlan Plan = FMythicDialogueCore::PlanChoiceConsequences(Choice);

    UMythicNarrativeImportSubsystem *Import = ResolveImportSubsystem();
    UMythicQuestDefinition *OfferedQuest = Import && !Plan.QuestOfferId.IsEmpty() ? Import->GetQuestById(Plan.QuestOfferId) : nullptr;
    UMythicQuestJournalComponent *Journal = MythicPS ? MythicPS->GetQuestJournal() : nullptr;
    const bool bNeedsAuthorization = OfferedQuest && OfferedQuest->FactionAuthorization.IsConfigured();
    if (bNeedsAuthorization && (!Journal || !Journal->StartQuestFromDialogue(OfferedQuest, Issuer))) {
        WriteClientNode(*Node, Owned, LOCTEXT("OrderUnavailable", "These orders are unavailable."));
        return;
    }

    FMythicNarrativeGrant::RouteGrants(this, MythicPS ? MythicPS->GetNarrativeState() : nullptr, Plan.GrantTags);

    if (Plan.bHasRewards) {
        const FString ConsumedKey = FMythicDialogueCore::MakeChoiceConsumedKey(
            ActiveGraph ? ActiveGraph->GraphId : FString(), ActiveNodeId, ChoiceIndex);
        if (ConsumedRewardChoiceKeys.Contains(ConsumedKey)) {
            UE_LOG(Myth, Log, TEXT("Dialogue: reward choice %d on node '%s' already consumed for %s — reward skipped (idempotent)."),
                   ChoiceIndex, *NodeId, *GetNameSafe(Owner));
        }
        else if (APlayerController *PC = MythicPS ? MythicPS->GetPlayerController() : nullptr) {
            Choice.Rewards.Give(PC);
            ConsumedRewardChoiceKeys.Add(ConsumedKey);
        }
    }

    if (!Plan.QuestOfferId.IsEmpty() && !bNeedsAuthorization) {
        if (OfferedQuest && Journal) {
            Journal->StartQuestFromDialogue(OfferedQuest, Issuer);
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
            const FGameplayTagContainer OwnedNow = GatherOwnedTags(ActiveNpc.Get());
            if (FMythicStoryCondition::Evaluate(Next->EntryCondition, OwnedNow)) {
                ActiveNodeId = Next->Id;
                WriteClientNode(*Next, OwnedNow);
                return;
            }
            UE_LOG(Myth, Log, TEXT("Dialogue: goto '%s' entry-gated off for %s — ending conversation."),
                   *Plan.GotoNodeId, *GetNameSafe(Owner));
        }
        else {
            UE_LOG(Myth, Warning, TEXT("Dialogue: unknown gotoNodeId '%s' on node '%s' — ending conversation."),
                   *Plan.GotoNodeId, *NodeId);
        }
    }
    EndDialogueInternal();
}

void UMythicDialogueComponent::ServerEndDialogue_Implementation() {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    EndDialogueInternal();
}


FGameplayTagContainer UMythicDialogueComponent::GatherOwnedTags(const AActor *NpcContext) const {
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
    if (MythicPS) {
        const AActor *Npc = NpcContext ? NpcContext : ActiveNpc.Get();
        if (Npc) {
            if (const UMythicAcquaintanceComponent *Acquaintance = MythicPS->GetAcquaintanceComponent()) {
                const FGameplayTag WarmthTag =
                    FMythicAcquaintanceRules::TagForTier(Acquaintance->GetWarmthTierForActor(Npc));
                if (WarmthTag.IsValid()) {
                    Owned.AddTag(WarmthTag);
                }
            }
        }
    }
    return Owned;
}

void UMythicDialogueComponent::WriteClientNode(const FMythicDialogueNode &Node, const FGameplayTagContainer &Owned, const FText &Feedback) {
    const TArray<int32> ValidIndices = FMythicDialogueCore::FilterValidChoices(Node, Owned);

    ClientNode = FMythicDialogueClientNode();
    ClientNode.NodeId = Node.Id;
    ClientNode.Speaker = Node.Speaker;
    ClientNode.Line = Node.Line;
    ClientNode.Feedback = Feedback;
    NodeRevision = NodeRevision == MAX_int32 ? 1 : NodeRevision + 1;
    ClientNode.Revision = NodeRevision;
    ClientNode.ChoiceTexts.Reserve(ValidIndices.Num());
    ClientNode.ChoiceIndices = ValidIndices;
    for (const int32 Idx : ValidIndices) {
        ClientNode.ChoiceTexts.Add(Node.Choices[Idx].Text);
    }
    ClientNode.bActive = true;
    NotifyClientNodeChanged();
}

void UMythicDialogueComponent::EndDialogueInternal() {
    ActiveGraph = nullptr;
    ActiveNodeId.Reset();
    ActiveNpc = nullptr;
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
                    LocalPanel = Layout->PushWidgetToLayerStack<UMythicDialoguePanel>(Layer, UMythicDialoguePanel::StaticClass());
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
