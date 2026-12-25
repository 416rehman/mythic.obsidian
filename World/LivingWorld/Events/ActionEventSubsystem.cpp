
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "GAS/Combat/MythicCombatOutcomes.h"
#include "Settings/MythicCombatSettings.h"
#include "Mythic.h"
#include "Settings/MythicClockSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GameFramework/PlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "Engine/World.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "VisualLogger/VisualLogger.h"
#include "GameFramework/Actor.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityView.h"
#include "Player/MythicCharacter.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythActionEvent, Log, All);

namespace {
bool IsViolentCrime(EMythicCrimeKind Kind) {
    return Kind == EMythicCrimeKind::Assault || Kind == EMythicCrimeKind::Murder;
}

bool IsMurderUpgrade(EMythicCrimeKind Previous, EMythicCrimeKind Next) {
    return Previous == EMythicCrimeKind::Assault && Next == EMythicCrimeKind::Murder;
}

EMythicCrimeKind ResolveDefaultCrimeKind(const FMythicActionEvent &Action) {
    if (Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_THEFT_STEAL)
        || Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_THEFT_SMUGGLE)) {
        return EMythicCrimeKind::Theft;
    }
    if (Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_PROPERTY_TRESPASS)) {
        return EMythicCrimeKind::Trespass;
    }
    if (Action.ActionTag.MatchesTag(TAG_LIVINGWORLD_ACTION_MAGIC_FORBIDDEN)) {
        return EMythicCrimeKind::ForbiddenMagic;
    }
    return IsViolentCrime(Action.CrimeKind) && Action.ViolenceDisposition != EMythicViolenceDisposition::Unlawful
        ? EMythicCrimeKind::None : Action.CrimeKind;
}

bool ReviewMatchesAction(const FMythicFactionLawDecision &Decision, const FMythicPendingActionEvent &Event) {
    return Decision.ActionTag == Event.WorldEvent.EventTag
        && Decision.SubjectEntityId == Event.SubjectEntityId && Decision.Cell == Event.WorldEvent.Cell;
}

bool IsReportable(const FMythicPendingActionEvent &Event) {
    return Event.CrimeKind != EMythicCrimeKind::None && Event.Jurisdiction.IsValid()
        && HasCulprit(Event.PerpPlayerKey, Event.WorldEvent.PerpEntityId);
}
}


void UMythicActionEventSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    LivingWorldSubsystem = Collection.InitializeDependency<UMythicLivingWorldSubsystem>();

    const int32 Reserve = UMythicWorldRecordSettings::Get().PendingActionReserve;
    PendingEvents.Reserve(Reserve);
    PendingWitnessResults.Reserve(Reserve);
    FText Error;
    CombatOutcomes = FMythicCombatOutcomes::Compile(UMythicCombatSettings::Get(), Error);
    if (!Error.IsEmpty()) UE_LOG(Myth, Error, TEXT("Invalid impact equipment: %s"), *Error.ToString());
}

void UMythicActionEventSubsystem::SubmitAction(const FMythicActionEvent &Action) {
    DispatchAction(Action, EDelivery::Record);
}

void UMythicActionEventSubsystem::ObserveViolence(const FMythicActionEvent &Action) {
    DispatchAction(Action, EDelivery::WitnessesOnly);
}

void UMythicActionEventSubsystem::DispatchAction(const FMythicActionEvent &Action, EDelivery Delivery) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicActionEvent_Submit);

    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    UMythicLivingWorldSubsystem *LW = LivingWorldSubsystem.Get();
    if (!LW || !LW->IsSystemActive()) {
        RecordViolenceDecision(Action);
        return;
    }

    const AActor *PerpActor = Action.Perpetrator.Get();
    const AActor *VictimActor = Action.Victim.Get();

    const FMythicEntityId PerpId = Action.PerpetratorId.IsValid() ? Action.PerpetratorId : MythicCurrency::ResolveEntityId(PerpActor);
    const UMythicTerritoryGrid *Grid = LW->GetTerritoryGrid();
    const AActor *IncidentActor = VictimActor ? VictimActor : PerpActor;
    FMythicCellCoord EventCell;
    if (Action.OverrideCell.X >= 0) {
        EventCell = Action.OverrideCell;
    }
    else if (IncidentActor) {
        EventCell = ResolveActorCell(IncidentActor);
    }
    else if (Grid && Action.IncidentLocation) {
        EventCell = Grid->WorldToCell(*Action.IncidentLocation);
    }
    else {
        UE_LOG(LogMythActionEvent, Warning, TEXT("Dropped an action that names neither an actor, a cell nor a location"));
        return;
    }

    const FMythicFactionId PerpFaction = Action.PerpFactionOverride.IsValid()
        ? Action.PerpFactionOverride
        : (PerpActor ? ResolveActorFaction(PerpActor) : MythicCurrency::ResolveNpcFaction(*World, PerpId));
    const FMythicFactionId VictimFaction = Action.VictimFactionOverride.IsValid()
        ? Action.VictimFactionOverride
        : (VictimActor ? ResolveActorFaction(VictimActor) : FMythicFactionId());

    FMythicPendingActionEvent PendingEvent;
    FMythicWorldEvent &WorldEvent = PendingEvent.WorldEvent;
    WorldEvent.Cell = EventCell;
    WorldEvent.PrimaryFaction = PerpFaction;
    WorldEvent.SecondaryFaction = VictimFaction;
    WorldEvent.EventTag = Action.ActionTag;
    WorldEvent.MoralVector = Action.MoralVector;
    WorldEvent.Significance = Action.Significance;
    WorldEvent.CategoryFlags = Action.CategoryFlags;
    WorldEvent.ActionCategory = Action.ActionCategory;
    WorldEvent.VisibilityGroup = Action.VisibilityGroup;
    const FMythicFactionId DefenseFaction = Action.ActionTag == TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE
        ? Action.DefenseFaction : FMythicFactionId{};
    if (DefenseFaction.IsValid()) {
        WorldEvent.PrimaryFaction = DefenseFaction;
    }

    float StealthScale = Action.StealthPerceptionScale;
    if (const AMythicCharacter *PerpChar = Cast<AMythicCharacter>(PerpActor)) {
        StealthScale = FMath::Min(StealthScale, PerpChar->GetStealthPerceptionScale());
    }

    PendingEvent.PerpPlayerKey = Action.PerpPlayerKey;
    PendingEvent.StealthPerceptionScale = StealthScale;
    PendingEvent.IncidentId = Action.IncidentId.IsValid() ? Action.IncidentId : FGuid::NewGuid();
    PendingEvent.SubjectEntityId = Action.SubjectEntityId.IsValid()
        ? Action.SubjectEntityId : MythicCurrency::ResolveEntityId(VictimActor);
    WorldEvent.PerpEntityId = PerpId;
    WorldEvent.VictimEntityId = PendingEvent.SubjectEntityId;
    WorldEvent.IncidentId = PendingEvent.IncidentId;
    PendingEvent.Perpetrator = Action.Perpetrator;
    PendingEvent.Victim = Action.Victim;
    PendingEvent.IncidentLocation = Action.IncidentLocation.Get(IncidentActor ? IncidentActor->GetActorLocation() : FVector::ZeroVector);
    PendingEvent.CrimeKind = ResolveDefaultCrimeKind(Action);
    PendingEvent.ViolenceDisposition = Action.ViolenceDisposition;
    PendingEvent.DefenseFaction = DefenseFaction;
    const FMythicFactionId TerritorialFaction = Action.CrimeJurisdictionOverride.IsValid()
        ? Action.CrimeJurisdictionOverride : (Grid ? Grid->GetDominantFaction(EventCell) : FMythicFactionId{});
    const FMythicFactionId DefaultJurisdiction = TerritorialFaction.IsValid() ? TerritorialFaction : VictimFaction;
    if (PendingEvent.CrimeKind != EMythicCrimeKind::None) {
        PendingEvent.Jurisdiction = DefaultJurisdiction;
    }

    FMythicFactionLawDecision LawDecision = Action.FactionLawDecision;
    bool bLawReviewed = Action.bFactionLawEvaluated && ReviewMatchesAction(LawDecision, PendingEvent);
    if (Action.bFactionLawEvaluated && !bLawReviewed) {
        UE_LOG(LogMythActionEvent, Warning, TEXT("Faction law assessment did not match incident %s."),
               *PendingEvent.IncidentId.ToString(EGuidFormats::Short));
    }
    if (!bLawReviewed && !DefenseFaction.IsValid() && Action.ActionTag.IsValid() && PerpActor) {
        const APawn *PlayerPawn = Cast<APawn>(PerpActor);
        const AController *PlayerController = Cast<AController>(PerpActor);
        const AMythicPlayerState *PlayerState = PlayerPawn ? PlayerPawn->GetPlayerState<AMythicPlayerState>()
            : (PlayerController ? PlayerController->GetPlayerState<AMythicPlayerState>() : nullptr);
        const UMythicFactionLawSubsystem *FactionLaw = World->GetSubsystem<UMythicFactionLawSubsystem>();
        if (PlayerState && FactionLaw && PlayerState->GetCanonicalPlayerKey() == PendingEvent.PerpPlayerKey
            && !PendingEvent.PerpPlayerKey.IsEmpty()) {
            const auto Subject = MythicCurrency::ResolveNpc(*World, PendingEvent.SubjectEntityId);
            const auto* Identity = Subject.IsSet() ? Subject.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
            FMythicFactionLawContext LawContext;
            LawContext.ActionTag = Action.ActionTag;
            LawContext.SubjectEntityId = PendingEvent.SubjectEntityId;
            LawContext.Cell = EventCell;
            LawContext.TerritorialFaction = TerritorialFaction;
            LawContext.TargetFaction = Action.VictimFactionOverride.IsValid() || !Identity
                || !Identity->GetTrueFaction().IsValid() ? VictimFaction : Identity->GetTrueFaction();
            LawContext.TargetRole = Identity ? Identity->GetRoleTag() : FGameplayTag{};
            LawContext.DefaultCrimeKind = PendingEvent.CrimeKind;
            LawContext.PerpPlayerKey = PendingEvent.PerpPlayerKey;
            LawDecision = FactionLaw->Evaluate(LawContext);
            bLawReviewed = PendingEvent.CrimeKind != EMythicCrimeKind::None
                || LawDecision.Territory.bMatchedAuthoredRule
                || LawDecision.Command.Verdict != EMythicFactionLawVerdict::NotApplicable;
        }
    }

    TArray<FMythicPendingActionEvent, TInlineAllocator<2>> Reports;
    if (bLawReviewed) {
        if (LawDecision.Territory.Verdict == EMythicFactionLawVerdict::NotApplicable
            && DefaultJurisdiction.IsValid() && PendingEvent.CrimeKind != EMythicCrimeKind::None) {
            LawDecision.Territory.Faction = DefaultJurisdiction;
            LawDecision.Territory.Verdict = EMythicFactionLawVerdict::Crime;
            LawDecision.Territory.CrimeKind = PendingEvent.CrimeKind;
        }
        for (const FMythicFactionLawRuling &Ruling : {LawDecision.Territory, LawDecision.Command}) {
            if (Ruling.Verdict != EMythicFactionLawVerdict::Crime || Ruling.CrimeKind == EMythicCrimeKind::None
                || !Ruling.Faction.IsValid() || !HasCulprit(PendingEvent.PerpPlayerKey, PerpId)
                || Reports.ContainsByPredicate([&Ruling](const FMythicPendingActionEvent &Report) {
                       return Report.Jurisdiction == Ruling.Faction;
                   })) {
                continue;
            }
            FMythicPendingActionEvent &Report = Reports.Add_GetRef(PendingEvent);
            Report.CrimeKind = Ruling.CrimeKind;
            Report.Jurisdiction = Ruling.Faction;
            Report.bProjectWitnessReactions = Reports.Num() == 1;
        }
    }

    if (Action.ViolenceDisposition != EMythicViolenceDisposition::None || IsViolentCrime(Action.CrimeKind)
        || (bLawReviewed && Reports.IsEmpty())) {
        WorldEvent.CategoryFlags &= ~EMythicEventCategory::Crime;
    }
    PendingEvent.Claim = Action.Claim;
    if (!PendingEvent.Claim.IsBound() && Delivery == EDelivery::Record && (IsReportable(PendingEvent) || !Reports.IsEmpty())) {
        if (auto *Record = LW->GetCausalFabric()) PendingEvent.Claim = Record->OpenWitnessClaim();
    }
    if (Delivery == EDelivery::WitnessesOnly) {
        // Witnesses can react immediately. Combat publishes the totals only when the incident closes.
        auto *Record = LW->GetCausalFabric();
        if (!Record || !Grid || !Grid->IsValidCoord(EventCell)) return;
        Record->PrepareEvent(WorldEvent, &PendingEvent.WitnessRadius);
    } else if (!LW->SubmitWorldEvent(WorldEvent, &PendingEvent.WitnessRadius, nullptr, &PendingEvent.Claim)) {
        return;
    }
    if (Action.ActionTag != TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE) {
        RecordDeed(PerpActor, Action.ActionTag);
    }
    if (bLawReviewed) {
        AddFactionLawReview(PendingEvent, LawDecision, Reports);
    }

    if (Reports.IsEmpty()) {
        if (bLawReviewed && LawDecision.Territory.Verdict == EMythicFactionLawVerdict::Allow) {
            PendingEvent.CrimeKind = EMythicCrimeKind::None;
            PendingEvent.Jurisdiction = LawDecision.Territory.Faction;
        }
        AddViolenceDecision(PendingEvent, IsReportable(PendingEvent));
        PendingEvents.Add(MoveTemp(PendingEvent));
    } else {
        for (FMythicPendingActionEvent &Report : Reports) {
            Report.WorldEvent = WorldEvent;
            Report.Claim = PendingEvent.Claim;
            Report.WitnessRadius = PendingEvent.WitnessRadius;
            if (Report.bProjectWitnessReactions) {
                AddViolenceDecision(Report, true);
            }
            PendingEvents.Add(MoveTemp(Report));
        }
    }

    if (IncidentActor) {
        UE_VLOG_LOCATION(IncidentActor, LogMythActionEvent, Log, IncidentActor->GetActorLocation(), 45.f, FColor::Orange,
                         TEXT("%s | cell %s | significance %.2f"), *Action.ActionTag.ToString(), *EventCell.ToString(), Action.Significance);
    }
    UE_LOG(LogMythActionEvent, Verbose, TEXT("Action submitted: Tag=%s Cell=%s Significance=%.2f"),
           *Action.ActionTag.ToString(), *EventCell.ToString(), Action.Significance);
}

void UMythicActionEventSubsystem::RecordViolenceDecision(const FMythicActionEvent &Action) {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client
        || (Action.ViolenceDisposition == EMythicViolenceDisposition::None && !Action.bFactionLawEvaluated)) {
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
    Decision.WorldEvent.WorldTime = UMythicClockSubsystem::Now(*World);
    const AActor *Site = Action.Victim.IsValid() ? Action.Victim.Get() : Action.Perpetrator.Get();
    Decision.IncidentLocation = Site ? Site->GetActorLocation() : FVector::ZeroVector;
    Decision.WorldEvent.Cell = Action.OverrideCell.X >= 0 ? Action.OverrideCell : ResolveActorCell(Site);
    if (Action.bFactionLawEvaluated && ReviewMatchesAction(Action.FactionLawDecision, Decision)) {
        const FMythicFactionLawRuling &Territory = Action.FactionLawDecision.Territory;
        if (Territory.Verdict != EMythicFactionLawVerdict::NotApplicable) {
            Decision.CrimeKind = Territory.CrimeKind;
            Decision.Jurisdiction = Territory.Faction;
        }
        AddFactionLawReview(Decision, Action.FactionLawDecision, {});
    }
    AddViolenceDecision(Decision, false);
}

void UMythicActionEventSubsystem::AddFactionLawReview(
    const FMythicPendingActionEvent &Event, const FMythicFactionLawDecision &Decision,
    TConstArrayView<FMythicPendingActionEvent> Reports) {
    if (RecentFactionLawDecisions.Num() >= UMythicRelationsAndLawSettings::Get().DecisionHistory) {
        RecentFactionLawDecisions.RemoveAt(0, 1, EAllowShrinking::No);
    }

    auto &Review = RecentFactionLawDecisions.AddDefaulted_GetRef();
    Review.IncidentId = Event.IncidentId;
    Review.SubjectEntityId = Event.SubjectEntityId;
    Review.Cell = Event.WorldEvent.Cell;
    Review.ActionTag = Event.WorldEvent.EventTag;
    Review.WorldTime = Event.WorldEvent.WorldTime;
    Review.Decision = Decision;

    const auto MarkReport = [Reports](const FMythicFactionLawRuling &Ruling, FMythicFactionLawReportStatus &Status) {
        if (Ruling.Verdict != EMythicFactionLawVerdict::Crime) {
            return;
        }
        const auto *Report = Reports.FindByPredicate([&Ruling](const FMythicPendingActionEvent &Candidate) {
            return Candidate.Jurisdiction == Ruling.Faction;
        });
        if (Report) {
            Status.Outcome = Report->CrimeKind == Ruling.CrimeKind ? EMythicViolenceReportOutcome::AwaitingWitness
                : EMythicViolenceReportOutcome::Duplicate;
        }
    };
    MarkReport(Decision.Territory, Review.TerritoryReport);
    MarkReport(Decision.Command, Review.CommandReport);
    UE_LOG(LogMythActionEvent, Verbose,
           TEXT("Faction law: Incident=%s Action=%s Subject=%s Cell=(%d,%d) Territory=F%d/%d/%d authored=%d Command=F%d/%d/%d authored=%d Service=%d Combatant=%d Designated=%d"),
           *Review.IncidentId.ToString(EGuidFormats::Short), *Review.ActionTag.ToString(), *Review.SubjectEntityId.ToDebugString(),
           Review.Cell.X, Review.Cell.Y, Decision.Territory.Faction.Index, static_cast<int32>(Decision.Territory.Verdict),
           static_cast<int32>(Decision.Territory.CrimeKind), static_cast<int32>(Decision.Territory.bMatchedAuthoredRule),
           Decision.Command.Faction.Index, static_cast<int32>(Decision.Command.Verdict), static_cast<int32>(Decision.Command.CrimeKind),
           static_cast<int32>(Decision.Command.bMatchedAuthoredRule), static_cast<int32>(Decision.ServiceKind),
           static_cast<int32>(Decision.bAuthorizedServiceCombatant), static_cast<int32>(Decision.bAuthorizedDesignatedTarget));
}

void UMythicActionEventSubsystem::AddViolenceDecision(const FMythicPendingActionEvent &Event,
                                                    bool bQueuedForWitnessReview) {
    if (Event.ViolenceDisposition == EMythicViolenceDisposition::None) {
        return;
    }
    if (RecentViolenceDecisions.Num() >= UMythicRelationsAndLawSettings::Get().DecisionHistory) {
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

void UMythicActionEventSubsystem::ResolveCrimeReport(
    const FMythicCrimeRecord &Crime, EMythicViolenceReportOutcome Outcome) {
    if (IsViolentCrime(Crime.Kind)) {
        for (FMythicViolenceDecision &Decision : RecentViolenceDecisions) {
            if (Decision.IncidentId == Crime.IncidentId && Decision.CrimeKind == Crime.Kind
                && Decision.Jurisdiction == Crime.ViolatedFaction && Decision.WorldTime == Crime.WorldTime
                && (!Crime.ActionTag.IsValid() || Decision.ActionTag == Crime.ActionTag)
                && Decision.ReportOutcome == EMythicViolenceReportOutcome::AwaitingWitness) {
                Decision.ReportOutcome = Outcome;
                Decision.DirectWitnessCount = Crime.DirectWitnessCount;
                Decision.bVictimReported = Crime.bVictimReported;
                Decision.BystanderWitnessIds = Crime.BystanderWitnessIds;
                break;
            }
        }
    }

    for (FMythicFactionLawReview &Review : RecentFactionLawDecisions) {
        if (Review.IncidentId != Crime.IncidentId || Review.WorldTime != Crime.WorldTime
            || (Crime.ActionTag.IsValid() && Review.ActionTag != Crime.ActionTag)) {
            continue;
        }
        const auto UpdateReport = [&Crime, Outcome](const FMythicFactionLawRuling &Ruling, FMythicFactionLawReportStatus &Status) {
            if (Status.Outcome == EMythicViolenceReportOutcome::AwaitingWitness && Ruling.Faction == Crime.ViolatedFaction
                && Ruling.CrimeKind == Crime.Kind) {
                Status.Outcome = Outcome;
                Status.DirectWitnessCount = Crime.DirectWitnessCount;
                Status.bVictimReported = Crime.bVictimReported;
            }
        };
        UpdateReport(Review.Decision.Territory, Review.TerritoryReport);
        UpdateReport(Review.Decision.Command, Review.CommandReport);
    }
}

void UMythicActionEventSubsystem::ConfirmCrime(FMythicCrimeRecord Crime, const FMythicWitnessClaim &Claim) {
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client) {
        return;
    }
    if (!Crime.IncidentId.IsValid() || Crime.Kind == EMythicCrimeKind::None || !HasCulprit(Crime.PerpPlayerKey, Crime.PerpEntityId)
        || !Crime.ViolatedFaction.IsValid() || Crime.DirectWitnessCount == 0) {
        ResolveCrimeReport(Crime, EMythicViolenceReportOutcome::Rejected);
        return;
    }

    const FCrimeKey Key{Crime.IncidentId, Crime.ViolatedFaction.Index};
    FConfirmedCrime *Previous = ConfirmedCrimes.Find(Key);
    const EMythicCrimeKind PreviousKind = Previous ? Previous->Kind : EMythicCrimeKind::None;
    if (Previous) {
        if (!FindCase(Crime)) {
            ResolveCrimeReport(Crime, EMythicViolenceReportOutcome::Rejected);
            return;
        }
        if (!IsMurderUpgrade(PreviousKind, Crime.Kind)) {
            ResolveCrimeReport(Crime, EMythicViolenceReportOutcome::Duplicate);
            return;
        }
        Previous->Kind = Crime.Kind;
    } else {
        ConfirmedCrimes.Add(Key, {Crime.Kind, Crime.SubjectEntityId, Crime.PerpPlayerKey, Crime.PerpEntityId});
    }

    const auto IsSameOffense = [&Crime](const FMythicCrimeRecord &Existing) {
        return Existing.IncidentId == Crime.IncidentId && Existing.ViolatedFaction == Crime.ViolatedFaction;
    };
    FMythicCrimeRecord *Queued = Previous ? CrimeReports.PendingReports.FindByPredicate(
        [&](const FMythicCrimeRecord &Existing) { return !Existing.bPropagated && IsSameOffense(Existing); }) : nullptr;
    if (Queued) {
        *Queued = Crime;
    } else {
        CrimeReports.PendingReports.Add(Crime);
    }

    RecentCrimeIncidents.RemoveAll(IsSameOffense);
    if (RecentCrimeIncidents.Num() >= UMythicRelationsAndLawSettings::Get().DecisionHistory) {
        RecentCrimeIncidents.RemoveAt(0, 1, EAllowShrinking::No);
    }
    RecentCrimeIncidents.Add(Crime);

    ResolveCrimeReport(Crime, PreviousKind == EMythicCrimeKind::None
        ? EMythicViolenceReportOutcome::Confirmed : EMythicViolenceReportOutcome::Upgraded);
    UE_LOG(LogMythActionEvent, Verbose, TEXT("Crime confirmed: Incident=%s Kind=%d Prior=%d Faction=%d Witnesses=%d VictimReported=%d"),
           *Crime.IncidentId.ToString(EGuidFormats::Short), static_cast<int32>(Crime.Kind), static_cast<int32>(PreviousKind),
           static_cast<int32>(Crime.ViolatedFaction.Index), static_cast<int32>(Crime.DirectWitnessCount),
           static_cast<int32>(Crime.bVictimReported));

    if (UMythicLivingWorldSubsystem *LW = LivingWorldSubsystem.Get()) {
        FMythicWorldEvent Event;
        Event.Cell = Crime.Cell;
        Event.IncidentId = Crime.IncidentId;
        if (Crime.Kind == EMythicCrimeKind::Assault) {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_ASSAULT;
        } else if (Crime.Kind == EMythicCrimeKind::Murder) {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED_MURDER;
        } else {
            Event.EventTag = TAG_LIVINGWORLD_EVENT_CRIME_CONFIRMED;
        }
        Event.PrimaryFaction = Crime.ViolatedFaction;
        Event.SecondaryFaction = Crime.PerpFaction;
        Event.PerpEntityId = Crime.PerpEntityId;
        Event.VictimEntityId = Crime.SubjectEntityId;
        Event.Significance = 1.0f;
        Event.MoralVector = Crime.ActionMoralVector;
        Event.CategoryFlags = EMythicEventCategory::Crime;
        LW->SubmitWorldEvent(Event, nullptr, nullptr, &Claim);
    }
}

void UMythicActionEventSubsystem::RetireCrimeReports() {
    CrimeReports.FlushPropagated();
    if (ConfirmedCrimes.IsEmpty()) return;

    // An assault can still become murder while the fight or its witness reviews are open.
    TSet<FGuid> Pending;
    Pending.Reserve(CrimeReports.Num() + PendingEvents.Num());
    for (const auto& Report : CrimeReports.PendingReports) Pending.Add(Report.IncidentId);
    for (const auto& Review : PendingEvents) Pending.Add(Review.IncidentId);
    for (auto It = ConfirmedCrimes.CreateIterator(); It; ++It) {
        const auto& Id = It.Key().IncidentId;
        if (!Pending.Contains(Id) && !Incidents.IsActive(Id)) It.RemoveCurrent();
    }
}

UMythicActionEventSubsystem::FConfirmedCrime *UMythicActionEventSubsystem::FindCase(const FMythicCrimeRecord &Crime) {
    FConfirmedCrime *Case = ConfirmedCrimes.Find({Crime.IncidentId, Crime.ViolatedFaction.Index});
    return Case && Case->PerpPlayerKey == Crime.PerpPlayerKey && Case->PerpEntityId == Crime.PerpEntityId
        && Case->SubjectEntityId == Crime.SubjectEntityId ? Case : nullptr;
}

float UMythicActionEventSubsystem::ConsumeAdditionalCrimePenalty(const FMythicCrimeRecord &Crime, float TotalPenalty) {
    FConfirmedCrime *Confirmation = FindCase(Crime);
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !Confirmation || Confirmation->Kind != Crime.Kind
        || !FMath::IsFinite(TotalPenalty) || TotalPenalty <= Confirmation->AppliedPenalty) {
        return 0.0f;
    }

    const float Increase = TotalPenalty - Confirmation->AppliedPenalty;
    Confirmation->AppliedPenalty = TotalPenalty;
    return Increase;
}

bool UMythicActionEventSubsystem::ClaimGuardDispatch(const FMythicCrimeRecord &Crime) {
    FConfirmedCrime *Confirmation = FindCase(Crime);
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !Confirmation || Confirmation->bGuardDispatchClaimed
        || Confirmation->Kind != Crime.Kind || Confirmation->AppliedPenalty <= 0.0f) {
        return false;
    }
    Confirmation->bGuardDispatchClaimed = true;
    return true;
}

void UMythicActionEventSubsystem::InstallWitnessClaims(TArray<FMythicPendingActionEvent> &&Restored) {
    if (auto *Threats = GetWorld()->GetSubsystem<UMythicPublicThreatSubsystem>()) {
        for (const auto &Event : PendingEvents) {
            if (Event.DefenseFaction.IsValid()) Threats->DiscardDefenseWitnessPass(Event);
        }
    }
    ReleaseWaiters();
    PendingEvents = MoveTemp(Restored);
    UnboundClaims = PendingEvents.Num();
    PendingWitnessResults.Reset();
    CrimeReports.PendingReports.Reset();
    RecentCrimeIncidents.Reset();
    RecentViolenceDecisions.Reset();
    RecentFactionLawDecisions.Reset();
    ConfirmedCrimes.Reset();
}

void UMythicActionEventSubsystem::RebindWitnessClaims() {
    if (!UnboundClaims) return;
    // Checkpoint installation precedes the new identity bindings. Resolve only the first restored batch.
    auto *Players = GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const auto *Presentations = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    for (int32 Index = 0; Index < FMath::Min(PendingEvents.Num(), UnboundClaims); ++Index) {
        auto &Event = PendingEvents[Index];
        if (Players) Event.Perpetrator = Players->GetPawnForKey(Event.PerpPlayerKey);
        Event.bAwaitingPawn = IsViolentCrime(Event.CrimeKind) && !Event.PerpPlayerKey.IsEmpty() && !Event.Perpetrator.IsValid();
        if (Event.bAwaitingPawn) ++WaitingForPawn;
        FMythicEntityPresentationInstance Instance;
        if (Presentations && Presentations->FindAuthorityInstance(Event.SubjectEntityId, Instance)) {
            if (auto *View = Presentations->ResolvePresentationComponent(Instance)) {
                Event.Victim = View->GetOwner();
            }
        }
    }
    UnboundClaims = 0;
    if (WaitingForPawn) {
        if (Players) Players->OnPawnAvailable.AddUObject(this, &ThisClass::ResumeWitnessClaims);
        ExpireWitnessClaims();
    }
}

void UMythicActionEventSubsystem::ResumeWitnessClaims(const FString &PlayerKey, APawn *Pawn) {
    for (auto &Row : PendingEvents) {
        if (Row.bAwaitingPawn && Row.PerpPlayerKey == PlayerKey) {
            Row.Perpetrator = Pawn;
            Row.bAwaitingPawn = false;
            --WaitingForPawn;
        }
    }
    if (!WaitingForPawn) ReleaseWaiters();
}

void UMythicActionEventSubsystem::ExpireWitnessClaims() {
    WitnessDeadline = 0;
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    const double Now = Clock->GetWorldTime();
    const double Window = GetDefault<UMythicClockSettings>()->BeliefWindowSeconds;
    double Next = MAX_dbl;
    for (auto &Row : PendingEvents) {
        if (!Row.bAwaitingPawn) continue;
        const double End = Row.WorldEvent.WorldTime + Window;
        if (End > Now) {
            Next = FMath::Min(Next, End);
        } else {
            Row.bFullyProcessed = true;
            Row.bAwaitingPawn = false;
            --WaitingForPawn;
        }
    }
    FlushProcessedEvents();
    if (WaitingForPawn) {
        WitnessDeadline = Clock->ScheduleAt(Next, FSimpleDelegate::CreateUObject(this, &ThisClass::ExpireWitnessClaims));
    } else {
        ReleaseWaiters();
    }
}

void UMythicActionEventSubsystem::ReleaseWaiters() {
    if (auto *Players = GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>()) {
        Players->OnPawnAvailable.RemoveAll(this);
    }
    if (WitnessDeadline) {
        if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) Clock->Cancel(WitnessDeadline);
        WitnessDeadline = 0;
    }
    WaitingForPawn = 0;
}

void UMythicActionEventSubsystem::Deinitialize() {
    CombatOutcomes.Reset();
    LifeStates.Flush();
    ReleaseWaiters();
    PendingEvents.Reset();
    LivingWorldSubsystem = nullptr;
    Super::Deinitialize();
}

void UMythicActionEventSubsystem::FlushProcessedEvents() {
    PendingEvents.RemoveAll([this](const FMythicPendingActionEvent &Event) {
        if (!Event.bFullyProcessed) {
            return false;
        }

        if (Event.DefenseFaction.IsValid()) {
            if (UMythicPublicThreatSubsystem *Threats = GetWorld()->GetSubsystem<UMythicPublicThreatSubsystem>()) {
                Threats->DiscardDefenseWitnessPass(Event);
            }
        }

        FMythicCrimeRecord Unreported;
        Unreported.IncidentId = Event.IncidentId;
        Unreported.Kind = Event.CrimeKind;
        Unreported.ActionTag = Event.WorldEvent.EventTag;
        Unreported.ViolatedFaction = Event.Jurisdiction;
        Unreported.WorldTime = Event.WorldEvent.WorldTime;
        ResolveCrimeReport(Unreported, EMythicViolenceReportOutcome::NoWitness);
        return true;
    });
}

void UMythicActionEventSubsystem::FlushProcessedWitnessResults() {
    PendingWitnessResults.Reset();
}

FMythicCellCoord UMythicActionEventSubsystem::ResolveActorCell(const AActor *Actor) const {
    if (!Actor || !LivingWorldSubsystem.Get()) {
        return FMythicCellCoord(0, 0);
    }

    const UMythicTerritoryGrid *Grid = LivingWorldSubsystem.Get()->GetTerritoryGrid();
    if (!Grid) {
        return FMythicCellCoord(0, 0);
    }

    return Grid->WorldToCell(Actor->GetActorLocation());
}

FMythicFactionId UMythicActionEventSubsystem::ResolveActorFaction(const AActor *Actor) const {
    const UMythicLivingWorldSubsystem *LivingWorld = LivingWorldSubsystem.Get();
    const UMythicFactionDatabase *FactionDB = LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
    return MythicCurrency::ResolveActorFaction(Actor, FactionDB);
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

    // Matched by hierarchy so a row on a family covers everything under it. The most specific row wins, or a
    // leaf row could never narrow what its family already claimed.
    FGameplayTag BestCounter;
    int32 BestDepth = -1;
    for (const TPair<FGameplayTag, FGameplayTag> &Row : UMythicWorldRecordSettings::Get().ActionDeedCounters) {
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
