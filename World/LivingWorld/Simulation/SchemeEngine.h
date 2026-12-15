
#pragma once

#include "CoreMinimal.h"
#include "Containers/TripleBuffer.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/Simulation/SchemeTypes.h"
#include "SchemeEngine.generated.h"

class UMythicFactionDatabase;
class UMythicCausalFabric;
class UMythicTerritoryGrid;
struct FMythicFactionData;

UCLASS()
class MYTHIC_API UMythicSchemeEngine : public UObject {
    GENERATED_BODY()

public:
    void Initialize(
        UMythicFactionDatabase *InFactionDB,
        UMythicCausalFabric *InFabric,
        UMythicTerritoryGrid *InTerritoryGrid,
        const FMythicWorldSimSchemeConfig &InSchemes);


    void TickSchemes(float SimDeltaTime, uint32 SimTickIndex);


    /** Game thread only. The view lasts until the next scheme query adopts a newer commit. */
    const TArray<FMythicScheme> &GetActiveSchemes() const;

    TArray<FMythicScheme> GetSchemesByFaction(FMythicFactionId Faction) const;

    int32 GetActiveSchemeCount() const;


    static constexpr int32 SaveVersion = 1;
    virtual void Serialize(FArchive &Ar) override;

    struct FCheckpoint {
        uint32 Next = 0;
        int32 Limit = 0;
        TArray<FMythicScheme> Schemes;
    };
    bool CaptureCheckpoint(FCheckpoint &Pending);
    void ReadCheckpoint(FArchive &Ar, FCheckpoint &Pending) const {
        Pending.Limit = MaxTotalSchemes;
        SerializeCheckpoint(Ar, Pending);
    }
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicClockSimEventReachesBeliefTest;
#endif

    using FEligibleTypes = TArray<EMythicSchemeType, TInlineAllocator<SchemeTypeCount>>;

    void PublishSchemes();

    void GenerateSchemes();

    static void GetEligibleSchemeTypes(const FMythicFactionData &Data, FEligibleTypes &OutEligibleTypes);

    float CalculateProgressRate(const FMythicScheme &Scheme, int32 FactionIndex) const;

    float CalculateDetectionRisk(const FMythicScheme &Scheme, int32 TargetFactionIndex) const;


    void ProgressScheme(FMythicScheme &Scheme, float SimDeltaTime);

    void ExecuteScheme(FMythicScheme &Scheme);

    void ApplySchemeEffects(const FMythicScheme &Scheme);

    void OnSchemeDiscovered(FMythicScheme &Scheme);


    UPROPERTY()
    TObjectPtr<UMythicFactionDatabase> FactionDB;

    UPROPERTY()
    TObjectPtr<UMythicCausalFabric> Fabric;

    UPROPERTY()
    TObjectPtr<UMythicTerritoryGrid> TerritoryGrid;

    FMythicWorldSimSchemeConfig Schemes;


    TArray<FMythicScheme> ActiveSchemes;

    mutable TTripleBuffer<TArray<FMythicScheme>> Published;
    TArray<int32> OriginCounts;
    TArray<FMythicCellCoord> TargetCells;

    uint32 NextSchemeId = 1;

    int32 GenerationTickInterval = 0;
    int32 MaxSchemesPerFaction = 0;
    int32 MaxTotalSchemes = 0;
    float SchemeBaseProbability = 0.0f;
};
