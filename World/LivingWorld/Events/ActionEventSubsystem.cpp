
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Player/MythicCharacter.h"
#include "Engine/GameInstance.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythActionEvent, Log, All);

namespace {
constexpr int32 MaxPendingActions = 256;
constexpr int32 MaxViolenceDecisions = 128;
constexpr int32 MaxTrackedConfirmations = 4096;

bool IsViolentCrime(EMythicCrimeKind Kind) {
    return Kind == EMythicCrimeKind::Assault || Kind == EMythicCrimeKind::Murder;
}

bool IsMurderUpgrade(EMythicCrimeKind Previous, EMythicCrimeKind Next) {
    return Previous == EMythicCrimeKind::Assault && Next == EMythicCrimeKind::Murder;
}
}


bool UMythicActionEventSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const UWorld *World = Cast<UWorld>(Outer);
    if (!World) {
        return false;
    }

    const ENetMode NetMode = World->GetNetMode();
    return NetMode != NM_Client;
}

void UMythicActionEventSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    ResolveLivingWorld();

    PendingEvents.Reserve(16);
    PendingWitnessResults.Reserve(64);
}

void UMythicActionEventSubsystem::SubmitAction(const FMythicActionEvent &Action) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicActionEvent_Submit);

    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    UMythicLivingWorldSubsystem *LW = ResolveLivingWorld();
    if (!LW || !LW->IsSystemActive()) {
        RecordViolenceDecision(Action);
        return;
    }

    const AActor *PerpActor = Action.Perpetrator.Get();
    const AActor *VictimActor = Action.Victim.Get();

    const AActor *IncidentActor = VictimActor ? VictimActor : PerpActor;
    FMythicCellCoord EventCell;
    if (Action.OverrideCell.X >= 0) {
        EventCell = Action.OverrideCell;
    }
    else if (IncidentActor) {
        EventCell = ResolveActorCell(IncidentActor);
    }
    else {
        UE_LOG(LogMythActionEvent, Warning, TEXT("SubmitAction called with no perpetrator and no override cell — event discarded"));
        return;
    }

    RecordDeed(PerpActor, Action.ActionTag);

    const FMythicFactionId PerpFaction = Action.PerpFactionOverride.IsValid()
        ? Action.PerpFactionOverride
        : (PerpActor ? ResolveActorFaction(PerpActor) : FMythicFactionId());
    const FMythicFactionId VictimFaction = Action.VictimFactionOverride.IsValid()
        ? Action.VictimFactionOverride
        : (VictimActor ? ResolveActorFaction(VictimActor) : FMythicFactionId());

    FMythicWorldEvent WorldEvent;
    WorldEvent.WorldTime = World->GetTimeSeconds();
    WorldEvent.Cell = EventCell;
    WorldEvent.PrimaryFaction = PerpFaction;
    WorldEvent.SecondaryFaction = VictimFaction;
    WorldEvent.EventTag = Action.ActionTag;
    WorldEvent.MoralVector = Action.MoralVector;
    WorldEvent.Significance = Action.Significance;
    WorldEvent.CategoryFlags = Action.CategoryFlags;
    if (Action.ViolenceDisposition != EMythicViolenceDisposition::None || IsViolentCrime(Action.CrimeKind)) {
        WorldEvent.CategoryFlags &= ~EMythicEventCategory::Crime;
    }
    WorldEvent.ActionCategory = Action.ActionCategory;
    WorldEvent.VisibilityGroup = Action.VisibilityGroup;

    float StealthScale = Action.StealthPerceptionScale;
    if (const AMythicCharacter *PerpChar = Cast<AMythicCharacter>(PerpActor)) {
        StealthScale = FMath::Min(StealthScale, PerpChar->GetStealthPerceptionScale());
    }

    LW->SubmitWorldEvent(WorldEvent);

    FMythicPendingActionEvent PendingEvent;
    PendingEvent.WorldEvent = WorldEvent;
    PendingEvent.WitnessesProcessed = 0;
    PendingEvent.bFullyProcessed = false;
    PendingEvent.PerpPlayerKey = Action.PerpPlayerKey;
    PendingEvent.StealthPerceptionScale = StealthScale;
    PendingEvent.IncidentId = Action.IncidentId.IsValid() ? Action.IncidentId : FGuid::NewGuid();
    PendingEvent.SubjectEntityId = Action.SubjectEntityId;
    PendingEvent.Perpetrator = Action.Perpetrator;
    PendingEvent.Victim = Action.Victim;
    PendingEvent.IncidentLocation = IncidentActor ? IncidentActor->GetActorLocation() : FVector::ZeroVector;
    PendingEvent.CrimeKind = Action.CrimeKind;
    PendingEvent.ViolenceDisposition = Action.ViolenceDisposition;
    if (IsViolentCrime(PendingEvent.CrimeKind)
        && PendingEvent.ViolenceDisposition != EMythicViolenceDisposition::Unlawful) {
        PendingEvent.CrimeKind = EMythicCrimeKind::None;
    }
    if (Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_THEFT_STEAL)
        || Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_THEFT_SMUGGLE)) {
        PendingEvent.CrimeKind = EMythicCrimeKind::Theft;
    } else if (Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_PROPERTY_TRESPASS)) {
        PendingEvent.CrimeKind = EMythicCrimeKind::Trespass;
    } else if (Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_MAGIC_FORBIDDEN)) {
        PendingEvent.CrimeKind = EMythicCrimeKind::ForbiddenMagic;
    }
    if (PendingEvent.CrimeKind != EMythicCrimeKind::None) {
        PendingEvent.Jurisdiction = Action.CrimeJurisdictionOverride;
        if (!PendingEvent.Jurisdiction.IsValid()) {
            if (const UMythicTerritoryGrid *Grid = LW->GetTerritoryGrid()) {
                PendingEvent.Jurisdiction = Grid->GetDominantFaction(EventCell);
            }
        }
        if (!PendingEvent.Jurisdiction.IsValid()) {
            PendingEvent.Jurisdiction = VictimFaction;
        }
    }
    const bool bQueuedForWitnessReview = IsViolentCrime(PendingEvent.CrimeKind)
        && PendingEvent.Jurisdiction.IsValid() && !PendingEvent.PerpPlayerKey.IsEmpty();
    AddViolenceDecision(PendingEvent, bQueuedForWitnessReview);
    if (PendingEvents.Num() >= MaxPendingActions) {
        const FMythicPendingActionEvent &Dropped = PendingEvents[0];
        FMythicCrimeRecord DroppedCrime;
        DroppedCrime.IncidentId = Dropped.IncidentId;
        DroppedCrime.Kind = Dropped.CrimeKind;
        DroppedCrime.ViolatedFaction = Dropped.Jurisdiction;
        DroppedCrime.WorldTime = Dropped.WorldEvent.WorldTime;
        ResolveViolenceReport(DroppedCrime, EMythicViolenceReportOutcome::Rejected);
        PendingEvents.RemoveAt(0, 1, EAllowShrinking::No);
    }
    PendingEvents.Add(MoveTemp(PendingEvent));

    UE_LOG(LogMythActionEvent, Verbose, TEXT("Action submitted: Tag=%s Cell=%s Significance=%.2f"),
           *Action.ActionTag.ToString(), *EventCell.ToString(), Action.Significance);
}

void UMythicActionEventSubsystem::RecordViolenceDecision(const FMythicActionEvent &Action) {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || Action.ViolenceDisposition == EMythicViolenceDisposition::None) {
        return;
    }

    FMythicPendingActionEvent Decision;
    Decision.IncidentId = Action.IncidentId.IsValid() ? Action.IncidentId : FGuid::NewGuid();
    Decision.SubjectEntityId = Action.SubjectEntityId;
    Decision.PerpPlayerKey = Action.PerpPlayerKey;
    Decision.ViolenceDisposition = Action.ViolenceDisposition;
    Decision.CrimeKind = Action.CrimeKind;
    Decision.Jurisdiction = Action.CrimeJurisdictionOverride;
    Decision.Perpetrator = Action.Perpetrator;
    Decision.Victim = Action.Victim;
    Decision.WorldEvent.EventTag = Action.ActionTag;
    Decision.WorldEvent.WorldTime = World->GetTimeSeconds();
    const AActor *Site = Action.Victim.IsValid() ? Action.Victim.Get() : Action.Perpetrator.Get();
    Decision.IncidentLocation = Site ? Site->GetActorLocation() : FVector::ZeroVector;
    Decision.WorldEvent.Cell = Action.OverrideCell.X >= 0 ? Action.OverrideCell : ResolveActorCell(Site);
    AddViolenceDecision(Decision, false);
}

void UMythicActionEventSubsystem::AddViolenceDecision(const FMythicPendingActionEvent &Event,
                                                    bool bQueuedForWitnessReview) {
    if (Event.ViolenceDisposition == EMythicViolenceDisposition::None) {
        return;
    }
    if (RecentViolenceDecisions.Num() >= MaxViolenceDecisions) {
        RecentViolenceDecisions.RemoveAt(0, 1, EAllowShrinking::No);
    }

    FMythicViolenceDecision &Decision = RecentViolenceDecisions.AddDefaulted_GetRef();
    Decision.IncidentId = Event.IncidentId;
    Decision.SubjectEntityId = Event.SubjectEntityId;
    Decision.PerpPlayerKey = Event.PerpPlayerKey;
    Decision.PerpetratorActorName = GetFNameSafe(Event.Perpetrator.Get());
    Decision.VictimActorName = GetFNameSafe(Event.Victim.Get());
    Decision.Location = Event.IncidentLocation;
    Decision.Cell = Event.WorldEvent.Cell;
    Decision.ActionTag = Event.WorldEvent.EventTag;
    Decision.Disposition = Event.ViolenceDisposition;
    Decision.CrimeKind = Event.CrimeKind;
    Decision.Jurisdiction = Event.Jurisdiction;
    Decision.WorldTime = Event.WorldEvent.WorldTime;
    if (bQueuedForWitnessReview) {
        Decision.ReportOutcome = EMythicViolenceReportOutcome::AwaitingWitness;
    }
}

void UMythicActionEventSubsystem::ResolveViolenceReport(
    const FMythicCrimeRecord &Crime, EMythicViolenceReportOutcome Outcome) {
    if (!IsViolentCrime(Crime.Kind)) {
        return;
    }

    for (FMythicViolenceDecision &Decision : RecentViolenceDecisions) {
        if (Decision.IncidentId == Crime.IncidentId && Decision.CrimeKind == Crime.Kind
            && Decision.Jurisdiction == Crime.ViolatedFaction && Decision.WorldTime == Crime.WorldTime
            && Decision.ReportOutcome == EMythicViolenceReportOutcome::AwaitingWitness) {
            Decision.ReportOutcome = Outcome;
            Decision.DirectWitnessCount = Crime.DirectWitnessCount;
            Decision.bVictimReported = Crime.bVictimReported;
            Decision.BystanderWitnessIds = Crime.BystanderWitnessIds;
            return;
        }
    }
}

void UMythicActionEventSubsystem::ConfirmCrime(FMythicCrimeRecord Crime) {
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client) {
        return;
    }
    if (!Crime.IncidentId.IsValid() || Crime.Kind == EMythicCrimeKind::None || Crime.PerpPlayerKey.IsEmpty()
        || !Crime.ViolatedFaction.IsValid() || Crime.DirectWitnessCount == 0) {
        ResolveViolenceReport(Crime, EMythicViolenceReportOutcome::Rejected);
        return;
    }

    const FCrimeKey Key{Crime.IncidentId, Crime.ViolatedFaction.Index};
    FConfirmedCrime *Previous = ConfirmedCrimes.Find(Key);
    const EMythicCrimeKind PreviousKind = Previous ? Previous->Kind : EMythicCrimeKind::None;
    if (Previous) {
        if (Previous->PerpPlayerKey != Crime.PerpPlayerKey || Previous->SubjectEntityId != Crime.SubjectEntityId) {
            ResolveViolenceReport(Crime, EMythicViolenceReportOutcome::Rejected);
            return;
        }
        if (!IsMurderUpgrade(PreviousKind, Crime.Kind)) {
            ResolveViolenceReport(Crime, EMythicViolenceReportOutcome::Duplicate);
            return;
        }
        Previous->Kind = Crime.Kind;
    } else {
        if (ConfirmationOrder.Num() < MaxTrackedConfirmations) {
            ConfirmationOrder.Add(Key);
        } else {
            ConfirmedCrimes.Remove(ConfirmationOrder[NextExpiredConfirmationIndex]);
            ConfirmationOrder[NextExpiredConfirmationIndex] = Key;
            NextExpiredConfirmationIndex = (NextExpiredConfirmationIndex + 1) % MaxTrackedConfirmations;
        }
        ConfirmedCrimes.Add(Key, {Crime.Kind, Crime.SubjectEntityId, Crime.PerpPlayerKey});
    }

    const auto IsSameOffense = [&Crime](const FMythicCrimeRecord &Existing) {
        return Existing.IncidentId == Crime.IncidentId && Existing.ViolatedFaction == Crime.ViolatedFaction;
    };
    FMythicCrimeRecord *Queued = CrimeReports.PendingReports.FindByPredicate(
        [&](const FMythicCrimeRecord &Existing) { return !Existing.bPropagated && IsSameOffense(Existing); });
    if (Queued) {
        *Queued = Crime;
    } else {
        CrimeReports.Enqueue(Crime);
    }

    RecentCrimeIncidents.RemoveAll(IsSameOffense);
    if (RecentCrimeIncidents.Num() >= FMythicCrimeReportQueue::MaxQueuedReports) {
        RecentCrimeIncidents.RemoveAt(0, 1, EAllowShrinking::No);
    }
    RecentCrimeIncidents.Add(Crime);

    ResolveViolenceReport(Crime, PreviousKind == EMythicCrimeKind::None
        ? EMythicViolenceReportOutcome::Confirmed : EMythicViolenceReportOutcome::Upgraded);
    UE_LOG(LogMythActionEvent, Verbose, TEXT("Crime confirmed: Incident=%s Kind=%d Prior=%d Faction=%d Witnesses=%d VictimReported=%d"),
           *Crime.IncidentId.ToString(EGuidFormats::Short), static_cast<int32>(Crime.Kind), static_cast<int32>(PreviousKind),
           static_cast<int32>(Crime.ViolatedFaction.Index), static_cast<int32>(Crime.DirectWitnessCount),
           static_cast<int32>(Crime.bVictimReported));

    if (UMythicLivingWorldSubsystem *LW = ResolveLivingWorld()) {
        FMythicWorldEvent Event;
        Event.WorldTime = Crime.WorldTime;
        Event.Cell = Crime.Cell;
        if (Crime.Kind == EMythicCrimeKind::Assault) {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_ASSAULT;
        } else if (Crime.Kind == EMythicCrimeKind::Murder) {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER;
        } else {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED;
        }
        Event.PrimaryFaction = Crime.ViolatedFaction;
        Event.SecondaryFaction = Crime.PerpFaction;
        Event.VictimEntityId = Crime.SubjectEntityId;
        Event.Significance = 1.0f;
        Event.MoralVector = Crime.ActionMoralVector;
        Event.CategoryFlags = EMythicEventCategory::Crime;
        LW->SubmitWorldEvent(Event);
    }
}

float UMythicActionEventSubsystem::ConsumeAdditionalCrimePenalty(const FMythicCrimeRecord &Crime, float TotalPenalty) {
    FConfirmedCrime *Confirmation = ConfirmedCrimes.Find({Crime.IncidentId, Crime.ViolatedFaction.Index});
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !Confirmation || Confirmation->Kind != Crime.Kind
        || Confirmation->PerpPlayerKey != Crime.PerpPlayerKey || Confirmation->SubjectEntityId != Crime.SubjectEntityId
        || !FMath::IsFinite(TotalPenalty) || TotalPenalty <= Confirmation->AppliedPenalty) {
        return 0.0f;
    }

    const float Increase = TotalPenalty - Confirmation->AppliedPenalty;
    Confirmation->AppliedPenalty = TotalPenalty;
    return Increase;
}

bool UMythicActionEventSubsystem::ClaimGuardDispatch(const FMythicCrimeRecord &Crime) {
    FConfirmedCrime *Confirmation = ConfirmedCrimes.Find({Crime.IncidentId, Crime.ViolatedFaction.Index});
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !Confirmation || Confirmation->bGuardDispatchClaimed
        || Confirmation->Kind != Crime.Kind || Confirmation->AppliedPenalty <= 0.0f
        || Confirmation->PerpPlayerKey != Crime.PerpPlayerKey || Confirmation->SubjectEntityId != Crime.SubjectEntityId) {
        return false;
    }
    Confirmation->bGuardDispatchClaimed = true;
    return true;
}

void UMythicActionEventSubsystem::FlushProcessedEvents() {
    PendingEvents.RemoveAll([this](const FMythicPendingActionEvent &Event) {
        if (!Event.bFullyProcessed) {
            return false;
        }

        FMythicCrimeRecord Unreported;
        Unreported.IncidentId = Event.IncidentId;
        Unreported.Kind = Event.CrimeKind;
        Unreported.ViolatedFaction = Event.Jurisdiction;
        Unreported.WorldTime = Event.WorldEvent.WorldTime;
        ResolveViolenceReport(Unreported, EMythicViolenceReportOutcome::NoWitness);
        return true;
    });
}

void UMythicActionEventSubsystem::FlushProcessedWitnessResults() {
    PendingWitnessResults.Reset();
}

FMythicCellCoord UMythicActionEventSubsystem::ResolveActorCell(const AActor *Actor) const {
    if (!Actor || !ResolveLivingWorld()) {
        return FMythicCellCoord(0, 0);
    }

    const UMythicTerritoryGrid *Grid = ResolveLivingWorld()->GetTerritoryGrid();
    if (!Grid) {
        return FMythicCellCoord(0, 0);
    }

    return Grid->WorldToCell(Actor->GetActorLocation());
}

FMythicFactionId UMythicActionEventSubsystem::ResolveActorFaction(const AActor *Actor) const {
    if (!Actor) {
        return FMythicFactionId();
    }
    if (UMythicCognitiveBrainComponent *Brain = Actor->FindComponentByClass<UMythicCognitiveBrainComponent>()) {
        return Brain->GetFaction();
    }
    return FMythicFactionId();
}

UMythicLivingWorldSubsystem *UMythicActionEventSubsystem::ResolveLivingWorld() const {
    if (LivingWorldSubsystem) {
        return LivingWorldSubsystem;
    }
    UMythicActionEventSubsystem *Self = const_cast<UMythicActionEventSubsystem *>(this);
    if (const UWorld *World = GetWorld()) {
        if (const UGameInstance *GI = World->GetGameInstance()) {
            Self->LivingWorldSubsystem = GI->GetSubsystem<UMythicLivingWorldSubsystem>();
        }
    }
    return LivingWorldSubsystem;
}

void UMythicActionEventSubsystem::RecordDeed(const AActor *Perpetrator, const FGameplayTag &ActionTag) const {
    if (!Perpetrator || !ActionTag.IsValid()) {
        return;
    }

    // Deeds are the player's own record, so an NPC killing an NPC is not the player's violence.
    const APawn *Pawn = Cast<APawn>(Perpetrator);
    const AController *Controller = Pawn ? Pawn->GetController() : Cast<AController>(Perpetrator);
    const APlayerController *PC = Cast<APlayerController>(Controller);
    AMythicPlayerState *PS = PC ? PC->GetPlayerState<AMythicPlayerState>() : nullptr;
    UMythicStatLedgerComponent *Ledger = PS ? PS->GetStatLedgerComponent() : nullptr;
    if (!Ledger) {
        return;
    }

    const UMythicLivingWorldSubsystem *LW = ResolveLivingWorld();
    const UMythicLivingWorldSettings *Settings = LW ? LW->GetSettings() : nullptr;
    if (!Settings) {
        return;
    }

    // Matched by hierarchy so a row on a family covers everything under it. The most specific row wins, or a
    // leaf row could never narrow what its family already claimed.
    FGameplayTag BestCounter;
    int32 BestDepth = -1;
    for (const TPair<FGameplayTag, FGameplayTag> &Row : Settings->ActionDeedCounters) {
        if (!Row.Key.IsValid() || !Row.Value.IsValid() || !ActionTag.MatchesTag(Row.Key)) {
            continue;
        }
        FString RowName = Row.Key.ToString();
        int32 Depth = 0;
        for (const TCHAR C : RowName) {
            Depth += (C == TEXT('.')) ? 1 : 0;
        }
        if (Depth > BestDepth) {
            BestDepth = Depth;
            BestCounter = Row.Value;
        }
    }

    if (BestCounter.IsValid()) {
        Ledger->RecordStat(BestCounter, 1);
    }
}
