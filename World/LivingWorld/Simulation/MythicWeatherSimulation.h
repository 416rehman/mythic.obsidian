#pragma once

#include "Containers/SpscQueue.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"

class UMythicCausalFabric;
struct FMythicWeatherCatalog;

class FMythicWeatherSimulation {
public:
    FMythicWeatherSimulation(const FMythicWeatherCatalog &InCatalog, int32 Seed, double Now);
    void Request(int32 Asset, bool bInstant);
    void SetPaused(bool bPaused);
    void SetWind(const FLinearColor &Position);
    void Tick(UMythicCausalFabric &Record);
    void Commit();
    bool Read(FMythicWeatherProjection &Out);

private:
    enum class ERequest : uint8 { Target, Instant, Pause, Resume, Wind };
    struct FRequest {
        ERequest Kind;
        int32 Asset = INDEX_NONE;
        FLinearColor Wind = FLinearColor::Transparent;
    };

public:
    struct FCheckpoint {
        static constexpr int32 SaveVersion = 1;

        explicit FCheckpoint(const FMythicWeatherCatalog &InCatalog) : Catalog(InCatalog) {}
        void Serialize(FArchive &Ar);

    private:
        friend class FMythicWeatherSimulation;
        const FMythicWeatherCatalog &Catalog;
        FMythicWeatherProjection State;
        TArray<FRequest> Pending;
        double Due = 0.0;
        int32 Seed = 0;
        uint8 SavedSeason = 0;
    };

    void Capture(FCheckpoint &Out);
    void Restore(const FCheckpoint &Saved);

private:
    void Publish();
    ESeason SeasonAt(double Time) const;
    void ScheduleExpiry(double Time);
    void ReportFront(UMythicCausalFabric &Record) const;

    const FMythicWeatherCatalog &Catalog;
    FMythicWeatherProjection State;
    // Consumers on the authority must see every front, even when a single frame advances several steps.
    TArray<FMythicWeatherProjection> PendingFronts;
    TSpscQueue<FMythicWeatherProjection> Published;
    TSpscQueue<FRequest> Requests;
    FRandomStream Random;
    double SeasonSeconds;
    double StartSeconds;
    double SecondsPerMinute;
    double BlendSeconds;
    double Due = 0.0;
    ESeason Season;
    float SeasonSignificance;
};
