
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


    /** Days is how much of a game day has passed since the last call. */
    void TickSchemes(float Days, const FGameplayTagContainer &WorldFlags = FGameplayTagContainer());


    /** Game thread only. The view lasts until the next scheme query adopts a newer commit. */
    const TArray<FMythicScheme> &GetActiveSchemes() const;

    TArray<FMythicScheme> GetSchemesByFaction(FMythicFactionId Faction) const;

    int32 GetActiveSchemeCount() const;


    static constexpr int32 SaveVersion = 2;
    virtual void Serialize(FArchive &Ar) override;

    struct FCheckpoint {
        uint32 Next = 0;
        int32 Seed = 0;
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

    void GenerateSchemes(float Days, const FGameplayTagContainer &WorldFlags);

    void GetEligibleSchemeTypes(const FMythicFactionData &Data, const FGameplayTagContainer &WorldFlags, FEligibleTypes &OutEligibleTypes) const;

    void ProgressScheme(FMythicScheme &Scheme, float Days);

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
    FRandomStream Random;

    int32 MaxSchemesPerFaction = 0;
    int32 MaxTotalSchemes = 0;
};
