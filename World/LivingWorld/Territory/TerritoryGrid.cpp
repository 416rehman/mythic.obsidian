
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"

namespace {
/** Asked of the faction database on each query, so the grid never keeps its own copy of who is at war. Only Hostile counts. */
auto HostilityOf(const UMythicTerritoryGrid &Grid) {
    const UMythicLivingWorldSubsystem *LivingWorld = Grid.GetTypedOuter<UMythicLivingWorldSubsystem>();
    const UMythicFactionDatabase *Factions = LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
    return [Factions](FMythicFactionId A, FMythicFactionId B) {
        return Factions && Factions->GetRelationship(A, B) == EMythicFactionRelation::Hostile;
    };
}

void CopyFactionCells(const TArray<TArray<FMythicCellCoord>> &FactionCells, FMythicFactionId Faction, int32 MaxResults,
                      TArray<FMythicCellCoord> &OutCells) {
    OutCells.Reset();
    if (!Faction.IsValid() || !FactionCells.IsValidIndex(Faction.Index)) {
        return;
    }
    const TArray<FMythicCellCoord> &Cells = FactionCells[Faction.Index];
    const int32 Count = FMath::Min(MaxResults, Cells.Num());
    if (Count > 0) {
        OutCells.Append(Cells.GetData(), Count);
    }
}
}

#if WITH_EDITOR
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "MythicTerritoryGridSettings"

EDataValidationResult UMythicTerritoryGridSettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);
    if (!DangerTiers.AreBandsAscending()) {
        Context.AddError(LOCTEXT("DangerTiersNotAscending",
            "Danger tier distances must be above zero and rise from Low to Moderate to High to Extreme."));
        Result = EDataValidationResult::Invalid;
    }
    return Result;
}

#undef LOCTEXT_NAMESPACE
#endif

void UMythicTerritoryGrid::Initialize(const UMythicTerritoryGridSettings *Settings) {
    check(Settings);

    Width = Settings->GridWidth;
    Height = Settings->GridHeight;
    CellWorldSize = Settings->CellWorldSize;
    WorldOrigin = Settings->WorldOrigin;
    InfluenceBleedRate = Settings->InfluenceBleedRate;
    MinControlThreshold = Settings->MinControlThreshold;

    BiomeWorldSeed = Settings->BiomeWorldSeed;
    BiomeNoiseFrequency = Settings->BiomeNoiseFrequency;
    BiomeThresholds = Settings->BiomeThresholds;

    DangerTiers = Settings->DangerTiers;
    if (!DangerTiers.AreBandsAscending()) {
        UE_LOG(LogMythTerritory, Error, TEXT("%s: danger tier distances must be above zero and rise from Low to Extreme."),
               *Settings->GetPathName());
    }
    DangerAnchors = FMythicDangerAnchors();

    const int32 TotalCells = Width * Height;
    WriteBuffer.SetNum(TotalCells);
    DirtyCells.Init(false, TotalCells);
    UnadoptedChanges.Init(false, TotalCells);
    PendingChangedCells.Init(false, TotalCells);

    WriteFactionCells.SetNum(256);

    UE_LOG(LogMythTerritory, Log, TEXT("Territory Grid initialized: %dx%d (%d cells), cell size %.0fcm"),
           Width, Height, TotalCells, CellWorldSize);

    // Readers index the snapshot with this grid's size, so the empty grid is published before anyone reads.
    CommitWrites();
}

void UMythicTerritoryGrid::SetCellInfluence(const FMythicCellCoord &Coord, FMythicFactionId Faction, float Influence) {
    if (!IsValidCoord(Coord)) {
        return;
    }

    const int32 Index = CoordToIndex(Coord);
    FMythicTerritoryCell &Cell = WriteBuffer[Index];
    Cell.DominantFaction = Faction;
    Cell.Influence = FMath::Clamp(Influence, 0.0f, 1.0f);
    DirtyCells[Index] = true;
}

void UMythicTerritoryGrid::SetCellPlayerOwned(const FMythicCellCoord &Coord, bool bOwned, uint8 PlayerIndex) {
    if (!IsValidCoord(Coord)) {
        return;
    }

    const int32 Index = CoordToIndex(Coord);
    FMythicTerritoryCell &Cell = WriteBuffer[Index];
    Cell.bPlayerOwned = bOwned;
    Cell.OwningPlayerIndex = PlayerIndex;
    DirtyCells[Index] = true;
}

void UMythicTerritoryGrid::PropagateInfluence() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryGrid_PropagateInfluence);


    struct FCellUpdate {
        FMythicFactionId Faction;
        float Influence;
    };

    const int32 TotalCells = Width * Height;
    TArray<FCellUpdate> Updates;
    Updates.SetNumUninitialized(TotalCells);

    for (int32 Y = 0; Y < Height; ++Y) {
        for (int32 X = 0; X < Width; ++X) {
            const int32 Index = Y * Width + X;
            const FMythicTerritoryCell &Cell = WriteBuffer[Index];

            struct FFactionBleed {
                FMythicFactionId Faction;
                float TotalInfluence;
            };
            FFactionBleed FactionBleeds[4];
            int32 BleedCount = 0;

            const int32 Neighbors[4][2] = {{X - 1, Y}, {X + 1, Y}, {X, Y - 1}, {X, Y + 1}};

            for (const auto &N : Neighbors) {
                if (N[0] < 0 || N[0] >= Width || N[1] < 0 || N[1] >= Height) {
                    continue;
                }

                const int32 NIdx = N[1] * Width + N[0];
                const FMythicTerritoryCell &Neighbor = WriteBuffer[NIdx];

                if (!Neighbor.DominantFaction.IsValid() || Neighbor.Influence <= 0.0f) {
                    continue;
                }

                bool bFound = false;
                for (int32 b = 0; b < BleedCount; ++b) {
                    if (FactionBleeds[b].Faction == Neighbor.DominantFaction) {
                        FactionBleeds[b].TotalInfluence += Neighbor.Influence * InfluenceBleedRate;
                        bFound = true;
                        break;
                    }
                }
                if (!bFound && BleedCount < 4) {
                    FactionBleeds[BleedCount].Faction = Neighbor.DominantFaction;
                    FactionBleeds[BleedCount].TotalInfluence = Neighbor.Influence * InfluenceBleedRate;
                    ++BleedCount;
                }
            }


            if (!Cell.DominantFaction.IsValid()) {
                float BestInfluence = 0.0f;
                FMythicFactionId BestFaction;
                for (int32 b = 0; b < BleedCount; ++b) {
                    if (FactionBleeds[b].TotalInfluence > BestInfluence) {
                        BestInfluence = FactionBleeds[b].TotalInfluence;
                        BestFaction = FactionBleeds[b].Faction;
                    }
                }

                Updates[Index].Faction = BestFaction;
                Updates[Index].Influence = BestInfluence;
            }
            else {
                float Reinforcement = 0.0f;
                float Erosion = 0.0f;

                for (int32 b = 0; b < BleedCount; ++b) {
                    if (FactionBleeds[b].Faction == Cell.DominantFaction) {
                        Reinforcement += FactionBleeds[b].TotalInfluence;
                    }
                    else {
                        Erosion += FactionBleeds[b].TotalInfluence;
                    }
                }

                float NewInfluence = Cell.Influence + Reinforcement - Erosion;
                Updates[Index].Influence = NewInfluence;
                Updates[Index].Faction = Cell.DominantFaction;

                if (NewInfluence <= 0.0f) {
                    float BestAttacker = 0.0f;
                    FMythicFactionId BestFaction;
                    for (int32 b = 0; b < BleedCount; ++b) {
                        if (FactionBleeds[b].Faction != Cell.DominantFaction) {
                            if (FactionBleeds[b].TotalInfluence > BestAttacker) {
                                BestAttacker = FactionBleeds[b].TotalInfluence;
                                BestFaction = FactionBleeds[b].Faction;
                            }
                        }
                    }
                    Updates[Index].Faction = BestFaction;
                    Updates[Index].Influence = BestAttacker;
                }
            }
        }
    }

    for (int32 i = 0; i < TotalCells; ++i) {
        const float ClampedInfluence = FMath::Clamp(Updates[i].Influence, 0.0f, 1.0f);
        const bool bAboveThreshold = ClampedInfluence >= MinControlThreshold && Updates[i].Faction.IsValid();

        const FMythicFactionId NewFaction = bAboveThreshold ? Updates[i].Faction : FMythicFactionId();
        const float NewInfluence = bAboveThreshold ? ClampedInfluence : 0.0f;

        if (WriteBuffer[i].DominantFaction != NewFaction || WriteBuffer[i].Influence != NewInfluence) {
            WriteBuffer[i].DominantFaction = NewFaction;
            WriteBuffer[i].Influence = NewInfluence;
            DirtyCells[i] = true;
        }
    }
}

void UMythicTerritoryGrid::GetWriteCellCounts(TArray<int32> &OutCountsByFactionIndex) const {
    OutCountsByFactionIndex.Reset();
    OutCountsByFactionIndex.AddZeroed(256);

    const int32 TotalCells = Width * Height;
    for (int32 i = 0; i < TotalCells; ++i) {
        const FMythicFactionId Faction = WriteBuffer[i].DominantFaction;
        if (Faction.IsValid()) {
            ++OutCountsByFactionIndex[Faction.Index];
        }
    }
}

void UMythicTerritoryGrid::CommitWrites() {
    for (int32 i = 0; i < 256; ++i) {
        WriteFactionCells[i].Reset();
    }

    const int32 TotalCells = Width * Height;
    for (int32 i = 0; i < TotalCells; ++i) {
        const FMythicFactionId Faction = WriteBuffer[i].DominantFaction;
        if (Faction.IsValid()) {
            WriteFactionCells[Faction.Index].Add(FMythicCellCoord(i % Width, i / Width));
        }
    }

    RefreshDangerAnchors();

    // Until the game thread adopts the newest commit, every change since its last adoption rides along.
    if (AdoptedCommit.load(std::memory_order_acquire) == CommitCount) {
        UnadoptedChanges = DirtyCells;
    } else {
        UnadoptedChanges.CombineWithBitwiseOR(DirtyCells, EBitwiseOperatorFlags::MaxSize);
    }
    DirtyCells.Init(false, WriteBuffer.Num());

    FMythicTerritorySnapshot &Snapshot = Published.GetWriteBuffer();
    Snapshot.Cells.Reset();
    Snapshot.Cells.Append(WriteBuffer);
    Snapshot.FactionCells.SetNum(WriteFactionCells.Num());
    for (int32 i = 0; i < WriteFactionCells.Num(); ++i) {
        Snapshot.FactionCells[i].Reset();
        Snapshot.FactionCells[i].Append(WriteFactionCells[i]);
    }
    Snapshot.DangerAnchors = DangerAnchors;
    Snapshot.ChangedCells = UnadoptedChanges;
    Snapshot.Commit = ++CommitCount;
    Published.SwapWriteBuffers();
}

const FMythicTerritorySnapshot &UMythicTerritoryGrid::AdoptPublished() const {
    check(IsInGameThread());
    if (Published.IsDirty()) {
        Published.SwapReadBuffers();
        const FMythicTerritorySnapshot &Snapshot = Published.Read();
        PendingChangedCells.CombineWithBitwiseOR(Snapshot.ChangedCells, EBitwiseOperatorFlags::MaxSize);
        AdoptedCommit.store(Snapshot.Commit, std::memory_order_release);
    }
    return Published.Read();
}

void UMythicTerritoryGrid::RefreshDangerAnchors() {
    const UMythicLivingWorldSubsystem *LivingWorld = GetTypedOuter<UMythicLivingWorldSubsystem>();
    const UMythicSettlementRegistry *Settlements = LivingWorld ? LivingWorld->GetSettlementRegistry() : nullptr;

    TArray<FMythicDangerCapital> Capitals;
    if (Settlements) {
        TArray<int32> Ids;
        Settlements->GetAllSettlementIds(Ids);
        Ids.Sort();
        for (const int32 Id : Ids) {
            const FMythicSettlementData *Data = Settlements->GetSettlementData(Id);
            if (Data && Data->bIsCapital && !Data->RasterizedCells.IsEmpty()) {
                Capitals.Add(FMythicDangerCapital{Id, Data->CenterCell, Data->GoverningFaction, Data->RasterizedCells.Num()});
            }
        }
    }

    if (Capitals == DangerAnchors.Capitals && DangerAnchors.CapitalCells.Num() == Width * Height) {
        return;
    }

    TBitArray<> CapitalCells;
    CapitalCells.Init(false, Width * Height);
    for (const FMythicDangerCapital &Capital : Capitals) {
        for (const FMythicCellCoord &Cell : Settlements->GetSettlementData(Capital.SettlementId)->RasterizedCells) {
            if (IsValidCoord(Cell)) {
                CapitalCells[CoordToIndex(Cell)] = true;
            }
        }
    }
    UE_LOG(LogMythTerritory, Log, TEXT("Danger map anchored on %d capital(s)."), Capitals.Num());

    DangerAnchors.Capitals = MoveTemp(Capitals);
    DangerAnchors.CapitalCells = MoveTemp(CapitalCells);
}

FMythicTerritoryCell UMythicTerritoryGrid::GetCell(const FMythicCellCoord &Coord) const {
    const TArray<FMythicTerritoryCell> &Cells = AdoptPublished().Cells;
    const int32 Index = IsValidCoord(Coord) ? CoordToIndex(Coord) : INDEX_NONE;
    return Cells.IsValidIndex(Index) ? Cells[Index] : FMythicTerritoryCell();
}

FMythicFactionId UMythicTerritoryGrid::GetDominantFaction(const FMythicCellCoord &Coord) const {
    return GetCell(Coord).DominantFaction;
}

FMythicFactionId UMythicTerritoryGrid::GetSimulatedDominantFaction(const FMythicCellCoord &Coord) const {
    return IsValidCoord(Coord) ? WriteBuffer[CoordToIndex(Coord)].DominantFaction : FMythicFactionId();
}

FMythicCellCoord UMythicTerritoryGrid::WorldToCell(const FVector &WorldPosition) const {
    const float LocalX = static_cast<float>(WorldPosition.X) - static_cast<float>(WorldOrigin.X);
    const float LocalY = static_cast<float>(WorldPosition.Y) - static_cast<float>(WorldOrigin.Y);

    const int32 CellX = FMath::Clamp(FMath::FloorToInt(LocalX / CellWorldSize), 0, Width - 1);
    const int32 CellY = FMath::Clamp(FMath::FloorToInt(LocalY / CellWorldSize), 0, Height - 1);

    return FMythicCellCoord(CellX, CellY);
}

FVector UMythicTerritoryGrid::CellToWorld(const FMythicCellCoord &Coord) const {
    const float WorldX = static_cast<float>(WorldOrigin.X) + (static_cast<float>(Coord.X) + 0.5f) * CellWorldSize;
    const float WorldY = static_cast<float>(WorldOrigin.Y) + (static_cast<float>(Coord.Y) + 0.5f) * CellWorldSize;

    return FVector(WorldX, WorldY, 0.0f);
}

bool UMythicTerritoryGrid::IsValidCoord(const FMythicCellCoord &Coord) const {
    return Coord.X >= 0 && Coord.X < Width && Coord.Y >= 0 && Coord.Y < Height;
}


uint32 UMythicTerritoryGrid::BiomeHash2D(int32 X, int32 Y, uint32 Seed) {
    uint32 H = Seed;
    H = HashCombine(H, ::GetTypeHash(X));
    H = HashCombine(H, ::GetTypeHash(Y));
    H = (H ^ 61u) ^ (H >> 16u);
    H *= 9u;
    H = H ^ (H >> 4u);
    H *= 0x27d4eb2du;
    H = H ^ (H >> 15u);
    return H;
}

float UMythicTerritoryGrid::BiomeValueNoise(int32 X, int32 Y, uint32 Seed, float Frequency) {
    const float SampleX = static_cast<float>(X) * Frequency;
    const float SampleY = static_cast<float>(Y) * Frequency;

    const int32 X0 = FMath::FloorToInt(SampleX);
    const int32 Y0 = FMath::FloorToInt(SampleY);
    const int32 X1 = X0 + 1;
    const int32 Y1 = Y0 + 1;

    const float Fx = SampleX - static_cast<float>(X0);
    const float Fy = SampleY - static_cast<float>(Y0);

    const float Wx = Fx * Fx * (3.0f - 2.0f * Fx);
    const float Wy = Fy * Fy * (3.0f - 2.0f * Fy);

    constexpr float InvU32 = 1.0f / 4294967295.0f;
    const float V00 = static_cast<float>(BiomeHash2D(X0, Y0, Seed)) * InvU32;
    const float V10 = static_cast<float>(BiomeHash2D(X1, Y0, Seed)) * InvU32;
    const float V01 = static_cast<float>(BiomeHash2D(X0, Y1, Seed)) * InvU32;
    const float V11 = static_cast<float>(BiomeHash2D(X1, Y1, Seed)) * InvU32;

    const float Top = FMath::Lerp(V00, V10, Wx);
    const float Bottom = FMath::Lerp(V01, V11, Wx);
    return FMath::Clamp(FMath::Lerp(Top, Bottom, Wy), 0.0f, 1.0f);
}

EMythicBiome UMythicTerritoryGrid::ComputeBiome(float Elevation, float Moisture, const FMythicBiomeThresholds &T) {
    if (Elevation > T.MountainElevation) {
        return EMythicBiome::Mountain;
    }
    if (Moisture < T.WastelandMoisture && Elevation > T.DesertElevation) {
        return EMythicBiome::Desert;
    }
    if (Moisture > T.WetlandMoisture) {
        return EMythicBiome::Wetland;
    }
    if (Moisture > T.ForestMoisture) {
        return EMythicBiome::Forest;
    }
    if (Moisture < T.WastelandMoisture) {
        return EMythicBiome::Wasteland;
    }
    return EMythicBiome::Plains;
}

EMythicBiome UMythicTerritoryGrid::GetBiomeAtCell(const FMythicCellCoord &Coord) const {
    if (!IsValidCoord(Coord)) {
        return EMythicBiome::Plains;
    }
    const float Elevation = BiomeValueNoise(Coord.X, Coord.Y, BiomeWorldSeed ^ 0xA5A5A5A5u, BiomeNoiseFrequency);
    const float Moisture = BiomeValueNoise(Coord.X, Coord.Y, BiomeWorldSeed ^ 0x5A5A5A5Au, BiomeNoiseFrequency);
    return ComputeBiome(Elevation, Moisture, BiomeThresholds);
}

EMythicBiome UMythicTerritoryGrid::GetBiomeAtWorld(const FVector &WorldPos) const {
    return GetBiomeAtCell(WorldToCell(WorldPos));
}


EMythicDangerTier UMythicTerritoryGrid::GetCellDangerTier(const FMythicCellCoord &Cell) const {
    if (!IsValidCoord(Cell)) {
        return EMythicDangerTier::Safe;
    }

    const int32 Index = CoordToIndex(Cell);
    const FMythicTerritorySnapshot &Snapshot = AdoptPublished();
    const FMythicDangerAnchors &Anchors = Snapshot.DangerAnchors;
    const FNeighbourhood Area = ReadNeighbourhood(Snapshot, Cell);
    const bool bCapitalCell = Anchors.CapitalCells.IsValidIndex(Index) && Anchors.CapitalCells[Index];
    FMythicFactionId CapitalFaction;
    int32 NearestDistanceSquared = MAX_int32;
    for (const FMythicDangerCapital &Capital : Anchors.Capitals) {
        const int32 DistanceSquared = FMath::Square(Cell.X - Capital.Center.X) + FMath::Square(Cell.Y - Capital.Center.Y);
        if (DistanceSquared < NearestDistanceSquared) {
            NearestDistanceSquared = DistanceSquared;
            CapitalFaction = Capital.Faction;
        }
    }
    // Without a capital there is nothing to measure from. Reading the whole map as frontier would put the most
    // dangerous NPCs beside new players, so only hostile holds raise danger.
    const float Distance = Anchors.Capitals.IsEmpty() ? 0.0f : FMath::Sqrt(static_cast<float>(NearestDistanceSquared)) * CellWorldSize;

    const bool bSafeZone = Area.Cell.bPlayerOwned || bCapitalCell;
    const float HostileStrength = bSafeZone
        ? 0.0f
        : FMythicDanger::HostileHoldStrength(Area.Cell, Area.Neighbours, CapitalFaction, HostilityOf(*this));
    return FMythicDanger::ComputeDangerTier(Distance, HostileStrength, bSafeZone, DangerTiers);
}

bool UMythicTerritoryGrid::IsContestedBorder(const FMythicCellCoord &Cell) const {
    if (!IsValidCoord(Cell)) {
        return false;
    }

    const FNeighbourhood Area = ReadNeighbourhood(AdoptPublished(), Cell);
    return FMythicDanger::StrongestHostileNeighbour(Area.Cell, Area.Neighbours, HostilityOf(*this)).IsSet();
}

UMythicTerritoryGrid::FNeighbourhood UMythicTerritoryGrid::ReadNeighbourhood(const FMythicTerritorySnapshot &Snapshot,
                                                                            const FMythicCellCoord &Cell) const {
    const TArray<FMythicTerritoryCell> &Cells = Snapshot.Cells;
    FNeighbourhood Area;
    const int32 Index = CoordToIndex(Cell);
    if (!Cells.IsValidIndex(Index)) {
        return Area;
    }
    Area.Cell = Cells[Index];
    const FMythicCellCoord NeighbourCoords[4] = {
        FMythicCellCoord(Cell.X + 1, Cell.Y), FMythicCellCoord(Cell.X - 1, Cell.Y),
        FMythicCellCoord(Cell.X, Cell.Y + 1), FMythicCellCoord(Cell.X, Cell.Y - 1)};
    for (int32 i = 0; i < 4; ++i) {
        if (IsValidCoord(NeighbourCoords[i])) {
            Area.Neighbours[i] = Cells[CoordToIndex(NeighbourCoords[i])];
        }
    }
    return Area;
}

void UMythicTerritoryGrid::FindDetachedRegion(FMythicFactionId Faction, int32 OwnedCount, int32 MinimumSize,
    TArray<FMythicCellCoord>& Out) const {
    constexpr int32 MaxCells = 10000;
    Out.Reset();
    MinimumSize = FMath::Max(1, MinimumSize);
    if (!Faction.IsValid() || OwnedCount > MaxCells || OwnedCount / 2 < MinimumSize) {
        return;
    }
    TArray<FMythicCellCoord> Owned;
    GetSimulatedFactionCells(Faction, MaxCells + 1, Owned);
    if (Owned.Num() != OwnedCount) {
        return;
    }
    TSet<int32> Remaining;
    Remaining.Reserve(Owned.Num());
    for (const auto Cell : Owned) {
        const int32 Index = CoordToIndex(Cell);
        if (WriteBuffer[Index].DominantFaction != Faction) {
            return;
        }
        Remaining.Add(Index);
    }

    TArray<FMythicCellCoord> Largest;
    bool bLargestTransferable = false;
    for (const auto Start : Owned) {
        if (!Remaining.Remove(CoordToIndex(Start))) {
            continue;
        }
        TArray<FMythicCellCoord> Region{Start};
        bool bTransferable = true;
        for (int32 Cursor = 0; Cursor < Region.Num(); ++Cursor) {
            const FMythicCellCoord Cell = Region[Cursor];
            bTransferable &= !WriteBuffer[CoordToIndex(Cell)].bPlayerOwned;
            for (const auto Neighbor : {FMythicCellCoord(Cell.X + 1, Cell.Y), FMythicCellCoord(Cell.X - 1, Cell.Y),
                     FMythicCellCoord(Cell.X, Cell.Y + 1), FMythicCellCoord(Cell.X, Cell.Y - 1)}) {
                if (IsValidCoord(Neighbor) && Remaining.Remove(CoordToIndex(Neighbor))) {
                    Region.Add(Neighbor);
                }
            }
        }
        if (Region.Num() > Largest.Num()) {
            Swap(Region, Largest);
            Swap(bTransferable, bLargestTransferable);
        }
        if (bTransferable && Region.Num() >= MinimumSize && Region.Num() > Out.Num()) {
            Out = MoveTemp(Region);
        }
    }
}

int32 UMythicTerritoryGrid::TransferRegion(FMythicFactionId Parent, FMythicFactionId Child, TConstArrayView<FMythicCellCoord> Region) {
    if (!Parent.IsValid() || !Child.IsValid() || Parent == Child) {
        return 0;
    }
    for (const auto Cell : Region) {
        if (!IsValidCoord(Cell) || WriteBuffer[CoordToIndex(Cell)].DominantFaction != Parent || WriteBuffer[CoordToIndex(Cell)].bPlayerOwned) {
            return 0;
        }
    }
    for (const auto Cell : Region) {
        const int32 Index = CoordToIndex(Cell);
        WriteBuffer[Index].DominantFaction = Child;
        DirtyCells[Index] = true;
    }
    return Region.Num();
}

void UMythicTerritoryGrid::GetFactionCells(FMythicFactionId Faction, int32 MaxResults, TArray<FMythicCellCoord> &OutCells) const {
    CopyFactionCells(AdoptPublished().FactionCells, Faction, MaxResults, OutCells);
}

void UMythicTerritoryGrid::GetSimulatedFactionCells(FMythicFactionId Faction, int32 MaxResults,
                                                    TArray<FMythicCellCoord> &OutCells) const {
    CopyFactionCells(WriteFactionCells, Faction, MaxResults, OutCells);
}

void UMythicTerritoryGrid::GetChangedCells(TArray<FMythicCellCoord> &OutChangedCells) const {
    OutChangedCells.Reset();
    AdoptPublished();
    for (TConstSetBitIterator<> It(PendingChangedCells); It; ++It) {
        const int32 Index = It.GetIndex();
        OutChangedCells.Add(FMythicCellCoord(
            Index % Width,
            Index / Width
            ));
    }
    PendingChangedCells.Init(false, PendingChangedCells.Num());
}

void UMythicTerritoryGrid::Serialize(FArchive &Ar) {
    constexpr int32 CurrentVersion = 2;
    int32 Version = CurrentVersion;
    Ar << Version;
    if (Ar.IsLoading() && Version != CurrentVersion) {
        Ar.SetError();
        return;
    }

    Ar << Width;
    Ar << Height;
    Ar << CellWorldSize;
    Ar << WorldOrigin.X;
    Ar << WorldOrigin.Y;
    Ar << InfluenceBleedRate;
    Ar << MinControlThreshold;

    const int64 TotalCells64 = static_cast<int64>(Width) * static_cast<int64>(Height);

    if (Ar.IsLoading()) {
        if (Width < 0 || Height < 0 || TotalCells64 < 0 || TotalCells64 > 100000000) {
            Ar.SetError();
            return;
        }
        const int32 SafeTotal = static_cast<int32>(TotalCells64);
        WriteBuffer.SetNum(SafeTotal);
        DirtyCells.Init(false, SafeTotal);
        UnadoptedChanges.Init(false, SafeTotal);
        PendingChangedCells.Init(false, SafeTotal);
    }

    const int32 TotalCells = static_cast<int32>(TotalCells64);

    for (int32 i = 0; i < TotalCells; ++i) {
        FMythicTerritoryCell &Cell = WriteBuffer[i];
        Ar << Cell.DominantFaction.Index;
        Ar << Cell.Influence;

        uint8 PlayerOwnedByte = Cell.bPlayerOwned ? 1 : 0;
        Ar << PlayerOwnedByte;
        Ar << Cell.OwningPlayerIndex;
        if (Ar.IsLoading()) {
            Cell.bPlayerOwned = PlayerOwnedByte != 0;
        }
    }

    if (Ar.IsLoading()) {
        CommitWrites();
    }
}
