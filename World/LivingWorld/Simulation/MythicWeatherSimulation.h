#pragma once

#include "Containers/SpscQueue.h"
#include "Containers/TripleBuffer.h"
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
    bool Read(FMythicWeatherProjection &Out);
    void Serialize(FArchive &Ar);

private:
    enum class ERequest : uint8 { Target, Instant, Pause, Resume, Wind };
    struct FRequest {
        ERequest Kind;
        int32 Asset = INDEX_NONE;
        FLinearColor Wind = FLinearColor::Transparent;
    };

    void Publish();
    ESeason SeasonAt(double Time) const;
    void ScheduleExpiry(double Time);
    void ReportFront(UMythicCausalFabric &Record) const;

    const FMythicWeatherCatalog &Catalog;
    FMythicWeatherProjection State;
    TTripleBuffer<FMythicWeatherProjection> Published;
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
