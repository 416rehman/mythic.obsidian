#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/Abilities/MythicSkillActions.h"

#include "Engine/World.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicClockSettings.h"

double UMythicClockSubsystem::ServerSeconds(const UWorld &World) {
    const AGameStateBase *GameState = World.GetGameState();
    return GameState ? GameState->GetServerWorldTimeSeconds() : World.GetTimeSeconds();
}

double UMythicClockSubsystem::Now(const UWorld &World) {
    const auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    return Clock ? Clock->GetWorldTime() : ServerSeconds(World);
}

void UMythicClockSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Settings = GetDefault<UMythicClockSettings>();
    bUseRateCurve = ensureMsgf(Settings->HasValidRateCurve(), TEXT("Mythic Clock needs a strictly increasing daily rate curve."))
        && Settings->RateCurve.Num() > 2;
    LastCalendar = Settings->CalendarStart;
    FWorldDelegates::OnWorldPreActorTick.AddUObject(this, &ThisClass::Advance);
}

void UMythicClockSubsystem::Deinitialize() {
    FWorldDelegates::OnWorldPreActorTick.RemoveAll(this);
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    OnGroundingDue.Clear();
    SkillSchedule.Reset();
    ClearSleep();
    Deadlines.Reset();
    Deferred.Reset();
    Super::Deinitialize();
}

double UMythicClockSubsystem::GetWorldTime() const {
    // A client time correction may shorten this frame but cannot undo elapsed deadlines.
    if (Anchor.bPaused) {
        return Anchor.Epoch;
    }
    const double Seconds = Anchor.Epoch + ServerSeconds(*GetWorld());
    LastTime = FMath::Max(LastTime, bUseRateCurve ? Settings->ConvertSeconds(Seconds, false) : Seconds);
    return LastTime;
}

FTimespan UMythicClockSubsystem::GetTimespan() const {
    return Settings->GetTimespan(GetWorldTime());
}

float UMythicClockSubsystem::GetGameHour() const {
    return Settings->GetGameHour(GetWorldTime());
}

float UMythicClockSubsystem::GetDayFactor() const {
    return Settings->GetDayFactor(GetWorldTime());
}

EDayTime UMythicClockSubsystem::GetDayPhase() const {
    return Settings->GetDayPhase(GetGameHour());
}

ESeason UMythicClockSubsystem::GetSeason() const {
    return Settings->GetSeason(GetTimespan());
}

void UMythicClockSubsystem::SetPaused(bool bPaused) {
    if (bPaused != IsPaused()) {
        SetAnchor(GetWorldTime(), bPaused);
    }
}

void UMythicClockSubsystem::SetTimespan(FTimespan Calendar) {
    if (Calendar >= GetTimespan()) {
        const FTimespan Previous = LastCalendar;
        SetAnchor((Calendar - Settings->CalendarStart).GetTotalDays() * Settings->DayLengthSeconds, IsPaused());
        LastCalendar = Previous;
    }
}

void UMythicClockSubsystem::Restore(double WorldTime, bool bPaused) {
    if (GetWorld()->GetNetMode() != NM_Client && FMath::IsFinite(WorldTime) && WorldTime >= 0.) {
        ClearSleep();
        SetAnchor(WorldTime, bPaused);
    }
}

void UMythicClockSubsystem::SetAnchor(double WorldTime, bool bPaused) {
    UWorld *World = GetWorld();
    if (World->GetNetMode() == NM_Client || !FMath::IsFinite(WorldTime) || WorldTime < 0.0) {
        return;
    }
    RebaseCadences(GetWorldTime(), WorldTime);
    Anchor.bPaused = bPaused;
    const double Elapsed = bUseRateCurve ? Settings->ConvertSeconds(WorldTime, true) : WorldTime;
    Anchor.Epoch = bPaused ? WorldTime : Elapsed - ServerSeconds(*World);
    LastTime = WorldTime;
    // Restoring in a different season must not manufacture a season change for the Chronicle.
    LastCalendar = Settings->GetTimespan(WorldTime);
    if (auto *State = World->GetGameState<AMythicGameState>()) {
        State->PublishClock(Anchor);
    }
}

void UMythicClockSubsystem::ReceiveAnchor(const FMythicClockAnchor &Replicated) {
    if (GetWorld()->GetNetMode() == NM_Client) {
        const double Previous = GetWorldTime();
        Anchor = Replicated;
        LastTime = 0.0;
        RebaseCadences(Previous, GetWorldTime());
    }
}

TSharedRef<FMythicSkillActions> UMythicClockSubsystem::SkillActions() {
    if (!SkillSchedule) {
        SkillSchedule = MakeShared<FMythicSkillActions>();
        FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(this, [this](UWorld *World, ELevelTick, float) {
            if (World == GetWorld() && SkillSchedule) SkillSchedule.ToSharedRef()->AfterMovement();
        });
    }
    return SkillSchedule.ToSharedRef();
}

void UMythicClockSubsystem::Advance(UWorld *World, ELevelTick TickType, float DeltaSeconds) {
    if (World != GetWorld()) {
        return;
    }
    if (SkillSchedule) SkillSchedule.ToSharedRef()->Advance(*World);
    // A paused or restored calendar must neither block an arriving client nor replay missed collision probes.
    if (OnGroundingDue.IsBound() && World->GetRealTimeSeconds() >= NextGroundingPass) {
        const int32 Index = Settings->FindCadence(Settings->GroundingCadenceId);
        if (Settings->Cadences.IsValidIndex(Index)) {
            const auto &Row = Settings->Cadences[Index];
            const double Now = World->GetRealTimeSeconds();
            NextGroundingPass = Now + Row.IntervalSeconds;
            OnGroundingDue.Broadcast(Now, Row.BudgetFor(World->GetNetMode()));
        }
    }
    const double Time = GetWorldTime();
    const FTimespan Calendar = Settings->GetTimespan(Time);
    const FTimespan Previous = LastCalendar;
    LastCalendar = Calendar;
    const bool bHourChanged = Previous.GetTicks() / ETimespan::TicksPerHour != Calendar.GetTicks() / ETimespan::TicksPerHour;
    if (bHourChanged) {
        const ESeason Season = Settings->GetSeason(Calendar);
        const ESeason OldSeason = Settings->GetSeason(Previous);
        if (Season != OldSeason) {
            OnSeasonChanged.Broadcast(OldSeason, Season);
        }
        OnHourChanged.Broadcast(Previous.GetHours(), Calendar.GetHours());
        const EDayTime Phase = Settings->GetDayPhase(Calendar.GetHours());
        const EDayTime OldPhase = Settings->GetDayPhase(Previous.GetHours());
        if (Phase != OldPhase) {
            OnDayPhaseChanged.Broadcast(OldPhase, Phase);
        }
    }
    if (bHourChanged || (World->GetNetMode() != NM_DedicatedServer &&
        Previous.GetTicks() / ETimespan::TicksPerSecond != Calendar.GetTicks() / ETimespan::TicksPerSecond)) {
        OnCalendarChanged.Broadcast(Previous, Calendar);
    }
    if (!IsPaused() && !Deadlines.IsEmpty() && Deadlines.HeapTop().At <= Time) {
        RunDue(Time);
    }
}

uint64 UMythicClockSubsystem::ScheduleAt(double WorldTime, FSimpleDelegate Callback) {
    if (!Callback.IsBound() || !FMath::IsFinite(WorldTime)) {
        return 0;
    }
    Deadlines.HeapPush(FDeadline{WorldTime, ++LastHandle, INDEX_NONE, FCallback(TInPlaceType<FSimpleDelegate>{}, MoveTemp(Callback))});
    return LastHandle;
}

uint64 UMythicClockSubsystem::RegisterCadence(FName Id, TOptional<uint32> Seed, FSimpleDelegate Callback) {
    const int32 Index = Settings->FindCadence(Id);
    if (Index == INDEX_NONE || !Callback.IsBound()) {
        return 0;
    }
    const double Interval = Settings->Cadences[Index].IntervalSeconds;
    if (!FMath::IsFinite(Interval) || Interval <= 0.0) {
        return 0;
    }
    const double First = GetWorldTime() + (Seed.IsSet() ? FRandomStream(Seed.GetValue()).GetFraction() : 1.) * Interval;
    Deadlines.HeapPush(FDeadline{First, ++LastHandle, Index, FCallback(TInPlaceType<FSimpleDelegate>{}, MoveTemp(Callback))});
    return LastHandle;
}

uint64 UMythicClockSubsystem::RegisterCadence(FName Id, double FirstDue, FCountedSteps Callback) {
    const int32 Index = Settings->FindCadence(Id);
    if (GetWorld()->GetNetMode() == NM_Client || Index == INDEX_NONE || !Callback.IsBound()
        || !FMath::IsFinite(FirstDue) || FirstDue < 0.) {
        return 0;
    }
    const auto &Row = Settings->Cadences[Index];
    if (!FMath::IsFinite(Row.IntervalSeconds) || Row.IntervalSeconds <= 0.
        || FirstDue + Row.IntervalSeconds <= FirstDue || Row.BudgetFor(GetWorld()->GetNetMode()) <= 0) {
        return 0;
    }
    Deadlines.HeapPush(FDeadline{FirstDue, ++LastHandle, Index, FCallback(TInPlaceType<FCountedSteps>{}, MoveTemp(Callback))});
    return LastHandle;
}

void UMythicClockSubsystem::Cancel(uint64 Handle) {
    if (RunningCadence == Handle) {
        RunningCadence = 0;
        return;
    }
    const auto Matches = [Handle](const FDeadline &Entry) { return Entry.Handle == Handle; };
    if (const int32 Index = Deadlines.IndexOfByPredicate(Matches); Index != INDEX_NONE) {
        Deadlines.HeapRemoveAt(Index, EAllowShrinking::No);
    } else {
        Deferred.RemoveAllSwap(Matches, EAllowShrinking::No);
    }
}

void UMythicClockSubsystem::CancelHandle(const UWorld *World, uint64 &Handle) {
    if (Handle == 0) {
        return;
    }
    if (UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
        Clock->Cancel(Handle);
    }
    Handle = 0;
}

uint64 UMythicClockSubsystem::RegisterWorldCadence(const UWorld *World, FName CadenceId, TOptional<uint32> Seed,
                                                   FSimpleDelegate Callback) {
    UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    return Clock ? Clock->RegisterCadence(CadenceId, Seed, MoveTemp(Callback)) : 0;
}

bool UMythicClockSubsystem::IsCadenceDue(const UWorld &World, FName CadenceId, double LastRunTime) {
    return TryStepCadence(&World, CadenceId, LastRunTime);
}

bool UMythicClockSubsystem::TryStepCadence(const UWorld *World, FName CadenceId, double &InOutLastRunTime,
                                           double *OutNow, float *OutElapsed, double MinInterval) {
    const UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    const double BaseInterval = ClockSettings ? ClockSettings->CadenceInterval(CadenceId) : 0.0;
    if (!Clock || Clock->IsPaused() || BaseInterval <= 0.0) {
        return false;
    }
    const double Interval = FMath::Max(BaseInterval, MinInterval);
    const double Now = Clock->GetWorldTime();
    if (InOutLastRunTime >= 0.0 && Now >= InOutLastRunTime && Now - InOutLastRunTime < Interval) {
        return false;
    }
    if (OutElapsed) {
        *OutElapsed = (InOutLastRunTime >= 0.0 && Now >= InOutLastRunTime)
            ? static_cast<float>(Now - InOutLastRunTime)
            : static_cast<float>(Interval);
    }
    if (OutNow) {
        *OutNow = Now;
    }
    InOutLastRunTime = Now;
    return true;
}

void UMythicClockSubsystem::RebaseCadences(double Previous, double Current) {
    if (Current >= Previous) {
        return;
    }
    // Rolling back a save must not strand recurring jobs in the discarded future.
    auto Shift = [&](TArray<FDeadline> &Queue) {
        for (FDeadline &Entry : Queue) {
            if (Entry.Cadence != INDEX_NONE) {
                Entry.At = Current + FMath::Max(Entry.At - Previous, 0.0);
            }
        }
    };
    Shift(Deadlines);
    Shift(Deferred);
    Deadlines.Heapify();
}

void UMythicClockSubsystem::RunDue(double NowSeconds) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicClock_Deadlines);
    const ENetMode Mode = GetWorld()->GetNetMode();
    Remaining.Reset(Settings->Cadences.Num());
    for (const FMythicCadence &Row : Settings->Cadences) {
        Remaining.Add(Row.BudgetFor(Mode));
    }
    const uint64 StartHandle = LastHandle;
    while (!IsPaused() && !Deadlines.IsEmpty() && Deadlines.HeapTop().At <= NowSeconds) {
        FDeadline Entry;
        Deadlines.HeapPop(Entry, EAllowShrinking::No);
        if (Entry.Handle > StartHandle) {
            Deferred.Add(MoveTemp(Entry));
            continue;
        }
        if (Entry.Callback.IsType<FCountedSteps>()) {
            auto &Steps = Entry.Callback.Get<FCountedSteps>();
            if (!Steps.IsBound() || !Remaining.IsValidIndex(Entry.Cadence)) continue;
            const double Interval = Settings->Cadences[Entry.Cadence].IntervalSeconds;
            int32 &Budget = Remaining[Entry.Cadence];
            if (Budget <= 0) {
                Deadlines.HeapPush(MoveTemp(Entry));
                break;
            }

            // Gather only consecutive slots. Advance by the same additions as the worker to keep both
            // clocks aligned even for fractional intervals, including ties with ordinary deadlines.
            double Next = Entry.At;
            int32 Count = 0;
            do {
                ++Count;
                Next += Interval;
            } while (Count < Budget && Next <= NowSeconds && (Deadlines.IsEmpty() || Next < Deadlines.HeapTop().At
                || (Next == Deadlines.HeapTop().At && Entry.Handle < Deadlines.HeapTop().Handle)));

            RunningCadence = Entry.Handle;
            const int32 Accepted = FMath::Clamp(Steps.Execute(Count), 0, Count);
            if (!RunningCadence || !Steps.IsBound()) {
                RunningCadence = 0;
                continue;
            }
            RunningCadence = 0;
            Budget -= Accepted;
            if (Accepted == Count) {
                Entry.At = Next;
            } else {
                for (int32 Index = 0; Index < Accepted; ++Index) Entry.At += Interval;
            }
            Deadlines.HeapPush(MoveTemp(Entry));
            // Keep later jobs behind work the simulation could not yet accept. Never spin waiting on the writer.
            if (Accepted < Count) break;
            continue;
        }
        auto &Callback = Entry.Callback.Get<FSimpleDelegate>();
        if (!Callback.IsBound()) continue;
        if (Entry.Cadence == INDEX_NONE) {
            Callback.Execute();
            continue;
        }
        if (!Remaining.IsValidIndex(Entry.Cadence)) {
            continue;
        }
        if (Remaining[Entry.Cadence] <= 0) {
            Deferred.Add(MoveTemp(Entry));
            continue;
        }
        --Remaining[Entry.Cadence];
        const double Interval = Settings->Cadences[Entry.Cadence].IntervalSeconds;
        Entry.At = NowSeconds + Interval - FMath::Fmod(NowSeconds - Entry.At, Interval);
        RunningCadence = Entry.Handle;
        Callback.Execute();
        if (RunningCadence && Callback.IsBound()) {
            Deferred.Add(MoveTemp(Entry));
        }
        RunningCadence = 0;
    }
    for (FDeadline &Entry : Deferred) {
        Deadlines.HeapPush(MoveTemp(Entry));
    }
    Deferred.Reset();
}
