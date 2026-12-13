#include "World/LivingWorld/Simulation/MythicWeatherSimulation.h"

#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Simulation/MythicWeatherCatalog.h"
#include "World/MythicTags_World.h"

FMythicWeatherSimulation::FMythicWeatherSimulation(const FMythicWeatherCatalog &InCatalog, int32 Seed, double Now)
    : Catalog(InCatalog), Random(Seed) {
    const auto *Clock = GetDefault<UMythicClockSettings>();
    const auto *Settings = GetDefault<UMythicWorldSimulationSettings>();
    SecondsPerMinute = Clock->DayLengthSeconds / FTimespan::FromDays(1).GetTotalMinutes();
    StartSeconds = Clock->CalendarStart.GetTotalMinutes() * SecondsPerMinute;
    SeasonSeconds = Clock->GetSeasonLength().GetTotalMinutes() * SecondsPerMinute;
    BlendSeconds = Settings->TransitionDurationInMins * SecondsPerMinute;
    SeasonSignificance = Settings->SeasonNewsSignificance;
    Season = SeasonAt(Now);
    State.Current = Catalog.Choose(INDEX_NONE, Season, Random);
    State.CurrentSeed = Random.GetUnsignedInt();
    ScheduleExpiry(Now);
    Published.Enqueue(State);
}

ESeason FMythicWeatherSimulation::SeasonAt(double Time) const {
    return UMythicClockSettings::SeasonAt(StartSeconds + Time, SeasonSeconds);
}

void FMythicWeatherSimulation::ScheduleExpiry(double Time) {
    const auto &Entry = Catalog.GetEntry(State.Current);
    const FRandomStream Front(State.CurrentSeed);
    Due = Time + SecondsPerMinute * Front.FRandRange(Entry.MinDurationInMinutes, Entry.MaxDurationInMinutes);
}

void FMythicWeatherSimulation::Request(int32 Asset, bool bInstant) {
    Requests.Enqueue(FRequest{bInstant ? ERequest::Instant : ERequest::Target, Asset});
}

void FMythicWeatherSimulation::SetPaused(bool bPaused) {
    Requests.Enqueue(FRequest{bPaused ? ERequest::Pause : ERequest::Resume});
}

void FMythicWeatherSimulation::SetWind(const FLinearColor &Position) {
    Requests.Enqueue(FRequest{ERequest::Wind, INDEX_NONE, Position});
}

void FMythicWeatherSimulation::Publish() {
    PendingFronts.Add(State);
}

void FMythicWeatherSimulation::Commit() {
    // A delayed game-thread callback must never see a later step that is still changing the world.
    for (const auto &Front : PendingFronts) {
        Published.Enqueue(Front);
    }
    PendingFronts.Reset();
}

bool FMythicWeatherSimulation::Read(FMythicWeatherProjection &Out) {
    check(IsInGameThread());
    return Published.Dequeue(Out);
}

void FMythicWeatherSimulation::ReportFront(UMythicCausalFabric &Record) const {
    const auto &Front = Catalog.GetEntry(State.Current);
    if (Front.bGeneratesWorldNews) {
        FMythicWorldEvent Event;
        Event.EventTag = Front.Tag;
        Event.CategoryFlags = EMythicEventCategory::Environment;
        Event.Significance = Front.WorldNewsSignificance;
        Record.Submit(Event);
    }
}

void FMythicWeatherSimulation::Tick(UMythicCausalFabric &Record) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldSim_Weather);
    const double Now = Record.GetSimulationTime();
    const ESeason NewSeason = SeasonAt(Now);
    if (Season != NewSeason) {
        Season = NewSeason;
        if (SeasonSignificance > 0) {
            FMythicWorldEvent Event;
            switch (Season) {
            case Spring: Event.EventTag = WORLD_EVENT_SEASON_SPRING; break;
            case Summer: Event.EventTag = WORLD_EVENT_SEASON_SUMMER; break;
            case Autumn: Event.EventTag = WORLD_EVENT_SEASON_AUTUMN; break;
            case Winter: Event.EventTag = WORLD_EVENT_SEASON_WINTER; break;
            }
            Event.CategoryFlags = EMythicEventCategory::Environment;
            Event.Significance = SeasonSignificance;
            Record.Submit(Event);
        }
    }

    bool bChanged = false;
    while (const auto Command = Requests.Dequeue()) {
        bChanged = true;
        switch (Command->Kind) {
        case ERequest::Target:
            State.Goal = Command->Asset;
            if (State.Next == INDEX_NONE) {
                Due = State.PausedAt >= 0 ? State.PausedAt : Now;
            }
            break;
        case ERequest::Instant:
            State.Current = Command->Asset;
            State.CurrentSeed = Random.GetUnsignedInt();
            State.Next = State.Goal = INDEX_NONE;
            ScheduleExpiry(State.PausedAt >= 0 ? State.PausedAt : Now);
            ReportFront(Record);
            Publish();
            bChanged = false;
            break;
        case ERequest::Pause:
            if (State.PausedAt < 0) {
                State.PausedAt = Now;
            }
            break;
        case ERequest::Resume:
            if (State.PausedAt >= 0) {
                const double Pause = Now - State.PausedAt;
                Due += Pause;
                State.BlendStartedAt += Pause;
                State.PausedAt = -1;
            }
            break;
        case ERequest::Wind:
            State.Wind.Position = Command->Wind;
            State.Wind.bIsSet = true;
            break;
        }
    }

    // Continue from the actual boundary so a late tick never lengthens the following front.
    // A route uses at most one start and finish per catalog entry. Longer skips resume on the next step.
    int32 Boundaries = 2 * Catalog.Num();
    while (State.PausedAt < 0 && Now >= Due && Boundaries-- > 0) {
        bChanged = true;
        if (State.Next != INDEX_NONE) {
            State.Current = State.Next;
            State.CurrentSeed = State.NextSeed;
            State.Next = INDEX_NONE;
            ReportFront(Record);
            if (State.Current == State.Goal) {
                State.Goal = INDEX_NONE;
            }
            if (State.Goal == INDEX_NONE) {
                ScheduleExpiry(Due);
            }
            Publish();
            bChanged = false;
            continue;
        }
        if (State.Goal == State.Current) {
            State.Goal = INDEX_NONE;
            ScheduleExpiry(Due);
            continue;
        }
        State.Next = State.Goal == INDEX_NONE ? Catalog.Choose(State.Current, SeasonAt(Due), Random)
                                               : Catalog.NextToward(State.Current, State.Goal);
        if (State.Next == INDEX_NONE) {
            State.Goal = INDEX_NONE;
            ScheduleExpiry(Due);
            continue;
        }
        State.BlendStartedAt = Due;
        State.NextSeed = Random.GetUnsignedInt();
        Due += BlendSeconds;
        Publish();
        bChanged = false;
    }
    if (bChanged) {
        Publish();
    }
}

void FMythicWeatherSimulation::Capture(FCheckpoint &Out) {
    check(IsInGameThread());
    Out.State = State;
    Out.Seed = Random.GetCurrentSeed();
    Out.SavedSeason = Season;
    Out.Due = Due;
    // The save barrier owns both ends of the queue. Even a rejected save must preserve every command.
    Out.Pending.Reset();
    while (auto Item = Requests.Dequeue()) {
        Out.Pending.Add(*Item);
    }
    for (const auto &Command : Out.Pending) Requests.Enqueue(Command);
}

void FMythicWeatherSimulation::Restore(const FCheckpoint &Saved) {
    check(IsInGameThread());
    Random.Initialize(Saved.Seed);
    State = Saved.State;
    Season = static_cast<ESeason>(Saved.SavedSeason);
    Due = Saved.Due;
    while (Requests.Dequeue()) {}
    for (const auto &Command : Saved.Pending) Requests.Enqueue(Command);
    // Pending fronts belong to the previous timeline.
    PendingFronts.Reset();
    while (Published.Dequeue()) {}
    Published.Enqueue(State);
}

void FMythicWeatherSimulation::FCheckpoint::Serialize(FArchive &Ar) {
    check(IsInGameThread());
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsError() || Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    auto Asset = [&](int32 &Index) {
        FSoftObjectPath Path;
        if (Ar.IsSaving()) {
            Path = FSoftObjectPath(Catalog.GetAsset(Index));
        }
        Path.SerializePath(Ar);
        if (Ar.IsLoading()) {
            Index = Path.IsNull() ? INDEX_NONE : Catalog.FindAsset(Cast<UWeatherType>(Path.ResolveObject()));
            if (!Path.IsNull() && Index == INDEX_NONE) {
                Ar.SetError();
            }
        }
    };
    Asset(State.Current);
    Asset(State.Next);
    Asset(State.Goal);
    Ar << Seed << SavedSeason << Due << State.CurrentSeed << State.NextSeed << State.BlendStartedAt << State.PausedAt;
    Ar << State.Wind.bIsSet << State.Wind.Position;
    if (Ar.IsError() || State.Current == INDEX_NONE || SavedSeason >= UMythicClockSettings::SeasonCount
        || !FMath::IsFinite(Due) || Due < 0 || !FMath::IsFinite(State.BlendStartedAt) || !FMath::IsFinite(State.PausedAt)
        || !FMythicWindTarget::IsFinite(State.Wind.Position) || State.BlendStartedAt < 0 || (State.PausedAt < 0 && State.PausedAt != -1)) {
        Ar.SetError();
        return;
    }

    if (Ar.IsLoading()) Pending.Reset();
    int32 Count = Pending.Num();
    Ar << Count;
    if (Ar.IsError() || Count < 0 || (Ar.IsLoading() && Count > Ar.TotalSize() - Ar.Tell())) {
        Ar.SetError();
        return;
    }
    for (int32 I = 0; I < Count; ++I) {
        FRequest Command = Ar.IsSaving() ? Pending[I] : FRequest{};
        Ar << Command.Kind;
        if (Command.Kind == ERequest::Instant || Command.Kind == ERequest::Target) {
            Asset(Command.Asset);
            if (Command.Asset == INDEX_NONE) {
                Ar.SetError();
                return;
            }
        } else if (Command.Kind == ERequest::Wind) {
            Ar << Command.Wind;
            if (!FMythicWindTarget::IsFinite(Command.Wind)) {
                Ar.SetError();
            }
        }
        if (Ar.IsError() || Command.Kind > ERequest::Wind) {
            Ar.SetError();
            return;
        }
        if (Ar.IsLoading()) Pending.Add(Command);
    }
}
