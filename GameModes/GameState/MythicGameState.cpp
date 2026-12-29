#include "MythicGameState.h"
#include "Mythic.h"
#include "Misc/App.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "GameFramework/Controller.h"
#include "GameFramework/WorldSettings.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "AI/Party/PartySubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicSessionSettings.h"
#include "UI/HUD/MythicHudNotice.h"

#define LOCTEXT_NAMESPACE "MythicGameState"

AMythicGameState::AMythicGameState(const FObjectInitializer &ObjectInitializer) {
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    ServerWorldTimeSecondsUpdateFrequency = 0.0f;

    bReplicateUsingRegisteredSubObjectList = true;
}

void AMythicGameState::PostInitializeComponents() {
    Super::PostInitializeComponents();

    SetWorldTier(WorldTier);
    if (HasAuthority()) {
        // Slot installation may replace these defaults before the first actor begins play.
        SeedSessionRules();
    }
}

void AMythicGameState::PublishClock(const FMythicClockAnchor &Anchor) {
    check(HasAuthority());
    if (ClockAnchor.Epoch == Anchor.Epoch && ClockAnchor.bPaused == Anchor.bPaused) {
        return;
    }
    ClockAnchor = Anchor;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicGameState, ClockAnchor, this);
    ForceNetUpdate();
}

void AMythicGameState::OnRep_ClockAnchor() {
    GetWorld()->GetSubsystem<UMythicClockSubsystem>()->ReceiveAnchor(ClockAnchor);
}

namespace {
double NetworkTimestamp(const UWorld& World) {
    const auto* Settings = World.GetWorldSettings();
    if (World.IsPaused() || !Settings || !FMath::IsNearlyEqual(Settings->GetEffectiveTimeDilation(), 1.f)) {
        return World.GetTimeSeconds();
    }
    // Unreal advances the world at frame start. Include the host's work up to the point of transmission.
    const double Elapsed = FPlatformTime::Seconds() - FApp::GetCurrentTime();
    return World.GetTimeSeconds() + FMath::Clamp(Elapsed, 0., double(Settings->MaxUndilatedFrameTime));
}
}

double AMythicGameState::GetServerWorldTimeSeconds() const {
    const UWorld* World = GetWorld();
    if (World && bUseAuthorityFrameTime && !World->bInTick) return NetworkTimestamp(*World);
    if (World && !HasAuthority() && bHasPreciseServerTimeDelta && !World->IsPaused()) {
        const auto* Settings = World->GetWorldSettings();
        if (!Settings || FMath::IsNearlyEqual(Settings->GetEffectiveTimeDilation(), 1.f)) {
            return FPlatformTime::Seconds() + PreciseServerTimeDelta;
        }
    }
    return Super::GetServerWorldTimeSeconds();
}

double AMythicGameState::GetServerTimeSampleAgeSeconds() const {
    const UWorld *World = GetWorld();
    if (!World || HasAuthority() || !bHasPreciseServerTimeDelta) {
        return 0.0;
    }
    return FMath::Max(0.0, FPlatformTime::Seconds() - LastServerTimeSampleRealTime);
}

void AMythicGameState::RecordServerTimeSample(double ReplicatedSeconds, double LocalSeconds, double OneWayLagSeconds) {
    if (!FMath::IsFinite(ReplicatedSeconds) || !FMath::IsFinite(LocalSeconds)) {
        return;
    }
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    const int32 WindowSize = ClockSettings ? FMath::Max(1, ClockSettings->ServerTimeFilterWindowSize) : 1;
    const double SnapThreshold = ClockSettings ? FMath::Max(0.0, ClockSettings->ServerTimeSnapThresholdSeconds) : 0.0;
    const double MaxLag = ClockSettings ? FMath::Max(0.0, ClockSettings->ServerTimeMaxLagCompensationSeconds) : 0.0;
    const int32 SnapConfirm = ClockSettings ? FMath::Max(1, ClockSettings->ServerTimeSnapConfirmSamples) : 1;
    const double OneWayLag = FMath::IsFinite(OneWayLagSeconds) ? FMath::Clamp(OneWayLagSeconds, 0.0, MaxLag) : 0.0;
    const double RawDelta = ReplicatedSeconds - LocalSeconds;
    const double SampleDelta = RawDelta + OneWayLag;

    const bool bOutlier = bHasPreciseServerTimeDelta && SnapThreshold > 0.0
        && FMath::Abs(SampleDelta - PreciseServerTimeDelta) > SnapThreshold;
    if (bOutlier) {
        if (ConsecutiveSnapOutliers == 0 || FMath::Abs(SampleDelta - PendingSnapDelta) > SnapThreshold) {
            ConsecutiveSnapOutliers = 1;
        } else {
            ++ConsecutiveSnapOutliers;
        }
        PendingSnapDelta = SampleDelta;
        if (ConsecutiveSnapOutliers < SnapConfirm) {
            return;
        }
    }

    ConsecutiveSnapOutliers = 0;
    if (!bHasPreciseServerTimeDelta || bOutlier || ServerTimeSamples.Num() > WindowSize) {
        ServerTimeSamples.Reset(WindowSize);
        ServerTimeSamples.Add({RawDelta, OneWayLag});
        ServerTimeSampleCursor = 0;
        PreciseServerTimeDelta = SampleDelta;
        bHasPreciseServerTimeDelta = true;
        return;
    }

    const FServerTimeSample Entry{RawDelta, OneWayLag};
    if (ServerTimeSamples.Num() < WindowSize) {
        ServerTimeSamples.Add(Entry);
    } else {
        ServerTimeSamples[ServerTimeSampleCursor] = Entry;
        ServerTimeSampleCursor = (ServerTimeSampleCursor + 1) % WindowSize;
    }

    TArray<double, TInlineAllocator<32>> SortedRaw;
    SortedRaw.Reserve(ServerTimeSamples.Num());
    double MinLag = ServerTimeSamples[0].OneWayLag;
    for (const FServerTimeSample &Sample : ServerTimeSamples) {
        SortedRaw.Add(Sample.RawDelta);
        MinLag = FMath::Min(MinLag, Sample.OneWayLag);
    }
    SortedRaw.Sort();
    const int32 Count = SortedRaw.Num();
    double Target = SortedRaw[Count / 2] + MinLag;
    // A packet cannot arrive before it was sent. Require several separate frames to establish that lower bound.
    if (Count >= SnapConfirm) Target = FMath::Max(Target, SortedRaw[Count - SnapConfirm]);
    const double Gain = 2.0 / (Count + 1);
    PreciseServerTimeDelta = FMath::Clamp(FMath::Lerp(PreciseServerTimeDelta, Target, Gain),
                                          SortedRaw[0] + MinLag, SortedRaw.Last() + MinLag);
}

void AMythicGameState::OnRep_ReplicatedWorldTimeSecondsDouble() {
    LastServerTimeSampleRealTime = FPlatformTime::Seconds();
    // Streaming can queue several packets in one frame. Only the newest can confirm a clock change.
    bServerTimePending = true;
    if (!bHasPreciseServerTimeDelta) ApplyReceivedServerTime();
}

void AMythicGameState::ApplyReceivedServerTime() {
    bServerTimePending = false;
    const UWorld *World = GetWorld();
    if (!World) return;
    double OneWayLag = 0.0;
    if (const UNetDriver *Driver = World->GetNetDriver()) {
        if (const UNetConnection *ServerConnection = Driver->ServerConnection) {
            if (ServerConnection->AvgLag > 0.0f) {
                OneWayLag = static_cast<double>(ServerConnection->AvgLag) * 0.5;
            }
        }
    }
    RecordServerTimeSample(ReplicatedWorldTimeSecondsDouble, LastServerTimeSampleRealTime, OneWayLag);
    if (bHasPreciseServerTimeDelta) {
        ServerWorldTimeSecondsDelta = static_cast<float>((FPlatformTime::Seconds() + PreciseServerTimeDelta) - World->GetTimeSeconds());
    }
}

void AMythicGameState::SetWorldTier(uint8 NewWorldTier) {
    WorldTier = FMath::Clamp<uint8>(NewWorldTier, 1, MaxWorldTier);
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicGameState, WorldTier, this);
    WorldTierRates = WorldTierCurves.At(WorldTier);
    if (HasAuthority() && HighestWorldTier < WorldTier) {
        HighestWorldTier = ComputeHighestTier(HighestWorldTier, WorldTier);
        MARK_PROPERTY_DIRTY_FROM_NAME(AMythicGameState, HighestWorldTier, this);
    }
}

void AMythicGameState::OnRep_WorldTier() {
    WorldTierRates = WorldTierCurves.At(WorldTier);
}

void AMythicGameState::AdvanceWorldTier() {
    if (!HasAuthority()) {
        UE_LOG(Myth, Warning, TEXT("AdvanceWorldTier ignored on non-authority GameState"));
        return;
    }

    SetWorldTier(ComputeAdvancedWorldTier(WorldTier, MaxWorldTier));

    UE_LOG(Myth, Log, TEXT("AdvanceWorldTier: WorldTier now %d (highest reached %d)"), WorldTier, HighestWorldTier);
}

void AMythicGameState::AdmitPlayer(AController &Controller) {
    auto *Player = Controller.GetPlayerState<AMythicPlayerState>();
    if (!HasAuthority() || !Player || Player->GetWorld() != GetWorld()) return;

    auto &Seat = Player->PartySeat;
    const bool bTaken = Seat.Number && Roster.ContainsByPredicate([&](const auto &Other) {
        return Other.Get() != Player && Other->PartySeat.Number == Seat.Number;
    });
    if (!Seat.Number || bTaken) Seat.Number = ++LastSeat;
    else LastSeat = FMath::Max(LastSeat, Seat.Number);
    Seat.bHost = GetNetMode() == NM_ListenServer && Controller.IsLocalController();
    Seat.bSetsRules = GetNetMode() != NM_Standalone && Player->IsSessionAdmin();
    Player->ForceNetUpdate();
    RefreshRoster();
}

void AMythicGameState::RefreshRoster() {
    Roster.Reset();
    const auto *Rules = GetDefault<UMythicSessionSettings>();
    TMap<FString, int32> Names;
    for (APlayerState *State : PlayerArray) {
        auto *Player = Cast<AMythicPlayerState>(State);
        if (!IsValid(Player) || Player->IsOnlyASpectator() || Player->IsInactive() || !Player->PartySeat.Number) continue;
        Roster.Add(Player);
        const FString Name = Player->GetPlayerName().TrimStartAndEnd();
        Player->RosterName = Name.IsEmpty() ? Rules->UnnamedPlayerName : FText::AsCultureInvariant(Name);
        ++Names.FindOrAdd(Player->RosterName.ToString());
    }
    Roster.Sort([](const AMythicPlayerState &A, const AMythicPlayerState &B) {
        if (A.PartySeat.bHost != B.PartySeat.bHost) return A.PartySeat.bHost;
        return A.PartySeat.Number < B.PartySeat.Number;
    });
    for (auto &Player : Roster) {
        FText &Name = Player->RosterName;
        Name = Rules->PublicName(Name, Player->PartySeat.Number, Names.FindRef(Name.ToString()) > 1);
    }
    OnRosterChanged.Broadcast();
}

void AMythicGameState::AddPlayerState(APlayerState *PlayerState) {
    Super::AddPlayerState(PlayerState);
    RefreshRoster();
    if (HasAuthority()) {
        if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
            Clock->SleepRosterChanged();
        }
    }
}

void AMythicGameState::RemovePlayerState(APlayerState *PlayerState) {
    Super::RemovePlayerState(PlayerState);
    RefreshRoster();
    if (HasAuthority()) {
        if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
            Clock->SleepRosterChanged();
        }
    }
}

void AMythicGameState::PreReplication(IRepChangedPropertyTracker& Tracker) {
    Super::PreReplication(Tracker);
    if (HasAuthority()) {
        ReplicatedWorldTimeSecondsDouble = bUseAuthorityFrameTime ? NetworkTimestamp(*GetWorld()) : Super::GetServerWorldTimeSeconds();
    }
}

void AMythicGameState::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    if (HasAuthority()) {
        bUseAuthorityFrameTime = DeltaSeconds > 0.f && GetWorld()->GetNetDriver() && !GetWorld()->IsPlayingReplay()
            && !FApp::UseFixedTimeStep() && !FApp::IsBenchmarking() && GEngine
            && !GEngine->bUseFixedFrameRate && !GEngine->GetCustomTimeStep();
    } else if (bServerTimePending) {
        ApplyReceivedServerTime();
    }
}

void AMythicGameState::BeginPlay() {
    Super::BeginPlay();

    if (UWorld *World = GetWorld()) {
        if (UMythicHarvestWorldSubsystem *HarvestWorld =
                World->GetSubsystem<UMythicHarvestWorldSubsystem>()) {
            HarvestWorld->RegisterPresentationCoordinator(*this);
        }
    }

    if (ArmorMitigationCurveRowHandle.IsNull()) {
        UE_LOG(Myth, Error, TEXT("MythicGameState: ArmorMitigationCurveRowHandle is unset - Armor will provide no mitigation."));
    }
}

#if WITH_EDITOR
EDataValidationResult AMythicGameState::IsDataValid(FDataValidationContext &Context) const {
    const auto Inherited = Super::IsDataValid(Context);
    return WorldTierCurves.Validate(Context, MaxWorldTier) ? Inherited : EDataValidationResult::Invalid;
}
#endif

void AMythicGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Push;
    Push.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicGameState, WorldTier, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicGameState, HighestWorldTier, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicGameState, ClockAnchor, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicGameState, SessionRules, Push);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicGameState, HarvestPresentationStreamToken, Push);
}

void AMythicGameState::SeedSessionRules() {
    const UMythicSessionSettings *Settings = GetDefault<UMythicSessionSettings>();
    SessionRules.Values = FMythicSessionRules::Merge(Settings->Rules, SessionRules.Values);
    LastSeenSessionRules = SessionRules;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicGameState, SessionRules, this);
}

void AMythicGameState::PublishSessionRules() {
    ++SessionRules.Revision;
    LastSeenSessionRules = SessionRules;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicGameState, SessionRules, this);
    ForceNetUpdate();
}

float AMythicGameState::GetSessionRule(FGameplayTag Rule) const {
    return FMythicSessionRules::Resolve(SessionRules, GetDefault<UMythicSessionSettings>()->Rules, Rule);
}

bool AMythicGameState::GetSessionRuleBool(FGameplayTag Rule) const {
    return FMythicSessionRules::ResolveBool(SessionRules, GetDefault<UMythicSessionSettings>()->Rules, Rule);
}

float AMythicGameState::ResolveSessionRule(const UWorld *World, const FGameplayTag &Rule) {
    const AMythicGameState *GS = World ? World->GetGameState<AMythicGameState>() : nullptr;
    if (GS) {
        return GS->GetSessionRule(Rule);
    }
    static const FMythicSessionRuleSet Empty;
    return FMythicSessionRules::Resolve(Empty, GetDefault<UMythicSessionSettings>()->Rules, Rule);
}

bool AMythicGameState::ResolveSessionRuleBool(const UWorld *World, const FGameplayTag &Rule) {
    return ResolveSessionRule(World, Rule) >= 0.5f;
}

bool AMythicGameState::AuthoritySetSessionRule(const FGameplayTag &Rule, float Value, const AController *Requester) {
    if (!HasAuthority()) {
        return false;
    }
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    const FMythicSessionRuleDefinition *Def = FMythicSessionRules::FindDefinition(Config, Rule);
    if (!Def) {
        UE_LOG(Myth, Warning, TEXT("AuthoritySetSessionRule: '%s' has no definition; write from %s ignored."),
               *Rule.ToString(), *GetNameSafe(Requester));
        return false;
    }
    const float Clamped = FMythicSessionRules::ClampToDefinition(*Def, Value);
    const float Old = FMythicSessionRules::Resolve(SessionRules, Config, Rule);
    if (!SessionRules.Set(Rule, Clamped)) {
        return false;
    }
    PublishSessionRules();
    UE_LOG(Myth, Log, TEXT("Session rule %s: %g -> %g (revision %u, by %s)"), *Rule.ToString(), Old, Clamped,
           SessionRules.Revision, *GetNameSafe(Requester));
    NotifySessionRuleChanged(Rule, Old, Clamped, true);
    return true;
}

void AMythicGameState::AuthorityRestoreSessionRules(TConstArrayView<FMythicSessionRuleValue> Saved) {
    if (!HasAuthority()) {
        return;
    }
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    // The persisted rows overlay the LIVE table, not the defaults: a rule that does not persist, or one changed
    // before the async world load landed, keeps the value the session already holds.
    FMythicSessionRuleSet Overlay = SessionRules;
    bool bAnyPersisted = false;
    for (const FMythicSessionRuleValue &Row : Saved) {
        const FMythicSessionRuleDefinition *Def = FMythicSessionRules::FindDefinition(Config, Row.Rule);
        if (Def && Def->bPersistsWithWorld) {
            Overlay.Set(Row.Rule, Row.Value);
            bAnyPersisted = true;
        }
    }
    if (!bAnyPersisted) {
        return;
    }
    auto Merged = FMythicSessionRules::Merge(Config, Overlay.Values);
    TArray<TPair<FGameplayTag, TPair<float, float>>> Changed;
    for (const FMythicSessionRuleValue &Row : Merged) {
        const float Old = FMythicSessionRules::Resolve(SessionRules, Config, Row.Rule);
        if (Old != Row.Value) {
            Changed.Emplace(Row.Rule, TPair<float, float>(Old, Row.Value));
        }
    }
    if (Changed.IsEmpty()) {
        return;
    }
    SessionRules.Values = MoveTemp(Merged);
    PublishSessionRules();
    for (const auto &Entry : Changed) {
        NotifySessionRuleChanged(Entry.Key, Entry.Value.Key, Entry.Value.Value, false);
    }
}

TArray<FMythicSessionRuleValue> AMythicGameState::GetPersistentSessionRules() const {
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    TArray<FMythicSessionRuleValue> Out;
    for (const FMythicSessionRuleValue &Row : SessionRules.Values) {
        const FMythicSessionRuleDefinition *Def = FMythicSessionRules::FindDefinition(Config, Row.Rule);
        if (Def && Def->bPersistsWithWorld) {
            Out.Add(Row);
        }
    }
    return Out;
}

void AMythicGameState::OnRep_SessionRules() {
    // First receipt is the seed, not a change: nothing on this client acted on an earlier table.
    if (LastSeenSessionRules.Values.IsEmpty() && LastSeenSessionRules.Revision == 0) {
        LastSeenSessionRules = SessionRules;
        return;
    }
    const FMythicSessionRuleSet Previous = LastSeenSessionRules;
    LastSeenSessionRules = SessionRules;
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    for (const FMythicSessionRuleValue &Row : SessionRules.Values) {
        const float Old = FMythicSessionRules::Resolve(Previous, Config, Row.Rule);
        if (Old != Row.Value) {
            NotifySessionRuleChanged(Row.Rule, Old, Row.Value, true);
        }
    }
}

void AMythicGameState::NotifySessionRuleChanged(const FGameplayTag &Rule, float OldValue, float NewValue, bool bRaiseNotice) {
    OnSessionRuleChangedNative.Broadcast(Rule, OldValue, NewValue);
    OnSessionRuleChanged.Broadcast(Rule, NewValue);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (UMythicPartySubsystem *Party = World->GetSubsystem<UMythicPartySubsystem>()) {
        Party->Reconcile();
    }
    if (!bRaiseNotice) {
        return;
    }

    const FMythicSessionRuleDefinition *Def = FMythicSessionRules::FindDefinition(GetDefault<UMythicSessionSettings>()->Rules, Rule);
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Receipt;
    Notice.StackKey = FName(*FString::Printf(TEXT("SessionRule.%s"), *Rule.ToString()));
    const FText Label = Def ? Def->Label : FText::FromName(Rule.GetTagName());
    if (!Def || Def->Kind == EMythicSessionRuleKind::Toggle) {
        Notice.Text = FText::Format(LOCTEXT("ToggleNotice", "{0} {1}"), Label,
                                    NewValue >= 0.5f ? LOCTEXT("On", "ON") : LOCTEXT("Off", "OFF"));
    }
    else {
        Notice.Text = FText::Format(LOCTEXT("NumberNotice", "{0} {1}"), Label, FText::AsNumber(NewValue));
    }
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        AMythicPlayerController *PC = Cast<AMythicPlayerController>(It->Get());
        if (PC && PC->IsLocalController()) {
            PC->RaiseHudNotice(Notice);
        }
    }
}


void AMythicGameState::OnRep_HarvestPresentationStreamToken() {
    if (UWorld *World = GetWorld()) {
        if (UMythicHarvestWorldSubsystem *HarvestWorld =
                World->GetSubsystem<UMythicHarvestWorldSubsystem>()) {
            HarvestWorld->RegisterPresentationCoordinator(*this);
        }
    }
}

bool AMythicGameState::CanSetHarvestPresentationStreamToken(
    const FMythicHarvestPresentationStreamToken &Token) const {
    if (!HasAuthority() || !Token.IsValid()) {
        return false;
    }
    if (!HarvestPresentationStreamToken.IsValid()) {
        return true;
    }
    const EMythicHarvestPresentationStreamOrder Order =
        FMythicHarvestPresentationStreamToken::Compare(
            Token, HarvestPresentationStreamToken);
    return Order == EMythicHarvestPresentationStreamOrder::Same
        || Order == EMythicHarvestPresentationStreamOrder::Newer;
}

bool AMythicGameState::SetHarvestPresentationStreamToken(
    const FMythicHarvestPresentationStreamToken &Token) {
    if (!CanSetHarvestPresentationStreamToken(Token)) {
        return false;
    }
    if (HarvestPresentationStreamToken == Token) {
        return true;
    }
    HarvestPresentationStreamToken = Token;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMythicGameState, HarvestPresentationStreamToken, this);
    ForceNetUpdate();
    return true;
}

float AMythicGameState::GetArmorMitigation(float Armor) const {
    const FRealCurve *Curve = ArmorMitigationCurveRowHandle.GetCurve(TEXT("ArmorMitigation"));
    return Curve ? FMath::Clamp(Curve->Eval(Armor), 0.0f, GetDefault<UMythicCombatSettings>()->MaxArmorMitigation) : 0.0f;
}

float AMythicGameState::EvaluateArmorMitigation(const UObject *WorldContextObject, float Armor) {
    const UWorld *World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
    const AMythicGameState *GS = World ? World->GetGameState<AMythicGameState>() : nullptr;
    return GS ? GS->GetArmorMitigation(Armor) : 0.0f;
}

#undef LOCTEXT_NAMESPACE
