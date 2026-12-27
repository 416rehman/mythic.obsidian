
#pragma once

#include "CoreMinimal.h"
#include "Containers/SpscQueue.h"
#include "HAL/Event.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"

class UMythicFactionDatabase;
class UMythicTerritoryGrid;
class UMythicSchemeEngine;
class FMythicPlayerResourceDeltas;
enum class EMythicFactionRelation : uint8;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnWorldSimCommitted, bool);

class MYTHIC_API FMythicWorldSimThread : public FRunnable {
#if WITH_AUTOMATION_WORKER
    friend class FLivingWorldSimEconomyTest;
    friend class FLivingWorldSimPopulationTest;
    friend class FLivingWorldSimDiplomacyTest;
    friend class FMythicFactionEvolutionEvidenceTest;
#endif
    friend struct FMythicReserveInjectionProbe;

public:
    FMythicWorldSimThread();
    virtual ~FMythicWorldSimThread() override;

    FOnWorldSimCommitted OnWorldSimCommitted;

    void Setup(
        UMythicCausalFabric *InFabric,
        UMythicFactionDatabase *InFactionDB,
        UMythicTerritoryGrid *InTerritoryGrid,
        class UMythicSettlementRegistry *InSettlementRegistry,
        double InTickIntervalSeconds,
        UMythicSchemeEngine *InSchemeEngine = nullptr,
        FMythicPlayerResourceDeltas *InPlayerResourceDeltas = nullptr,
        class FMythicWeatherSimulation *InWeather = nullptr
        );

    void StartThread(double FirstTick);
    void WakeForRecords();
    struct FSanitation {
        int32 SettlementId;
        float Food;
    };

    /** The returned count includes the batch already claimed by the worker. Only the game thread dispatches. */
    uint64 OutstandingSteps() const {
        check(IsInGameThread());
        return IssuedSteps - GetTickCount();
    }

    bool Wake(int32 Steps = 1, TArray<FSanitation> Towns = {}, const FGameplayTagContainer &Flags = FGameplayTagContainer());

    /** Only the game thread schedules work. Once drained it owns the writer state until its next dispatch. */
    void FinishDispatchedWork() const;

    /** Read after stopping or draining the worker. */
    double GetNextTickTime() const { return NextTickTime; }

    void StopThread();

    /** Only while stopped or holding the checkpoint barrier. */
    bool FlushPopulationCommands();

    bool IsRunning() const { return bRunning.load(std::memory_order_relaxed); }

    uint64 GetTickCount() const { return TickCount.load(std::memory_order_relaxed); }

    double GetTickIntervalSeconds() const { return TickIntervalSeconds; }


    virtual bool Init() override;
    virtual uint32 Run() override;
    virtual void Stop() override;
    virtual void Exit() override;


    static EMythicFactionRelation MapDiplomacyScoreToRelation(
        float Score, EMythicFactionRelation Current,
        float AllyThreshold, float FriendlyThreshold, float UnfriendlyThreshold, float HostileThreshold, float Hyst);

    static float DiplomacyShiftSignificance(EMythicFactionRelation NewRelation, const FMythicDiplomacyConfig &Rules);

    /** Growth stops at Capacity. People who are already there stay when it shrinks. */
    static double ComputeCappedSpawnPopulation(double Current, double Growth, double Capacity) {
        return FMath::Min(Current + Growth, FMath::Max(Current, Capacity));
    }

    static bool ShouldFactionSchism(float InternalDivergence, float IdeologyThreshold, bool bGeographicallyFragmented,
                                    int32 SplitPopulation, int32 MinSchismPopulation);

    /** A schism moves population off the parent before the child registers, so a full table must veto it first. */
    static bool CanSplinterRegister(int32 RegisteredCount, int32 MaxFactions);

    static float DriftTowardClamped(float Current, float Target, float Rate);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicWorldClockFixture;
    friend struct FMythicWeatherFixture;
    friend struct FMythicDeathFixture;
#endif
    // A single exchange claims an exact tick count and coalesces paused record requests.
    enum EDispatch : uint64 {
        Idle,
        Processing,
        Records = Processing << 1,
        Tick = Records << 1
    };

    enum class EStep : uint8 { Simulation, Intermediate, RecordsOnly };
    void SimTick(TOptional<double> Due = {}, EStep Step = EStep::Simulation);

    void CommitAllSnapshots();
    int32 ApplyPopulationCommands();
    void CommitPopulationChanges();
    void LoseLeader(FMythicFactionId Id, FMythicFactionData &Faction);
    void ReportLeader(const FGameplayTag &What, FMythicFactionId Id, const FMythicEntityId &Leader);
    /** True once when a reserve runs short. It can be true again after the reserve has recovered. */
    bool ReportsShortage(float Reserve, bool &bLatched) const;
    bool bTransferred = false;


    /** Takes what the game thread saw for this step: rotting bodies in towns and the world flags. */
    void ReadSample();
    void TickEconomy();
    void RecordSettlementShortages();
    void TickPopulation();
    /** The best fed faction with room that would take hungry people from another one. */
    FMythicFactionData *FindRefuge(int32 FromIndex) const;
    double CountFreeHomes(const FMythicFactionData &Faction) const {
        return FMath::Max(0., static_cast<double>(Faction.ControlledCellCount) * Demographics.PopulationPerCell - Faction.Population);
    }
    void TickDiplomacy();
    void TickTerritoryPropagation();
    void TickIdeologyMetabolism();
    void TickFactionEvolution();
    void TickSchemeEngine();
    void TickCrystallization();
    bool TickHistoryAppend();


    FRunnableThread *Thread = nullptr;
    FEventRef WakeEvent;
    std::atomic<uint64> Work{Idle};
    double NextTickTime = 0.0;

    std::atomic<bool> bRunning{false};

    double TickIntervalSeconds = 0.;
    double DayLength = 0.;
    /** Game days that one step covers. */
    double CountDays() const { return DayLength > 0. ? TickIntervalSeconds / DayLength : 0.; }

    std::atomic<uint64> TickCount{0};
    uint64 IssuedSteps = 0;

    // No queue entry is needed for the common case with no nearby corpses. Step ranges allow batches to
    // merge in Work while keeping the sample paired with exactly the ticks it covered.
    struct FSample {
        uint64 First;
        uint64 End;
        TArray<FSanitation> Towns;
        FGameplayTagContainer WorldFlags;
    };
    TSpscQueue<FSample> Samples;
    /** The world flags of this step. */
    FGameplayTagContainer WorldFlags;


    UMythicCausalFabric *Fabric = nullptr;
    FMythicWeatherSimulation *Weather = nullptr;
    UMythicFactionDatabase *FactionDB = nullptr;
    UMythicTerritoryGrid *TerritoryGrid = nullptr;
    class UMythicSettlementRegistry *SettlementRegistry = nullptr;
    UMythicSchemeEngine *SchemeEngine = nullptr;
    FMythicPlayerResourceDeltas *PlayerResourceDeltas = nullptr;
    FMythicWorldSimDemographicsConfig Demographics;
    FMythicWorldSimEvolutionConfig Evolution;
    FMythicWorldSimIdeologyConfig IdeologyConfig;
    FMythicDiplomacyConfig Diplomacy;
    float MaxReserveInjectionPerAxisPerTick = 0.0f;

    struct FTradeLatch {
        bool bFood = false;
        bool bMaterials = false;
        bool bArms = false;
    };
    TArray<FTradeLatch> TradeLatches;
    float FamineFoodThreshold = 0.f;
    FMythicEconomyTuning EconomyTuning;
    float DeficitThreshold = 0.f;
    float RearmThreshold = 0.f;

    TMap<FMythicEntityId, double> DeathTimes;
    /** Everybody who died or moved away and so gives up the shop. */
    TMap<FMythicEntityId, double> Departures;
    TArray<FGameplayTag> ArmedRoles;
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
    TArray<FIdeologyTotals> Ideology;
    TArray<float> EventScores;
    TArray<int32> AnnihilatedIndices;
    TArray<float> TradeVolume;
    int32 MaxFactions = 0;
};
