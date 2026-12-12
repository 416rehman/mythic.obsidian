#include "World/Clock/MythicClockSubsystem.h"

#include "Engine/World.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicClockSettings.h"

namespace {
double ServerSeconds(const UWorld &World) {
    const AGameStateBase *GameState = World.GetGameState();
    return GameState ? GameState->GetServerWorldTimeSeconds() : World.GetTimeSeconds();
}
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
        Restore(GetWorldTime(), bPaused);
    }
}

void UMythicClockSubsystem::SetTimespan(FTimespan Calendar) {
    if (Calendar >= GetTimespan()) {
        const FTimespan Previous = LastCalendar;
        Restore((Calendar - Settings->CalendarStart).GetTotalDays() * Settings->DayLengthSeconds, IsPaused());
        LastCalendar = Previous;
    }
}

void UMythicClockSubsystem::Restore(double WorldTime, bool bPaused) {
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
        State->ClockAnchor = Anchor;
        State->ForceNetUpdate();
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

void UMythicClockSubsystem::Advance(UWorld *World, ELevelTick TickType, float DeltaSeconds) {
    if (World != GetWorld()) {
        return;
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
    Deadlines.HeapPush(FDeadline{WorldTime, ++LastHandle, INDEX_NONE, MoveTemp(Callback)});
    return LastHandle;
}

uint64 UMythicClockSubsystem::RegisterCadence(FName Id, uint32 Seed, FSimpleDelegate Callback) {
    const int32 Index = Settings->Cadences.IndexOfByPredicate([Id](const FMythicCadence &Row) { return Row.Id == Id; });
    if (Index == INDEX_NONE || !Callback.IsBound()) {
        return 0;
    }
    const double Interval = Settings->Cadences[Index].IntervalSeconds;
    if (!FMath::IsFinite(Interval) || Interval <= 0.0) {
        return 0;
    }
    const double First = GetWorldTime() + FRandomStream(Seed).GetFraction() * Interval;
    Deadlines.HeapPush(FDeadline{First, ++LastHandle, Index, MoveTemp(Callback)});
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
        Remaining.Add(Mode == NM_Client ? Row.ClientBudget : Mode == NM_DedicatedServer ? Row.ServerBudget : Row.HostBudget);
    }
    const uint64 StartHandle = LastHandle;
    while (!IsPaused() && !Deadlines.IsEmpty() && Deadlines.HeapTop().At <= NowSeconds) {
        FDeadline Entry;
        Deadlines.HeapPop(Entry, EAllowShrinking::No);
        if (!Entry.Callback.IsBound()) {
            continue;
        }
        if (Entry.Handle > StartHandle) {
            Deferred.Add(MoveTemp(Entry));
            continue;
        }
        if (Entry.Cadence == INDEX_NONE) {
            Entry.Callback.Execute();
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
        Entry.Callback.Execute();
        if (RunningCadence && Entry.Callback.IsBound()) {
            Deferred.Add(MoveTemp(Entry));
        }
        RunningCadence = 0;
    }
    for (FDeadline &Entry : Deferred) {
        Deadlines.HeapPush(MoveTemp(Entry));
    }
    Deferred.Reset();
}
