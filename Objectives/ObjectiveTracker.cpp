#include "Objectives/ObjectiveTracker.h"

#include "Objectives/ObjectiveDefinition.h"
#include "Settings/MythicDirectorSettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "Mythic.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEffectContext.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Player/MythicPlayerState.h"
#include "Narrative/MythicNarrativeImportSubsystem.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Narrative/MythicNarrativeGrant.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/Harvesting/MythicHarvestableDefinition.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Narrative/MythicQuestDefinition.h"
#include "GAS/MythicEventComponent.h"

namespace {
FText QuestTitleForTask(const APlayerController *PC, const UObjectiveDefinition *Task) {
    const AMythicPlayerState *PS = PC ? Cast<AMythicPlayerState>(PC->PlayerState) : nullptr;
    const UMythicQuestJournalComponent *Journal = PS ? PS->GetQuestJournal() : nullptr;
    return (Journal && Task) ? Journal->FindQuestTitleForTask(Task) : FText::GetEmpty();
}

const UMythicNarrativeImportSubsystem *FindNarrativeImporter(const UWorld *World) {
    const UGameInstance *GameInstance = World ? World->GetGameInstance() : nullptr;
    return GameInstance ? GameInstance->GetSubsystem<UMythicNarrativeImportSubsystem>() : nullptr;
}
}

UObjectiveTracker::UObjectiveTracker() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UObjectiveTracker::BeginPlay() {
    Super::BeginPlay();

    if (!GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    UMythicCombatComponent *ASC = UMythicCombatComponent::Find(GetOwner());
    if (!ASC) {
        UE_LOG(Myth, Warning, TEXT("ObjectiveTracker: no ASC on %s at BeginPlay; kill objectives won't advance."),
               *GetNameSafe(GetOwner()));
        return;
    }

    BoundASC = ASC;
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        if (!Prog.bShared && Prog.Definition && !Prog.Definition->IsHarvestObjective()) {
            EnsureSubscribedToTag(Prog.Definition->TriggerEventTag);
        }
    }
}

void UObjectiveTracker::EnsureSubscribedToTag(const FGameplayTag &Tag) {
    if (!BoundASC || !Tag.IsValid() || BoundEventHandles.Contains(Tag)) {
        return;
    }
    const FDelegateHandle Handle = UMythicEventComponent::On(*BoundASC, Tag).AddUObject(
        this, &UObjectiveTracker::HandleGameplayEvent);
    BoundEventHandles.Add(Tag, Handle);
}

void UObjectiveTracker::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (BoundASC) {
        for (const TPair<FGameplayTag, FDelegateHandle> &Pair : BoundEventHandles) {
            if (Pair.Value.IsValid()) {
                UMythicEventComponent::On(*BoundASC, Pair.Key).Remove(Pair.Value);
            }
        }
    }
    BoundEventHandles.Empty();
    BoundASC = nullptr;

    Super::EndPlay(EndPlayReason);
}

void UObjectiveTracker::ComputeObjectiveProgress(int32 CurrentCount, bool bCountByMagnitude, float EventMagnitude,
                                                 int32 RequiredCount, int32 &OutNewCount, bool &OutJustCompleted) {
    const int32 Advance = bCountByMagnitude ? FMath::Max(1, FMath::RoundToInt(EventMagnitude)) : 1;
    int32 NewCount = CurrentCount + Advance;
    OutJustCompleted = (NewCount >= RequiredCount);
    if (OutJustCompleted) {
        NewCount = RequiredCount;
    }
    OutNewCount = NewCount;
}

EObjectiveOfferResult UObjectiveTracker::ResolveObjectiveOfferResult(const TArray<FObjectiveProgress> &TrackedObjectives,
                                                                     const UObjectiveDefinition *Definition,
                                                                     FObjectiveProgress &OutProgress,
                                                                     const FGameplayTagContainer &OwnedStoryTags) {
    OutProgress = FObjectiveProgress();
    if (!Definition || !Definition->TriggerEventTag.IsValid() || Definition->RequiredCount <= 0) {
        return EObjectiveOfferResult::Invalid;
    }

    for (const FObjectiveProgress &Prog : TrackedObjectives) {
        if (Prog.Definition == Definition) {
            OutProgress = Prog;
            return Prog.bCompleted ? EObjectiveOfferResult::AlreadyCompleted : EObjectiveOfferResult::AlreadyActive;
        }
    }

    if (!AreObjectivePrerequisitesMet(Definition->PrerequisiteObjectives, TrackedObjectives)) {
        return EObjectiveOfferResult::PrerequisitesNotMet;
    }

    if (!FMythicStoryCondition::Evaluate(Definition->Precondition, OwnedStoryTags)) {
        return EObjectiveOfferResult::PreconditionNotMet;
    }

    OutProgress.Definition = const_cast<UObjectiveDefinition *>(Definition);
    return EObjectiveOfferResult::Assigned;
}

bool UObjectiveTracker::AreObjectivePrerequisitesMet(const TArray<TObjectPtr<UObjectiveDefinition>> &Prerequisites,
                                                     const TArray<FObjectiveProgress> &TrackedObjectives) {
    for (const TObjectPtr<UObjectiveDefinition> &Prereq : Prerequisites) {
        if (!Prereq) {
            continue;
        }
        bool bPrereqCompleted = false;
        for (const FObjectiveProgress &Prog : TrackedObjectives) {
            if (Prog.Definition == Prereq && Prog.bCompleted) {
                bPrereqCompleted = true;
                break;
            }
        }
        if (!bPrereqCompleted) {
            return false;
        }
    }
    return true;
}

void UObjectiveTracker::CollectAssignableNextObjectives(const TArray<TObjectPtr<UObjectiveDefinition>> &CandidateNext,
                                                        const TArray<FObjectiveProgress> &TrackedObjectives,
                                                        TArray<UObjectiveDefinition *> &OutAssignable,
                                                        const FGameplayTagContainer &OwnedStoryTags) {
    for (const TObjectPtr<UObjectiveDefinition> &Next : CandidateNext) {
        if (!Next) {
            continue;
        }
        FObjectiveProgress Scratch;
        if (ResolveObjectiveOfferResult(TrackedObjectives, Next, Scratch, OwnedStoryTags) == EObjectiveOfferResult::Assigned) {
            OutAssignable.AddUnique(Next);
        }
    }
}

FGameplayTag UObjectiveTracker::DeriveAchievedOutcome(const UObjectiveDefinition *Def, const FGameplayTag &CompletingEventTag,
                                                      const FGameplayTagContainer &CompletingPayloadTags) {
    if (!Def) {
        return FGameplayTag();
    }
    for (const FMythicObjectiveBranch &Branch : Def->OutcomeBranches) {
        const FGameplayTag &OutcomeTag = Branch.OutcomeTag;
        if (!OutcomeTag.IsValid()) {
            continue;
        }
        if (CompletingEventTag.MatchesTag(OutcomeTag) || CompletingPayloadTags.HasTag(OutcomeTag)) {
            return OutcomeTag;
        }
    }
    return FGameplayTag();
}

EMythicObjectiveOutcome UObjectiveTracker::ClassifyOutcome(const FGameplayTag &CompletingEventTag) {
    if (CompletingEventTag.MatchesTag(GAS_EVENT_KILL)) {
        return EMythicObjectiveOutcome::Killed;
    }
    if (CompletingEventTag.MatchesTag(GAS_EVENT_TALKED_TO_NPC)) {
        return EMythicObjectiveOutcome::Spared;
    }
    return EMythicObjectiveOutcome::Completed;
}

FMythicObjectiveBranchResult UObjectiveTracker::SelectBranchForOutcome(const TArray<FMythicObjectiveBranch> &Branches,
                                                                       FGameplayTag AchievedOutcome,
                                                                       const TArray<FObjectiveProgress> &TrackedObjectives,
                                                                       const FGameplayTagContainer &OwnedStoryTags) {
    FMythicObjectiveBranchResult Result;
    if (!AchievedOutcome.IsValid()) {
        return Result;
    }
    for (const FMythicObjectiveBranch &Branch : Branches) {
        if (!Branch.OutcomeTag.IsValid() || Branch.OutcomeTag != AchievedOutcome) {
            continue;
        }
        Result.bMatched = true;
        CollectAssignableNextObjectives(Branch.NextObjectives, TrackedObjectives, Result.Assignable, OwnedStoryTags);
        Result.GrantStoryTags = Branch.GrantStoryTags;
        for (const TObjectPtr<UObjectiveDefinition> &Sibling : Branch.CancelSiblings) {
            if (Sibling) {
                Result.CancelSiblings.AddUnique(Sibling.Get());
            }
        }
        return Result;
    }
    return Result;
}

UMythicNarrativeStateComponent *UObjectiveTracker::ResolveNarrativeComponent() const {
    const APlayerController *PC = Cast<APlayerController>(GetOwner());
    const AMythicPlayerState *PS = PC ? Cast<AMythicPlayerState>(PC->PlayerState) : nullptr;
    return PS ? PS->GetNarrativeState() : nullptr;
}

FGameplayTagContainer UObjectiveTracker::GatherOwnedStoryTags() const {
    FGameplayTagContainer Owned;
    if (const UMythicNarrativeStateComponent *Narrative = ResolveNarrativeComponent()) {
        Owned.AppendTags(Narrative->GetOwnedTags());
    }
    if (const UWorld *World = GetWorld()) {
        if (const UMythicWorldStateSubsystem *WorldState = World->GetSubsystem<UMythicWorldStateSubsystem>()) {
            Owned.AppendTags(WorldState->GetWorldFlags());
        }
    }
    return Owned;
}

FMythicHudNotice UObjectiveTracker::BuildObjectiveNotice(const FText &DisplayText,
    EObjectiveNotifyCategory Category, EObjectiveOfferResult Offer, int32 Current, int32 Required,
    uint32 TrackingId, const FText &QuestTitle, FMythicRewardReceipt Reward) {
    if (Offer == EObjectiveOfferResult::OutOfRange) return {};
    const auto &Words = UMythicDirectorSettings::Get().ObjectiveMessages;
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Receipt;
    if (Category == EObjectiveNotifyCategory::RewardResult) {
        if (!Reward.bSucceeded) Notice.Kind = EMythicNoticeKind::Warning;
        Notice.Text = Reward.bSucceeded ? (Reward.bDroppedNearby ? Words.Dropped : Words.Delivered)
                                        : (Reward.bDroppedNearby ? Words.Partial : Words.Failed);
        return Notice;
    }
    if (DisplayText.IsEmptyOrWhitespace()) return {};
    if (Category == EObjectiveNotifyCategory::Abandoned) {
        Notice.Text = FText::Format(Words.Abandoned, DisplayText);
        return Notice;
    }
    if (Offer == EObjectiveOfferResult::AlreadyActive || Offer == EObjectiveOfferResult::AlreadyCompleted) {
        Notice.Text = Offer == EObjectiveOfferResult::AlreadyCompleted
            ? FText::Format(Words.Finished, DisplayText)
            : FText::Format(Words.Active, DisplayText, FText::AsNumber(Current), FText::AsNumber(Required));
        return Notice;
    }
    if (Offer != EObjectiveOfferResult::Assigned) {
        Notice.Kind = EMythicNoticeKind::Warning;
        const bool bLocked = Offer == EObjectiveOfferResult::PrerequisitesNotMet || Offer == EObjectiveOfferResult::PreconditionNotMet;
        Notice.Text = FText::Format(bLocked ? Words.Locked : Words.Unavailable, DisplayText);
        return Notice;
    }
    if (!TrackingId) return {};
    Notice.Kind = EMythicNoticeKind::Objective;
    Notice.ObjectiveId = TrackingId;
    if (!QuestTitle.IsEmptyOrWhitespace()) Notice.Detail = QuestTitle;
    Notice.Count = Current;
    Notice.Total = Required;
    Notice.bTerminal = Category == EObjectiveNotifyCategory::Completed;
    const FText &Format = Notice.bTerminal ? Words.Completed
        : Category == EObjectiveNotifyCategory::Assignment ? Words.Assigned : Words.Progress;
    Notice.Text = FText::Format(Format, DisplayText);
    return Notice;
}

void UObjectiveTracker::ReportOffer(const UObjectiveDefinition &Definition,
    const FObjectiveProgress &Progress, EObjectiveOfferResult Result) const {
    if (auto *Player = Cast<AMythicPlayerController>(GetOwner())) {
        const auto Notice = BuildObjectiveNotice(Definition.GetCalloutText(Progress.bCompleted),
            EObjectiveNotifyCategory::Assignment, Result, Progress.CurrentCount, Definition.RequiredCount,
            Progress.TrackingId, QuestTitleForTask(Player, &Definition));
        if (!Notice.Text.IsEmpty()) Player->ClientRaiseHudNotice(Notice);
    }
}

void UObjectiveTracker::HandleGameplayEvent(const FMythicEventData *Payload) {
    if (!Payload || !GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    APlayerController *PC = Cast<APlayerController>(GetOwner());
    if (!PC) {
        return;
    }

    const AMythicPlayerState *Player = PC->GetPlayerState<AMythicPlayerState>();
    const UMythicQuestJournalComponent *Journal = Player ? Player->GetQuestJournal() : nullptr;
    TArray<FMythicPendingObjectiveCompletion> PendingCompletions;
    for (FObjectiveProgress &Prog : ActiveObjectives) {
        if (Prog.bShared || Prog.bCompleted || !Prog.Definition
            || Prog.Definition->IsHarvestObjective()) {
            continue;
        }
        if (Prog.Definition->TriggerEventTag != Payload->EventTag) {
            continue;
        }
        if (Journal && !Journal->CanProgressTask(Prog.Definition)) {
            continue;
        }
        if (Prog.Definition->IsDeliveryObjective()) {
            continue;
        }
        const FGameplayTag &RequiredTag = Prog.Definition->RequiredPayloadTag;
        if (RequiredTag.IsValid() && !Payload->TargetTags.HasTag(RequiredTag)) {
            continue;
        }
        if (Prog.Definition->RequiredTargetFaction.IsValid() || Prog.Definition->RequiredTargetRole.IsValid()) {
            const auto *Context = Payload->ContextHandle.Get();
            const auto *Kill = Context ? Context->GetTerminalKill(*Payload) : nullptr;
            // An NPC on Mass has no actor, so its kill names no event target.
            const bool bOnMass = Kill && Kill->Victim.IsExplicitlyNull();
            if (!Kill || (!bOnMass && !Kill->IsSameVictim(Payload->Target.Get()))
                || !BoundASC || !Kill->Source.IsValid() || Kill->Source.Get() != BoundASC->GetAvatarActor()
                || (Prog.Definition->RequiredTargetFaction.IsValid() && Prog.Definition->RequiredTargetFaction != Kill->NpcFaction)
                || (Prog.Definition->RequiredTargetRole.IsValid() && Prog.Definition->RequiredTargetRole != Kill->NpcRole)) {
                continue;
            }
        }

        AdvanceObjectiveProgress(Prog, Prog.Definition->bCountByEventMagnitude, Payload->EventMagnitude, PC,
                                 Payload->EventTag, Payload->TargetTags, PendingCompletions);
    }

    const bool bAnyCompleted = PendingCompletions.Num() > 0;
    ProcessChainAdvance(PendingCompletions);
    if (bAnyCompleted) {
        OnObjectivesChanged.Broadcast();
    }
}

bool UObjectiveTracker::MatchesHarvestableDefinition(
    const UObjectiveDefinition *Objective,
    const UMythicHarvestableDefinition *HarvestableDefinition) {
    return Objective && HarvestableDefinition
        && Objective->RequiredHarvestableDefinition == HarvestableDefinition;
}

void UObjectiveTracker::ApplyHarvestCompletionCredit(
    const UMythicHarvestableDefinition &HarvestableDefinition,
    const int32 CreditCount) {
    ConsumeHarvestCompletionCredit(HarvestableDefinition, CreditCount);
}

EMythicHarvestQuestCreditConsumeResult
UObjectiveTracker::ConsumeHarvestCompletionCredit(
    const UMythicHarvestableDefinition &HarvestableDefinition,
    const int32 CreditCount) {
    if (CreditCount <= 0 || !GetOwner() || !GetOwner()->HasAuthority()) {
        return EMythicHarvestQuestCreditConsumeResult::Rejected;
    }
    APlayerController *PC = Cast<APlayerController>(GetOwner());
    if (!PC) {
        return EMythicHarvestQuestCreditConsumeResult::Rejected;
    }

    TArray<FMythicPendingObjectiveCompletion> PendingCompletions;
    bool bAdvancedAny = false;
    for (FObjectiveProgress &Progress : ActiveObjectives) {
        if (Progress.bShared || Progress.bCompleted
            || !MatchesHarvestableDefinition(
                Progress.Definition, &HarvestableDefinition)) {
            continue;
        }
        bAdvancedAny = true;
        AdvanceObjectiveProgress(
            Progress, true, static_cast<float>(CreditCount), PC,
            FGameplayTag(), FGameplayTagContainer(), PendingCompletions);
    }

    ProcessChainAdvance(PendingCompletions);
    if (bAdvancedAny) {
        OnObjectivesChanged.Broadcast();
    }
    return bAdvancedAny
        ? EMythicHarvestQuestCreditConsumeResult::ConsumedMatched
        : EMythicHarvestQuestCreditConsumeResult::ConsumedNoMatch;
}

void UObjectiveTracker::AdvanceObjectiveProgress(FObjectiveProgress &Prog, bool bCountByMagnitude, float Magnitude,
                                                 APlayerController *PC, const FGameplayTag &CompletingEventTag,
                                                 const FGameplayTagContainer &CompletingPayloadTags,
                                                 TArray<FMythicPendingObjectiveCompletion> &PendingCompletions) {
    if (!Prog.Definition) {
        return;
    }
    int32 NewCount = Prog.CurrentCount;
    bool bJustCompleted = false;
    ComputeObjectiveProgress(Prog.CurrentCount, bCountByMagnitude, Magnitude, Prog.Definition->RequiredCount, NewCount,
                             bJustCompleted);
    Prog.CurrentCount = NewCount;
    auto *Player = Cast<AMythicPlayerController>(PC);
    if (bJustCompleted) {
        Prog.bCompleted = true;
        Prog.CompletedTimeSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
        if (!Prog.Definition->GrantStoryTagsOnComplete.IsEmpty()) {
            FMythicNarrativeGrant::RouteGrants(this, ResolveNarrativeComponent(), Prog.Definition->GrantStoryTagsOnComplete);
        }
        FMythicPendingObjectiveCompletion Pending;
        Pending.Definition = Prog.Definition;
        Pending.AchievedOutcome = DeriveAchievedOutcome(Prog.Definition, CompletingEventTag, CompletingPayloadTags);
        PendingCompletions.Add(Pending);
        UE_LOG(Myth, Verbose, TEXT("ObjectiveTracker: '%s' completed as outcome=%d (achievedTag=%s)"),
               *Prog.Definition->DisplayText.ToString(), static_cast<int32>(ClassifyOutcome(CompletingEventTag)),
               *Pending.AchievedOutcome.ToString());
    }
    const UObjectiveDefinition &Definition = *Prog.Definition;
    if (Player) {
        const auto Event = bJustCompleted ? EObjectiveNotifyCategory::Completed : EObjectiveNotifyCategory::Progress;
        const auto Notice = BuildObjectiveNotice(Definition.GetCalloutText(bJustCompleted), Event,
            EObjectiveOfferResult::Assigned, Prog.CurrentCount, Definition.RequiredCount, Prog.TrackingId,
            QuestTitleForTask(Player, &Definition));
        if (!Notice.Text.IsEmptyOrWhitespace()) Player->ClientRaiseHudNotice(Notice);
    }
    if (bJustCompleted && Definition.Rewards.HasAny()) {
        if (Player) {
            const auto Receipt = Definition.Rewards.GiveToPack(*Player);
            Player->ClientRaiseHudNotice(BuildObjectiveNotice({}, EObjectiveNotifyCategory::RewardResult,
                EObjectiveOfferResult::Assigned, 0, 0, 0, {}, Receipt));
        } else {
            Definition.Rewards.Give(PC);
        }
    }
}

void UObjectiveTracker::ProcessChainAdvance(TArray<FMythicPendingObjectiveCompletion> &PendingCompletions) {
    if (PendingCompletions.IsEmpty()) return;
    UMythicNarrativeStateComponent *Narrative = ResolveNarrativeComponent();

    for (const FMythicPendingObjectiveCompletion &Pending : PendingCompletions) {
        UObjectiveDefinition *Def = Pending.Definition;
        if (!Def) {
            continue;
        }
        const FGameplayTagContainer Owned = GatherOwnedStoryTags();

        const FMythicObjectiveBranchResult Branch =
            SelectBranchForOutcome(Def->OutcomeBranches, Pending.AchievedOutcome, ActiveObjectives, Owned);

        TArray<UObjectiveDefinition *> ToAssign;
        if (Branch.bMatched) {
            ToAssign = Branch.Assignable;
            FMythicNarrativeGrant::RouteGrants(this, Narrative, Branch.GrantStoryTags);
            for (UObjectiveDefinition *Sibling : Branch.CancelSiblings) {
                FObjectiveProgress Progress;
                if (FindObjectiveProgress(Sibling, Progress)) {
                    AbandonTrackedObjective(Progress.TrackingId, false);
                }
            }
        }
        else {
            CollectAssignableNextObjectives(Def->NextObjectives, ActiveObjectives, ToAssign, Owned);
        }

        for (UObjectiveDefinition *Next : ToAssign) {
            FObjectiveProgress OutProg;
            ServerTryAddObjective(Next, OutProg);
        }
    }
}

int32 UObjectiveTracker::ComputeDeliverConsumeCount(int32 CurrentCount, int32 RequiredCount, int32 Available) {
    return FMath::Clamp(RequiredCount - CurrentCount, 0, FMath::Max(0, Available));
}

void UObjectiveTracker::ServerTurnInDeliveriesTo(const FGameplayTag &NpcTag, UMythicInventoryComponent *PlayerInventory) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !PlayerInventory || !NpcTag.IsValid()) {
        return;
    }
    APlayerController *PC = Cast<APlayerController>(GetOwner());
    if (!PC) {
        return;
    }

    TArray<FMythicPendingObjectiveCompletion> PendingCompletions;
    for (FObjectiveProgress &Prog : ActiveObjectives) {
        if (Prog.bShared || Prog.bCompleted || !Prog.Definition || !Prog.Definition->IsDeliveryObjective()) {
            continue;
        }
        if (!NpcTag.MatchesTag(Prog.Definition->DeliverToNpcTag)) {
            continue;
        }
        UItemDefinition *Wanted = Prog.Definition->DeliverItem;
        const int32 Available = PlayerInventory->GetItemCount(Wanted);
        const int32 Consume = ComputeDeliverConsumeCount(Prog.CurrentCount, Prog.Definition->RequiredCount, Available);
        if (Consume <= 0) {
            continue;
        }
        PlayerInventory->ServerRemoveItemByDefinition(Wanted, Consume);
        AdvanceObjectiveProgress(Prog, true, static_cast<float>(Consume), PC, FGameplayTag(),
                                 FGameplayTagContainer(), PendingCompletions);
    }

    const bool bAnyCompleted = PendingCompletions.Num() > 0;
    ProcessChainAdvance(PendingCompletions);
    if (bAnyCompleted) {
        OnObjectivesChanged.Broadcast();
    }
}

bool UObjectiveTracker::HasObjective(const UObjectiveDefinition *Definition) const {
    if (!Definition) {
        return false;
    }
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        if (Prog.Definition == Definition) {
            return true;
        }
    }
    return false;
}

bool UObjectiveTracker::FindObjectiveProgress(const UObjectiveDefinition *Def, FObjectiveProgress &OutProgress) const {
    if (!Def) {
        return false;
    }
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        if (Prog.Definition == Def) {
            OutProgress = Prog;
            return true;
        }
    }
    return false;
}

void UObjectiveTracker::SaveObjectives(TArray<FSerializedObjectiveData> &OutData) const {
    OutData.Reset();
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        // A task that was made while playing belongs to whoever made it, who shows it again after loading.
        if (Prog.bShared || !Prog.Definition || (Prog.Definition->NarrativeTaskId.IsEmpty() && !Prog.Definition->IsFullNameStableForNetworking())) {
            continue;
        }
        FSerializedObjectiveData Data;
        Data.ObjectiveAsset = FSoftObjectPath(Prog.Definition);
        Data.NarrativeTaskId = Prog.Definition->NarrativeTaskId;
        Data.CurrentCount = Prog.CurrentCount;
        Data.bCompleted = Prog.bCompleted;
        OutData.Add(Data);
    }
}

void UObjectiveTracker::RestoreObjectives(const TArray<FSerializedObjectiveData> &InData) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    ActiveObjectives.Reset();
    const UMythicNarrativeImportSubsystem *Import = FindNarrativeImporter(GetWorld());
    for (const FSerializedObjectiveData &Data : InData) {
        UObjectiveDefinition *Def = Import && !Data.NarrativeTaskId.IsEmpty()
            ? Import->GetTaskById(Data.NarrativeTaskId) : Cast<UObjectiveDefinition>(Data.ObjectiveAsset.TryLoad());
        if (!Def) {
            UE_LOG(Myth, Warning, TEXT("ObjectiveTracker::RestoreObjectives: failed to load objective asset %s; skipped."),
                   *Data.ObjectiveAsset.ToString());
            continue;
        }
        FObjectiveProgress Prog;
        Prog.Definition = Def;
        Prog.CurrentCount = Data.CurrentCount;
        Prog.bCompleted = Data.bCompleted;
        SetObjectiveReplicationFields(Prog);
        ActiveObjectives.Add(Prog);

        if (!Def->IsHarvestObjective()) {
            EnsureSubscribedToTag(Def->TriggerEventTag);
        }
    }
    UE_LOG(Myth, Log, TEXT("ObjectiveTracker::RestoreObjectives: restored %d objective(s) on %s."),
           ActiveObjectives.Num(), *GetNameSafe(GetOwner()));
}

void UObjectiveTracker::ServerAddObjective(UObjectiveDefinition *Definition) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Definition) {
        return;
    }
    if (HasObjective(Definition)) {
        return;
    }
    FObjectiveProgress Prog;
    Prog.Definition = Definition;
    SetObjectiveReplicationFields(Prog);
    ActiveObjectives.Add(Prog);
    ReportOffer(*Definition, Prog, EObjectiveOfferResult::Assigned);

    if (!Definition->IsHarvestObjective()) {
        EnsureSubscribedToTag(Definition->TriggerEventTag);
    }

    UE_LOG(Myth, Log, TEXT("ObjectiveTracker: assigned objective '%s' (need %d x %s) to %s."),
           *Definition->DisplayText.ToString(), Definition->RequiredCount,
           *Definition->TriggerEventTag.ToString(), *GetNameSafe(GetOwner()));
}

bool UObjectiveTracker::CanRepeatObjective(bool bRepeatable, float CompletedTimeSeconds, float NowSeconds, float RepeatCooldownSeconds) {
    if (!bRepeatable) {
        return false;
    }
    if (RepeatCooldownSeconds <= 0.0f) {
        return true;
    }
    return (NowSeconds - CompletedTimeSeconds) >= RepeatCooldownSeconds;
}

EObjectiveOfferResult UObjectiveTracker::ServerTryAddObjective(UObjectiveDefinition *Definition, FObjectiveProgress &OutProgress) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) {
        OutProgress = FObjectiveProgress();
        return EObjectiveOfferResult::Invalid;
    }

    const FGameplayTagContainer OwnedStoryTags = GatherOwnedStoryTags();
    const EObjectiveOfferResult Result = ResolveObjectiveOfferResult(ActiveObjectives, Definition, OutProgress, OwnedStoryTags);

    if (Result == EObjectiveOfferResult::AlreadyCompleted && Definition && Definition->bRepeatable) {
        const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
        for (FObjectiveProgress &Existing : ActiveObjectives) {
            if (Existing.Definition == Definition && Existing.bCompleted &&
                CanRepeatObjective(true, Existing.CompletedTimeSeconds, Now, Definition->RepeatCooldownSeconds)) {
                Existing.CurrentCount = 0;
                Existing.bCompleted = false;
                Existing.CompletedTimeSeconds = 0.0f;
                if (!Definition->IsHarvestObjective()) {
                    EnsureSubscribedToTag(Definition->TriggerEventTag);
                }
                OutProgress = Existing;
                ReportOffer(*Definition, OutProgress, EObjectiveOfferResult::Assigned);
                UE_LOG(Myth, Log, TEXT("ObjectiveTracker: RE-assigned repeatable objective '%s' to %s."),
                       *Definition->DisplayText.ToString(), *GetNameSafe(GetOwner()));
                return EObjectiveOfferResult::Assigned;
            }
        }
    }

    if (Result != EObjectiveOfferResult::Assigned) {
        if (IsValid(Definition)) ReportOffer(*Definition, OutProgress, Result);
        return Result;
    }

    SetObjectiveReplicationFields(OutProgress);
    ActiveObjectives.Add(OutProgress);
    ReportOffer(*Definition, OutProgress, Result);

    if (!Definition->IsHarvestObjective()) {
        EnsureSubscribedToTag(Definition->TriggerEventTag);
    }

    UE_LOG(Myth, Log, TEXT("ObjectiveTracker: assigned objective '%s' (need %d x %s) to %s."),
           *Definition->DisplayText.ToString(), Definition->RequiredCount,
           *Definition->TriggerEventTag.ToString(), *GetNameSafe(GetOwner()));
    return Result;
}

EObjectiveOfferResult UObjectiveTracker::EvaluateObjectiveOffer(
    const UObjectiveDefinition *Definition,
    FObjectiveProgress &OutProgress) const {
    OutProgress = FObjectiveProgress();
    if (!GetOwner() || !GetOwner()->HasAuthority()) {
        return EObjectiveOfferResult::Invalid;
    }

    const EObjectiveOfferResult Result = ResolveObjectiveOfferResult(
        ActiveObjectives, Definition, OutProgress, GatherOwnedStoryTags());
    if (Result != EObjectiveOfferResult::AlreadyCompleted || !Definition
        || !Definition->bRepeatable) {
        return Result;
    }

    const float NowSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
    return CanRepeatObjective(true, OutProgress.CompletedTimeSeconds,
                              NowSeconds, Definition->RepeatCooldownSeconds)
               ? EObjectiveOfferResult::Assigned
               : Result;
}

bool UObjectiveTracker::CanAdvanceNpcInteraction(
    const FGameplayTag &NpcTag,
    const UMythicInventoryComponent *PlayerInventory) const {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !NpcTag.IsValid()) {
        return false;
    }

    for (const FObjectiveProgress &Progress : ActiveObjectives) {
        const UObjectiveDefinition *Definition = Progress.Definition;
        if (Progress.bShared || Progress.bCompleted || !Definition
            || Definition->IsHarvestObjective()) {
            continue;
        }

        if (Definition->IsDeliveryObjective()) {
            if (!PlayerInventory
                || !NpcTag.MatchesTag(Definition->DeliverToNpcTag)) {
                continue;
            }
            const int32 Available =
                PlayerInventory->GetItemCount(Definition->DeliverItem);
            if (ComputeDeliverConsumeCount(Progress.CurrentCount,
                                           Definition->RequiredCount,
                                           Available) > 0) {
                return true;
            }
            continue;
        }

        if (Definition->TriggerEventTag != GAS_EVENT_TALKED_TO_NPC) {
            continue;
        }
        if (!Definition->RequiredPayloadTag.IsValid()
            || NpcTag.MatchesTag(Definition->RequiredPayloadTag)) {
            return true;
        }
    }
    return false;
}

void UObjectiveTracker::ServerAbandonObjective(UObjectiveDefinition *Def) {
    FObjectiveProgress Progress;
    if (FindObjectiveProgress(Def, Progress)) {
        ServerAbandonTrackedObjective(Progress.TrackingId);
    }
}

void UObjectiveTracker::ServerAbandonTrackedObjective_Implementation(uint32 TrackingId) {
    AbandonTrackedObjective(TrackingId, true);
}

void UObjectiveTracker::AbandonTrackedObjective(uint32 TrackingId, bool bPlayerAbandoned) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || TrackingId == 0) {
        return;
    }
    const int32 FoundIndex = ActiveObjectives.IndexOfByPredicate([TrackingId](const FObjectiveProgress &Progress) {
        return Progress.TrackingId == TrackingId;
    });
    if (FoundIndex == INDEX_NONE || ActiveObjectives[FoundIndex].bCompleted || !ActiveObjectives[FoundIndex].Definition) {
        return;
    }

    UObjectiveDefinition *Def = ActiveObjectives[FoundIndex].Definition;
    FText ObjectiveName = Def->DisplayText;

    const FGameplayTag &Tag = Def->TriggerEventTag;
    ActiveObjectives.RemoveAt(FoundIndex);

    bool bTagStillUsed = false;
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        if (!Prog.bShared && Prog.Definition && Prog.Definition->TriggerEventTag == Tag) {
            bTagStillUsed = true;
            break;
        }
    }
    if (!bTagStillUsed && BoundASC) {
        FDelegateHandle *Handle = BoundEventHandles.Find(Tag);
        if (Handle && Handle->IsValid()) {
            UMythicEventComponent::On(*BoundASC, Tag).Remove(*Handle);
        }
        BoundEventHandles.Remove(Tag);
    }

    UE_LOG(Myth, Log, TEXT("ObjectiveTracker: abandoned objective '%s' on %s."),
           *ObjectiveName.ToString(), *GetNameSafe(GetOwner()));

    if (bPlayerAbandoned) {
        Declined.Add(Def);
        APlayerController *PC = Cast<APlayerController>(GetOwner());
        const AMythicPlayerState *Player = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
        if (UMythicQuestJournalComponent *Journal = Player ? Player->GetQuestJournal() : nullptr) {
            Journal->HandleTaskAbandoned(Def);
        }
        if (auto *OwnerPC = Cast<AMythicPlayerController>(PC)) {
            OwnerPC->ClientRaiseHudNotice(BuildObjectiveNotice(ObjectiveName, EObjectiveNotifyCategory::Abandoned,
                EObjectiveOfferResult::Assigned, 0, 0, TrackingId));
        }
        OnObjectivesChanged.Broadcast();
    }
}

const FObjectiveProgress *UObjectiveTracker::GetFollowedTask() const {
    return FindTaskToFollow(FollowedTaskId);
}

const FObjectiveProgress *UObjectiveTracker::FindTaskToFollow(uint32 TrackingId) const {
    if (!TrackingId) return nullptr;
    return ActiveObjectives.FindByPredicate([TrackingId](const FObjectiveProgress &Task) {
        return Task.TrackingId == TrackingId && !Task.bCompleted && Task.Definition
            && !Task.Definition->DisplayText.IsEmptyOrWhitespace();
    });
}

bool UObjectiveTracker::FollowTask(uint32 TrackingId) {
    if (TrackingId == FollowedTaskId || (TrackingId && !FindTaskToFollow(TrackingId))) return false;
    FollowedTaskId = TrackingId;
    OnFollowedTaskChanged.Broadcast();
    return true;
}

FMythicHudNotice UObjectiveTracker::DescribeTask(const FObjectiveProgress &Task) const {
    if (!Task.Definition) return {};
    return BuildObjectiveNotice(Task.Definition->GetCalloutText(Task.bCompleted),
        Task.bCompleted ? EObjectiveNotifyCategory::Completed : EObjectiveNotifyCategory::Progress,
        EObjectiveOfferResult::Assigned, Task.CurrentCount, Task.Definition->RequiredCount, Task.TrackingId,
        QuestTitleForTask(Cast<APlayerController>(GetOwner()), Task.Definition));
}

void UObjectiveTracker::ShowSharedObjective(UObjectiveDefinition &Definition, int32 Done) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || Definition.RequiredCount <= 0 || Declined.Contains(&Definition)) return;
    auto *Row = ActiveObjectives.FindByPredicate([&](const auto &Known) { return Known.Definition == &Definition; });
    const int32 Count = FMath::Clamp(Done, 0, Definition.RequiredCount);
    bool bAnnounce = true;
    if (Row) {
        if (!Row->bShared) return;
        auto &Display = Row->RuntimeDisplay;
        const bool bWaitingForWords = Display.DisplayText.IsEmptyOrWhitespace();
        const bool bRevised = Display.RequiredCount > 0 && Display.Refresh(Definition);
        const bool bProgress = !Row->bCompleted && (Row->CurrentCount != Count || Count == Definition.RequiredCount);
        if (!bProgress && !bRevised) return;
        bAnnounce = bProgress || bWaitingForWords;
    } else {
        Row = &ActiveObjectives.AddDefaulted_GetRef();
        Row->Definition = &Definition;
        Row->bShared = true;
        SetObjectiveReplicationFields(*Row);
    }
    if (!Row->bCompleted) {
        Row->CurrentCount = Count;
        Row->bCompleted = Count == Definition.RequiredCount;
        if (Row->bCompleted) Row->CompletedTimeSeconds = GetWorld()->GetTimeSeconds();
    }
    if (auto *Player = Cast<AMythicPlayerController>(GetOwner()); bAnnounce && Player) {
        const auto Notice = DescribeTask(*Row);
        if (!Notice.Text.IsEmptyOrWhitespace()) Player->ClientRaiseHudNotice(Notice);
    }
    OnObjectivesChanged.Broadcast();
}

void UObjectiveTracker::DropSharedObjective(const UObjectiveDefinition &Definition) {
    Declined.Remove(&Definition);
    const auto *Row = ActiveObjectives.FindByPredicate([&](const auto &Known) { return Known.Definition == &Definition; });
    if (!Row || !Row->bShared || Row->bCompleted) return;
    AbandonTrackedObjective(Row->TrackingId, false);
    OnObjectivesChanged.Broadcast();
}

TArray<FObjectiveSummary> UObjectiveTracker::GetActiveObjectiveSummaries() const {
    TArray<FObjectiveSummary> Summaries;
    Summaries.Reserve(ActiveObjectives.Num());

    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        FObjectiveSummary Summary;
        Summary.DisplayText = Prog.Definition ? Prog.Definition->DisplayText : FText::GetEmpty();
        Summary.CurrentCount = Prog.CurrentCount;
        Summary.RequiredCount = Prog.Definition ? Prog.Definition->RequiredCount : 0;
        Summary.ProgressFraction = Summary.RequiredCount > 0
            ? static_cast<float>(Summary.CurrentCount) / static_cast<float>(Summary.RequiredCount)
            : 0.0f;
        Summary.bCompleted = Prog.bCompleted;
        Summary.QuestName = Prog.Definition ? Prog.Definition->QuestName : FText::GetEmpty();
        Summary.bOptional = Prog.Definition ? Prog.Definition->bOptional : false;
        Summaries.Add(Summary);
    }

    return Summaries;
}

int32 UObjectiveTracker::GetActiveCount() const {
    int32 Count = 0;
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        if (!Prog.bCompleted) {
            ++Count;
        }
    }
    return Count;
}

int32 UObjectiveTracker::GetCompletedCount() const {
    int32 Count = 0;
    for (const FObjectiveProgress &Prog : ActiveObjectives) {
        if (Prog.bCompleted) {
            ++Count;
        }
    }
    return Count;
}

void UObjectiveTracker::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UObjectiveTracker, ActiveObjectives, COND_OwnerOnly);
}

void UObjectiveTracker::OnRep_ActiveObjectives() {
    const UMythicNarrativeImportSubsystem *Import = FindNarrativeImporter(GetWorld());
    TMap<uint32, TObjectPtr<UObjectiveDefinition>> RetainedRuntimeDefinitions;
    for (FObjectiveProgress &Progress : ActiveObjectives) {
        Progress.Definition = Progress.AuthoredAsset;
        if (!Progress.NarrativeTaskId.IsEmpty() && Import) {
            Progress.Definition = Import->GetTaskById(Progress.NarrativeTaskId);
        }
        if (Progress.Definition || Progress.RuntimeDisplay.RequiredCount <= 0) {
            continue;
        }
        UObjectiveDefinition *Display = RuntimeClientDefinitions.FindRef(Progress.TrackingId);
        if (!Display) {
            Display = NewObject<UObjectiveDefinition>(this);
        }
        Display->TriggerEventTag = Progress.RuntimeDisplay.Activity;
        Display->DisplayText = Progress.RuntimeDisplay.DisplayText;
        Display->CompletedText = Progress.RuntimeDisplay.CompletedText;
        Display->QuestName = Progress.RuntimeDisplay.QuestName;
        Display->RequiredCount = Progress.RuntimeDisplay.RequiredCount;
        Display->bOptional = Progress.RuntimeDisplay.bOptional;
        Display->bShowOnMap = Progress.RuntimeDisplay.bShowOnMap;
        Display->WorldMarkerLocation = Progress.RuntimeDisplay.WorldMarkerLocation;
        Progress.Definition = Display;
        RetainedRuntimeDefinitions.Add(Progress.TrackingId, Display);
    }
    RuntimeClientDefinitions = MoveTemp(RetainedRuntimeDefinitions);
    OnObjectivesChanged.Broadcast();
}

void UObjectiveTracker::SetObjectiveReplicationFields(FObjectiveProgress &Progress) {
    const UObjectiveDefinition &Definition = *Progress.Definition;
    Progress.TrackingId = ++NextTrackingId;
    Progress.NarrativeTaskId = Definition.NarrativeTaskId;
    if (!Progress.NarrativeTaskId.IsEmpty()) {
        return;
    }
    if (Definition.IsFullNameStableForNetworking()) {
        Progress.AuthoredAsset = Progress.Definition;
        return;
    }
    Progress.RuntimeDisplay.Refresh(Definition);
}

bool FMythicRuntimeObjectiveDisplay::Refresh(const UObjectiveDefinition &Definition) {
    const FGameplayTag NewActivity = Definition.GetActivityTag();
    const auto Match = ETextIdenticalModeFlags::DeepCompare | ETextIdenticalModeFlags::LexicalCompareInvariants;
    if (Activity == NewActivity && RequiredCount == Definition.RequiredCount && bOptional == Definition.bOptional
        && bShowOnMap == Definition.bShowOnMap && WorldMarkerLocation == Definition.WorldMarkerLocation
        && DisplayText.IdenticalTo(Definition.DisplayText, Match) && CompletedText.IdenticalTo(Definition.CompletedText, Match)
        && QuestName.IdenticalTo(Definition.QuestName, Match)) return false;

    Activity = NewActivity;
    DisplayText = Definition.DisplayText;
    CompletedText = Definition.CompletedText;
    QuestName = Definition.QuestName;
    RequiredCount = Definition.RequiredCount;
    bOptional = Definition.bOptional;
    bShowOnMap = Definition.bShowOnMap;
    WorldMarkerLocation = Definition.WorldMarkerLocation;
    return true;
}
