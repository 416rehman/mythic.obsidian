
#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticBitArray.h"
#include "Containers/TripleBuffer.h"
#include "Engine/DataAsset.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "TerritoryGrid.generated.h"


USTRUCT()
struct MYTHIC_API FMythicTerritoryCell {
    GENERATED_BODY()

    FMythicFactionId DominantFaction;

    float Influence = 0.0f;

    uint8 bPlayerOwned : 1;

    uint8 OwningPlayerIndex = 0;

    FMythicTerritoryCell() : bPlayerOwned(false) {}
};


UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicTerritoryGridSettings : public UDataAsset {
    GENERATED_BODY()

public:
    /** Grid width (number of cells along X axis) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "16", ClampMax = "1024"))
    int32 GridWidth = 128;

    /** Grid height (number of cells along Y axis) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "16", ClampMax = "1024"))
    int32 GridHeight = 128;

    /** World-space size of each base grid cell in centimeters, at least 100. Derived grids must be whole multiples of this size. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "100.0"))
    float CellWorldSize = 1000.0f;

    /** World-space origin offset (bottom-left corner of grid in world coordinates) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FVector2D WorldOrigin = FVector2D::ZeroVector;

    /** Influence bleed rate per sim tick (how fast influence spreads to neighbor cells) */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float InfluenceBleedRate = 0.05f;

    /** Minimum influence threshold for a faction to maintain control */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinControlThreshold = 0.1f;


    /** Seed for the procedural biome value-noise. Same seed => same biome map across runs/saves. */
    UPROPERTY(EditDefaultsOnly)
    uint32 BiomeWorldSeed = 1337;

    /** Spatial frequency of the biome noise lattice (cells^-1). Lower = larger, smoother biome regions. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "0.001", ClampMax = "1.0"))
    float BiomeNoiseFrequency = 0.08f;

    /** Designer-tunable elevation/moisture bands that map the two noise channels to a biome. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FMythicBiomeThresholds BiomeThresholds;

    /**
     * How far from the nearest capital each danger tier begins, and how much a hostile hold adds. The bands must be above 0
     * and ascend, or validation fails and the grid logs an error. Every reader of a cell's danger tier sees the change: encounters, NPC strength and
     * affixes, the compass, region feedback, camping and emergent quests.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    FMythicDangerTierParams DangerTiers;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};


struct FMythicDangerCapital {
    int32 SettlementId = INDEX_NONE;
    FMythicCellCoord Center;
    FMythicFactionId Faction;
    int32 CellCount = 0;

    bool operator==(const FMythicDangerCapital &) const = default;
};


struct FMythicDangerAnchor {
    float Distance = 0.0f;
    FMythicFactionId Faction;
    bool bCapital = false;
};


/** One committed state of the grid, as the game thread reads it. */
struct FMythicTerritorySnapshot {
    static constexpr int32 FactionSlots = FMythicFactionId::InvalidIndex + 1;
    using FFactionMask = TStaticBitArray<FactionSlots>;

    TArray<FMythicTerritoryCell> Cells;

    /** One presence mask per dirty word. Faction queries still visit cells in row order. */
    TArray<FFactionMask> Factions;

    TSharedPtr<const TArray<FMythicDangerAnchor>, ESPMode::ThreadSafe> DangerAnchors;

    /** The reader can hold either of the other two slots while a new snapshot is being written. */
    TBitArray<> SincePrevious;
    TBitArray<> SinceOlder;

    uint64 Commit = 0;
};


/**
 * Faction control over the world, one cell per CellWorldSize square. The simulation side (the setters, propagation,
 * region moves and the Simulated reads) belongs to whoever holds the living world's simulation lock, normally the
 * world sim thread. CommitWrites hands its state to the game thread through a lock-free triple buffer, and every
 * other read runs on the game thread against the newest snapshot it has adopted.
 */
UCLASS()
class MYTHIC_API UMythicTerritoryGrid : public UObject {
    GENERATED_BODY()

public:
    void Initialize(const UMythicTerritoryGridSettings *Settings);


    void SetCellInfluence(const FMythicCellCoord &Coord, FMythicFactionId Faction, float Influence);
    /** Strengthens a faction's hold on the land around a cell, or weakens it when below zero. Land that nobody holds any more is wild. */
    void PushInfluence(const FMythicCellCoord &Middle, int32 Reach, FMythicFactionId Faction, float Influence);

    void SetCellPlayerOwned(const FMythicCellCoord &Coord, bool bOwned, uint8 PlayerIndex = 0);

    void PropagateInfluence();

    void CommitWrites();

    void GetWriteCellCounts(TArray<int32> &OutCountsByFactionIndex) const;
    TConstArrayView<int32> GetWriteCellCountsView() const { return MakeArrayView(CellCounts, UE_ARRAY_COUNT(CellCounts)); }


    FMythicTerritoryCell GetCell(const FMythicCellCoord &Coord) const;

    FMythicFactionId GetDominantFaction(const FMythicCellCoord &Coord) const;

    /** What a sim tick has written, committed or not. Only for code inside the simulation. */
    FMythicFactionId GetSimulatedDominantFaction(const FMythicCellCoord &Coord) const;

    FMythicCellCoord WorldToCell(const FVector &WorldPosition) const;

    FVector CellToWorld(const FMythicCellCoord &Coord) const;

    bool IsValidCoord(const FMythicCellCoord &Coord) const;


    /**
     * Biome of a cell. PURE function of (X, Y, cached BiomeWorldSeed/Frequency/Thresholds) — takes NO lock, allocates
     * nothing, never reads sim-mutated state, so it is safe to call from any game-thread hot loop. Returns Plains for
     * out-of-bounds coords (well-defined fallback).
     */
    UFUNCTION(BlueprintCallable, Category = "Living World|Biome")
    EMythicBiome GetBiomeAtCell(const FMythicCellCoord &Coord) const;

    EMythicBiome GetBiomeAtWorld(const FVector &WorldPos) const;


    /**
     * Danger tier of a cell from the last committed snapshot. Straight-line distance to the nearest capital's centre
     * sets the base tier and a hostile hold on or beside the cell raises it. Capital and player-owned cells are Safe,
     * and so is anything off-grid.
     */
    UFUNCTION(BlueprintCallable, Category = "Living World|Danger")
    EMythicDangerTier GetCellDangerTier(const FMythicCellCoord &Cell) const;

    /** The contested-border rule: an edge neighbour is held by a faction hostile to this cell's holder. */
    bool IsContestedBorder(const FMythicCellCoord &Cell) const;

    int32 GetWidth() const { return Width; }
    int32 GetHeight() const { return Height; }
    float GetCellSize() const { return CellWorldSize; }
    uint32 GetBiomeWorldSeed() const { return BiomeWorldSeed; }

    void GetFactionCells(FMythicFactionId Faction, int32 MaxResults, TArray<FMythicCellCoord> &OutCells) const;

    /** The simulation's own faction cells as of its last commit. Only for code inside the simulation. */
    void GetSimulatedFactionCells(FMythicFactionId Faction, int32 MaxResults, TArray<FMythicCellCoord> &OutCells) const;

    /** Finds Faction's largest region cut off from its main landmass with no player-owned cell and none of Towns. Out is empty when the committed cells are stale. */
    void FindDetachedRegion(FMythicFactionId Faction, int32 OwnedCount, int32 MinimumSize, TConstArrayView<FMythicCellCoord> Towns, TArray<FMythicCellCoord>& Out) const;
    int32 TransferRegion(FMythicFactionId Parent, FMythicFactionId Child, TConstArrayView<FMythicCellCoord> Region);

    /** Drain replication changes in row order. Nested queries see the same commit for the whole visit. */
    template <typename Visitor>
    void VisitChangedCells(Visitor &&Visit) const {
        const auto &Snapshot = AdoptPublished();
        const auto *Changes = PendingChanges;
        if (!Changes) {
            return;
        }
        PendingChanges = nullptr;
        TGuardValue<bool> Visiting(bVisitingPublished, true);
        for (TConstSetBitIterator<> It(*Changes); It; ++It) {
            const int32 Index = It.GetIndex();
            Visit(FMythicCellCoord(Index % Width, Index / Width), Snapshot.Cells[Index]);
        }
    }


    static constexpr int32 SaveVersion = 2;
    virtual void Serialize(FArchive &Ar) override;

    struct FCheckpoint {
        int32 Width = 0;
        int32 Height = 0;
        float CellSize = 0.f;
        FVector2D Origin = FVector2D::ZeroVector;
        float Bleed = 0.f;
        float Threshold = 0.f;
        TArray<FMythicTerritoryCell> Cells;
    };
    bool CaptureCheckpoint(FCheckpoint &Pending);
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    int32 Width = 0;
    int32 Height = 0;
    float CellWorldSize = 0.0f;
    FVector2D WorldOrigin = FVector2D::ZeroVector;
    float InfluenceBleedRate = 0.05f;
    float MinControlThreshold = 0.1f;

    uint32 BiomeWorldSeed = 0;
    float BiomeNoiseFrequency = 0.08f;
    FMythicBiomeThresholds BiomeThresholds;

    FMythicDangerTierParams DangerTiers;

    TArray<EMythicBiome> Biomes;
    TArray<int32> SettlementIds;
    TArray<FMythicDangerCapital> Capitals;
    TArray<FMythicDangerCapital> CandidateCapitals;
    TSharedPtr<const TArray<FMythicDangerAnchor>, ESPMode::ThreadSafe> DangerAnchors;

    bool RefreshDangerAnchors();
    void RebuildGrid();
    void SetControl(int32 Index, FMythicFactionId Faction, float Influence);
    void CopyFactionCells(const FMythicTerritorySnapshot &Snapshot, FMythicFactionId Faction, int32 MaxResults,
                          TArray<FMythicCellCoord> &OutCells) const;

    struct FNeighbourhood {
        FMythicTerritoryCell Cell;
        FMythicTerritoryCell Neighbours[4];
    };

    /** Off-grid neighbours read as unheld. */
    FNeighbourhood ReadNeighbourhood(const FMythicTerritorySnapshot &Snapshot, const FMythicCellCoord &Cell) const;

    /** Takes the newest commit if one is waiting and returns the snapshot the game thread reads. */
    const FMythicTerritorySnapshot &AdoptPublished() const;

    static EMythicBiome ComputeBiome(float Elevation, float Moisture, const FMythicBiomeThresholds &T);

    static uint32 BiomeHash2D(int32 X, int32 Y, uint32 Seed);

    static float BiomeValueNoise(int32 X, int32 Y, uint32 Seed, float Frequency);

    struct FCellUpdate {
        FMythicFactionId Faction;
        float Influence;
    };

    TArray<FCellUpdate> Updates;
    TArray<FMythicTerritoryCell> WriteBuffer;
    int32 CellCounts[FMythicTerritorySnapshot::FactionSlots] = {};
    TBitArray<> DirtyCells;
    TArray<uint64> ChangedAt;

    /** The producer's last commit remains read-only until the next swap, even if the consumer adopts it. */
    const FMythicTerritorySnapshot *LastPublished = nullptr;

    uint64 CommitCount = 0;

    mutable TTripleBuffer<FMythicTerritorySnapshot> Published;

    /** A single adoption borrows its mask directly. Only multiple adoptions between visits need a merge. */
    mutable const TBitArray<> *PendingChanges = nullptr;
    mutable TBitArray<> MergedChanges;
    mutable bool bVisitingPublished = false;

    int32 CoordToIndex(const FMythicCellCoord &Coord) const {
        return static_cast<int32>(Coord.Y) * Width + static_cast<int32>(Coord.X);
    }
};
