#pragma once

#include "CoreMinimal.h"
#include "Settings/MythicPopulationSettings.h"

class FMythicMassViewers;

/** Authorities share a single ceiling across all players, including when every group is in a different cell. */
struct FMythicAdmissionLimits {
    int32 Modular = 0;
    int32 ModularCeiling = 0;
    int32 Species = 0;
    int32 Minds = 0;
    int32 Pending = 0;
    int32 Promotions = 0;
    int32 Rescores = 0;
    int32 BodyWork = 0;
    int32 Microseconds = 0;
    double IntervalSeconds = 0;

    static FMythicAdmissionLimits Resolve(ENetMode Mode, const FMythicMassViewers& Viewers);
};

struct FMythicAdmissionRank {
    double DistanceSquared = TNumericLimits<double>::Max();
    int32 Viewer = INDEX_NONE;
    bool bEngaged = false;

    bool operator<(const FMythicAdmissionRank &Other) const {
        return bEngaged != Other.bEngaged ? bEngaged : DistanceSquared < Other.DistanceSquared;
    }
};

class FMythicPopulationAdmission {
public:
    static void ShareHusks(ENetMode Mode, TArrayView<int32> Demand) {
        const auto &Pool = UMythicPopulationSettings::Get().EmbodimentPool;
        int32 Remaining = Pool.HuskLimit(Mode);
        int32 Players = Demand.Num();
        for (auto &Count : Demand) Count = FMath::Min(Count, Pool.HusksPerPlayer);

        // Small fights leave their unused places to the remaining players.
        int32 Covered = -1;
        while (Players) {
            const int32 Share = Remaining / Players;
            const int32 Before = Players;
            for (const int32 Count : Demand) {
                if (Count > Covered && Count <= Share) {
                    Remaining -= Count;
                    --Players;
                }
            }
            Covered = Share;
            if (Before == Players) break;
        }
        for (auto &Count : Demand) {
            if (Count <= Covered) continue;
            Count = Remaining / Players;
            --Players;
            Remaining -= Count;
        }
    }

    void Begin(const FMythicAdmissionLimits &Caps, int32 Rows) {
        const auto &Policy = UMythicPopulationSettings::Get();
        PerViewer.Modular = Policy.ModularBodiesPerPlayer;
        PerViewer.Species = Policy.SpeciesBodiesPerPlayer;
        PerViewer.Pending = Policy.PendingPerPlayer;
        PerViewer.Work = Policy.MaxBodyWorkPerTick;
        Loads.Reset();
        Loads.AddDefaulted(Rows);
        Other = {};
        Remaining = Caps.BodyWork;
        Total.Modular = Caps.Modular;
        Total.Species = Caps.Species;
        Allowance = uint64(FTimespan::FromMicroseconds(Caps.Microseconds).GetTotalSeconds() / FPlatformTime::GetSecondsPerCycle64());
    }

    void StartWork() { Start = FPlatformTime::Cycles64(); }
    void Occupy(int32 Viewer, bool bSpecies) { ++For(Viewer).Active(bSpecies); }
    void Release(int32 Viewer, bool bSpecies) { --For(Viewer).Active(bSpecies); }
    void AddPending(int32 Viewer) { ++For(Viewer).Pending; }
    void RemovePending(int32 Viewer) { --For(Viewer).Pending; }
    bool PendingFull(int32 Viewer) { return For(Viewer).Pending >= PerViewer.Pending; }
    bool Full(int32 Viewer, bool bSpecies, int32 Active) {
        return Active >= Total.Active(bSpecies) || LocalFull(Viewer, bSpecies);
    }
    bool LocalFull(int32 Viewer, bool bSpecies) {
        return For(Viewer).Active(bSpecies) >= PerViewer.Active(bSpecies);
    }
    bool CanWork(int32 Viewer) {
        return Remaining > 0 && For(Viewer).Work < PerViewer.Work && !OutOfTime();
    }
    void Spend(int32 Viewer) {
        --Remaining;
        ++For(Viewer).Work;
    }
    bool OutOfTime() const { return FPlatformTime::Cycles64() - Start >= Allowance; }
    int64 ElapsedMicroseconds() const {
        return FTimespan::FromSeconds(FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - Start)).GetTicks()
            / ETimespan::TicksPerMicrosecond;
    }

private:
    struct FLoad {
        int32 Modular = 0;
        int32 Species = 0;
        int32 Pending = 0;
        int32 Work = 0;
        int32 &Active(bool bSpecies) { return bSpecies ? Species : Modular; }
    };
    FLoad &For(int32 Viewer) { return Loads.IsValidIndex(Viewer) ? Loads[Viewer] : Other; }

    TArray<FLoad> Loads;
    FLoad Total;
    FLoad Other;
    FLoad PerViewer;
    int32 Remaining = 0;
    uint64 Start = 0;
    uint64 Allowance = 0;
};
