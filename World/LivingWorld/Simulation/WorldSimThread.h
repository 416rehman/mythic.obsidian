
#pragma once

#include "CoreMinimal.h"
#include "HAL/Event.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"

class UMythicFactionDatabase;
class UMythicTerritoryGrid;
class UMythicLivingWorldSettings;
class UMythicSchemeEngine;
class FMythicPlayerResourceDeltas;
enum class EMythicFactionRelation : uint8;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnWorldSimCommitted, bool);

class MYTHIC_API FMythicWorldSimThread : public FRunnable {
#if WITH_AUTOMATION_WORKER
    friend class FLivingWorldSimEconomyTest;
    friend class FMythicTradingReserveInjectionHandoffTest;
    friend class FLivingWorldSimPopulationTest;
    friend class FLivingWorldSimDiplomacyTest;
    friend class FMythicFactionEvolutionEvidenceTest;
#endif

public:
    FMythicWorldSimThread();
    virtual ~FMythicWorldSimThread() override;

    FOnWorldSimCommitted OnWorldSimCommitted;

    void Setup(
        UMythicCausalFabric *InFabric,
        UMythicFactionDatabase *InFactionDB,
        UMythicTerritoryGrid *InTerritoryGrid,
        class UMythicSettlementRegistry *InSettlementRegistry,
        const UMythicLivingWorldSettings *InSettings,
        float InTickIntervalSeconds,
        FCriticalSection *InSimulationLock,
        UMythicSchemeEngine *InSchemeEngine = nullptr,
        FMythicPlayerResourceDeltas *InPlayerResourceDeltas = nullptr,
        class FMythicWeatherSimulation *InWeather = nullptr
        );

    void StartThread(double FirstTick);
    void WakeForRecords() {
        if (!RecordsPending.exchange(true, std::memory_order_release)) {
            WakeEvent->Trigger();
        }
    }
    void Wake() {
        if (PendingTicks.fetch_add(1, std::memory_order_release) == 0) {
            WakeEvent->Trigger();
        }
    }
    /** Read after stopping or while holding the simulation lock. */
    double GetNextTickTime() const { return NextTickTime; }

    void StopThread();

    /** Only while stopped or holding the checkpoint barrier. */
    bool FlushPopulationCommands();

    bool IsRunning() const { return bRunning.load(std::memory_order_relaxed); }

    uint64 GetTickCount() const { return TickCount.load(std::memory_order_relaxed); }

    float GetTickIntervalSeconds() const { return TickIntervalSeconds; }


    virtual bool Init() override;
    virtual uint32 Run() override;
    virtual void Stop() override;
    virtual void Exit() override;


    static EMythicFactionRelation MapDiplomacyScoreToRelation(
        float Score, EMythicFactionRelation Current,
        float AllyThreshold, float FriendlyThreshold, float UnfriendlyThreshold, float HostileThreshold, float Hyst);

    static float DiplomacyShiftSignificance(EMythicFactionRelation NewRelation);

    static int32 ComputeCappedSpawnPopulation(int32 CurrentPop, int32 CellCount, int32 SpawnRatePerCell, int32 PopulationPerCell);

    static bool ShouldFactionSchism(float InternalDivergence, float IdeologyThreshold, bool bGeographicallyFragmented,
                                    int32 Population, int32 MinSchismPopulation);

    /** A schism moves population off the parent before the child registers, so a full table must veto it first. */
    static bool CanSplinterRegister(int32 RegisteredCount, int32 MaxFactions);

    static float DriftTowardClamped(float Current, float Target, float Rate);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicWorldClockFixture;
    friend struct FMythicWeatherFixture;
    friend struct FMythicDeathFixture;
#endif
    enum class EStep : uint8 { Simulation, RecordsOnly };
    void SimTick(TOptional<double> Due = {}, EStep Step = EStep::Simulation);

    void CommitAllSnapshots();
    int32 ApplyPopulationCommands();
    void CommitPopulationChanges();
    bool bTransferred = false;


    void TickEconomy();
    void TickPopulation();
    void TickDiplomacy();
    void TickTerritoryPropagation();
    void TickIdeologyMetabolism();
    void TickFactionEvolution();
    void TickSchemeEngine();
    void TickCrystallization();
    void TickHistoryAppend();


    FRunnableThread *Thread = nullptr;
    FEventRef WakeEvent;
    std::atomic<uint64> PendingTicks{0};
    std::atomic<bool> RecordsPending{false};
    double NextTickTime = 0.0;

    std::atomic<bool> bRunning{false};

    float TickIntervalSeconds = 1.0f;

    std::atomic<uint64> TickCount{0};


    UMythicCausalFabric *Fabric = nullptr;
    FMythicWeatherSimulation *Weather = nullptr;
    UMythicFactionDatabase *FactionDB = nullptr;
    UMythicTerritoryGrid *TerritoryGrid = nullptr;
    class UMythicSettlementRegistry *SettlementRegistry = nullptr;
    const UMythicLivingWorldSettings *Settings = nullptr;
    FCriticalSection *SimulationLock = nullptr;
    UMythicSchemeEngine *SchemeEngine = nullptr;
    FMythicPlayerResourceDeltas *PlayerResourceDeltas = nullptr;
    float MaxReserveInjectionPerAxisPerTick = 0.0f;

    struct FCasualties {
        int32 Population = 0;
        int32 Armed = 0;
    };
    TArray<FCasualties> Casualties;
    TMap<FMythicEntityId, double> DeathTimes;
    TArray<FGameplayTag> ArmedRoles;
    int32 KillPopulationLoss = 0;
    float KillMilitaryArmsLoss = 0.f;
    int32 MaxPopulationCommandsPerTick = 0;

    struct FIdeologyTotals {
        float Sum[MoralAxisCount] = {};
        int32 Count = 0;

        void Add(const FMythicWorldEvent &Event, float Weight) {
            for (int32 Axis = 0; Axis < MoralAxisCount; ++Axis) {
                Sum[Axis] += Event.MoralVector.AxisValues[Axis] * Weight;
            }
            ++Count;
        }
    };

    double DiplomacyWindow = 0.0;
    double IdeologyWindow = 0.0;
    TArray<FMythicWorldEvent> RecentEvents;
    TArray<FIdeologyTotals> Ideology;
    TArray<float> EventScores;
    TArray<int32> AnnihilatedIndices;
    TArray<float> TradeVolume;
    int32 MaxFactions = 0;
};
