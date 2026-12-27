
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "GAS/Combat/MythicCombatOutcomes.h"
#include "Settings/MythicCombatSettings.h"
#include "Mythic.h"
#include "Settings/MythicClockSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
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

bool UMythicActionEventSubsystem::Complete(FMythicActionEvent &Action) const {
    const UWorld &World = *GetWorld();
    const AActor *Doer = Action.Perpetrator.Get();
    const AActor *Subject = Action.Victim.Get();
    if (!Action.PerpetratorId.IsValid()) Action.PerpetratorId = MythicCurrency::ResolveEntityId(Doer);
    if (!Action.SubjectEntityId.IsValid()) Action.SubjectEntityId = MythicCurrency::ResolveEntityId(Subject);
    if (!Action.IncidentId.IsValid()) Action.IncidentId = FGuid::NewGuid();

    const AActor *Site = Subject ? Subject : Doer;
    if (!Action.IncidentLocation && Site) Action.IncidentLocation = Site->GetActorLocation();
    if (Action.OverrideCell.X < 0) {
        const auto *Grid = LivingWorldSubsystem ? LivingWorldSubsystem->GetTerritoryGrid() : nullptr;
        if (!Grid || !Action.IncidentLocation) return false;
        Action.OverrideCell = Grid->WorldToCell(*Action.IncidentLocation);
    }

    if (!Action.PerpFactionOverride.IsValid()) {
        Action.PerpFactionOverride = Doer ? ResolveActorFaction(Doer) : MythicCurrency::ResolveNpcFaction(World, Action.PerpetratorId);
    }
    if (!Action.VictimFactionOverride.IsValid() || !Action.SubjectRole.IsValid()) {
        const auto Row = MythicCurrency::ResolveNpc(World, Action.SubjectEntityId);
        const auto *Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        if (Identity && !Action.SubjectRole.IsValid()) Action.SubjectRole = Identity->GetRoleTag();
        if (!Action.VictimFactionOverride.IsValid()) {
            const auto Side = MythicCurrency::ResolveNpcFaction(World, Action.SubjectEntityId);
            Action.VictimFactionOverride = Side.IsValid() || !Subject ? Side : ResolveActorFaction(Subject);
        }
    }
    return true;
}

void UMythicActionEventSubsystem::Judge(FMythicActionEvent &Action) const {
    if (Action.Judgement) return;
    auto &Decision = Action.Judgement.Emplace();
    const UWorld &World = *GetWorld();
    const auto *Living = LivingWorldSubsystem.Get();
    const auto *Law = World.GetSubsystem<UMythicFactionLawSubsystem>();
    if (!Law || !Living || !Living->IsSystemActive() || !Action.ActionTag.IsValid() || Action.DefenseFaction.IsValid()
        || !Complete(Action) || !Action.PerpetratorId.IsValid()) {
        return;
    }
    if (Action.PerpetratorId.GetDomain() != EMythicEntityDomain::PlayerCharacter) {
        const auto Row = MythicCurrency::ResolveNpc(World, Action.PerpetratorId);
        const auto *Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        // No law binds a wolf, and soldiers at war answer to nobody for each other.
        if (!Identity || !Identity->GetRoleTag().IsValid()) return;
        const auto *Factions = Living->GetFactionDatabase();
        if (Action.PerpFactionOverride.IsValid() && Action.VictimFactionOverride.IsValid()
            && Factions->GetRelationship(Action.PerpFactionOverride, Action.VictimFactionOverride) == EMythicFactionRelation::Hostile) {
            return;
        }
    }

    FMythicFactionLawContext Context;
    Context.ActionTag = Action.ActionTag;
    Context.Culprit = Action.PerpetratorId;
    Context.SubjectEntityId = Action.SubjectEntityId;
    Context.Cell = Action.OverrideCell;
    Context.TerritorialFaction = Living->GetTerritoryGrid()->GetDominantFaction(Context.Cell);
    Context.TargetFaction = Action.VictimFactionOverride;
    Context.TargetRole = Action.SubjectRole;
    Context.Disposition = Action.ViolenceDisposition;
    Context.bOutlaw = MythicCombat::IsOutlawTarget(Context.TargetFaction, Context.TargetRole, Living);
    if (Action.ViolenceDisposition == EMythicViolenceDisposition::DefenseOfOthers) {
        Context.ActionFacts.AddTag(TAG_LAW_TARGET_PUBLIC_THREAT);
    }
    Decision = Law->Evaluate(Context);
    if (auto *Justice = World.GetSubsystem<UMythicJusticeSubsystem>()) Justice->Review(Action);
}

void UMythicActionEventSubsystem::DispatchAction(const FMythicActionEvent &Submitted, EDelivery Delivery) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicActionEvent_Submit);

    const UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LW = LivingWorldSubsystem.Get();
    if (!World || World->GetNetMode() == NM_Client || !LW || !LW->IsSystemActive()) return;

    FMythicActionEvent Action = Submitted;
    if (!Complete(Action)) {
        UE_LOG(LogMythActionEvent, Warning, TEXT("Dropped an action that names neither an actor, a cell nor a location"));
        return;
    }
    Judge(Action);

    FMythicPendingActionEvent PendingEvent;
    FMythicWorldEvent &WorldEvent = PendingEvent.WorldEvent;
    PendingEvent.DefenseFaction = Action.ActionTag == TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE ? Action.DefenseFaction : FMythicFactionId{};
    WorldEvent.Cell = Action.OverrideCell;
    WorldEvent.PrimaryFaction = PendingEvent.DefenseFaction.IsValid() ? PendingEvent.DefenseFaction : Action.PerpFactionOverride;
    WorldEvent.SecondaryFaction = Action.VictimFactionOverride;
    WorldEvent.EventTag = Action.ActionTag;
    WorldEvent.MoralVector = Action.MoralVector;
    WorldEvent.Significance = Action.Significance;
    WorldEvent.CategoryFlags = Action.CategoryFlags;
    WorldEvent.ActionCategory = Action.ActionCategory;
    WorldEvent.VisibilityGroup = Action.VisibilityGroup;
    WorldEvent.PerpEntityId = Action.PerpetratorId;
    WorldEvent.VictimEntityId = Action.SubjectEntityId;
    WorldEvent.IncidentId = Action.IncidentId;

    PendingEvent.StealthPerceptionScale = Action.StealthPerceptionScale;
    if (const AMythicCharacter *Doer = Cast<AMythicCharacter>(Action.Perpetrator.Get())) {
        PendingEvent.StealthPerceptionScale = FMath::Min(Action.StealthPerceptionScale, Doer->GetStealthPerceptionScale());
    }
    PendingEvent.Perpetrator = Action.Perpetrator;
    PendingEvent.Victim = Action.Victim;
    PendingEvent.bRepeat = Action.bRepeat;
    PendingEvent.IncidentLocation = Action.IncidentLocation.Get(FVector::ZeroVector);
    PendingEvent.Land = Action.Judgement->Territory.Faction;
    PendingEvent.Verdicts = UMythicJusticeSubsystem::ListVerdicts(Action);

    // The news of a crime is a record of its own, once the law knows about it.
    const bool bLawful = Action.PerpetratorId.IsValid() && PendingEvent.Verdicts.IsEmpty();
    if (Action.ViolenceDisposition != EMythicViolenceDisposition::None || bLawful) {
        WorldEvent.CategoryFlags &= ~EMythicEventCategory::Crime;
    }
    PendingEvent.Claim = Action.Claim;
    UMythicCausalFabric *Record = LW->GetCausalFabric();
    if (!PendingEvent.Claim.IsBound() && Delivery == EDelivery::Record && !PendingEvent.Verdicts.IsEmpty() && Record) {
        PendingEvent.Claim = Record->OpenWitnessClaim();
    }
    if (Delivery == EDelivery::WitnessesOnly) {
        // Witnesses can react immediately. Combat publishes the totals only when the incident closes.
        const auto *Grid = LW->GetTerritoryGrid();
        if (!Record || !Grid || !Grid->IsValidCoord(WorldEvent.Cell)) return;
        Record->PrepareEvent(WorldEvent, &PendingEvent.WitnessRadius);
    } else if (!LW->SubmitWorldEvent(WorldEvent, &PendingEvent.WitnessRadius, nullptr, &PendingEvent.Claim)) {
        return;
    }
    if (!Action.bRepeat && Action.ActionTag != TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE) {
        RecordDeed(Action.Perpetrator.Get(), Action.ActionTag);
    }
    for (auto &Verdict : PendingEvent.Verdicts) Verdict.Time = WorldEvent.WorldTime;
    PendingEvents.Add(MoveTemp(PendingEvent));

    if (const AActor *Site = Action.Victim.IsValid() ? Action.Victim.Get() : Action.Perpetrator.Get()) {
        UE_VLOG_LOCATION(Site, LogMythActionEvent, Log, Site->GetActorLocation(), 45.f, FColor::Orange,
                         TEXT("%s | cell %s | significance %.2f"), *Action.ActionTag.ToString(), *Action.OverrideCell.ToString(), Action.Significance);
    }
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
}

void UMythicActionEventSubsystem::RebindWitnessClaims() {
    if (!UnboundClaims) return;
    // Checkpoint installation precedes the new identity bindings. Resolve only the first restored batch.
    auto *Players = GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const auto *Presentations = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    for (int32 Index = 0; Index < FMath::Min(PendingEvents.Num(), UnboundClaims); ++Index) {
        auto &Event = PendingEvents[Index];
        const auto &Doer = Event.WorldEvent.PerpEntityId;
        const bool bPlayer = Doer.GetDomain() == EMythicEntityDomain::PlayerCharacter;
        if (Players && bPlayer) Event.Perpetrator = Players->GetPawnForEntity(Doer);
        Event.bAwaitingPawn = Event.IsViolent() && bPlayer && !Event.Perpetrator.IsValid();
        if (Event.bAwaitingPawn) ++WaitingForPawn;
        FMythicEntityPresentationInstance Instance;
        if (Presentations && Presentations->FindAuthorityInstance(Event.WorldEvent.VictimEntityId, Instance)) {
            if (auto *View = Presentations->ResolvePresentationComponent(Instance)) {
                Event.Victim = View->GetOwner();
            }
        }
    }
    UnboundClaims = 0;
    if (WaitingForPawn) {
        if (Players) Players->OnPlayerEntityPawnAvailable.AddUObject(this, &ThisClass::ResumeWitnessClaims);
        ExpireWitnessClaims();
    }
}

void UMythicActionEventSubsystem::ResumeWitnessClaims(const FMythicEntityId &Player, APawn *Pawn) {
    for (auto &Row : PendingEvents) {
        if (Row.bAwaitingPawn && Row.WorldEvent.PerpEntityId == Player) {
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
        Players->OnPlayerEntityPawnAvailable.RemoveAll(this);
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
        return true;
    });
}

void UMythicActionEventSubsystem::FlushProcessedWitnessResults() {
    PendingWitnessResults.Reset();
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
