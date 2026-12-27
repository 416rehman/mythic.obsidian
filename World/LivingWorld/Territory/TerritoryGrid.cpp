
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Algo/Reverse.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"

namespace {
// The wire preserves individual fields, including the archive's float byte order. Runtime cell padding stays private.
struct FTerritoryCellWire {
    uint8 Faction;
    uint8 Influence[sizeof(float)];
    uint8 PlayerOwned;
    uint8 Player;
};
constexpr int64 SerializedTerritoryCellBytes = sizeof(FTerritoryCellWire);
static_assert(SerializedTerritoryCellBytes == sizeof(FMythicFactionId::Index) + sizeof(float)
    + sizeof(uint8) + sizeof(FMythicTerritoryCell::OwningPlayerIndex));

/** Asked of the faction database on each query, so the grid never keeps its own copy of who is at war. Only Hostile counts. */
auto HostilityOf(const UMythicTerritoryGrid &Grid) {
    const UMythicLivingWorldSubsystem *LivingWorld = Grid.GetTypedOuter<UMythicLivingWorldSubsystem>();
    const UMythicFactionDatabase *Factions = LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
    return [Factions](FMythicFactionId A, FMythicFactionId B) {
        return Factions && Factions->GetRelationship(A, B) == EMythicFactionRelation::Hostile;
    };
}

}

#if WITH_EDITOR
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "MythicTerritoryGridSettings"

EDataValidationResult UMythicTerritoryGridSettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);
    if (!FMath::IsFinite(CellWorldSize) || CellWorldSize <= 0.0f) {
        Context.AddError(LOCTEXT("InvalidTerritoryCellSize", "Territory Cell World Size must be finite and positive."));
        Result = EDataValidationResult::Invalid;
    }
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
    const int32 TotalCells = Width * Height;
    WriteBuffer.Reset(TotalCells);
    WriteBuffer.SetNum(TotalCells);
    RebuildGrid();

    UE_LOG(LogMythTerritory, Log, TEXT("Territory Grid initialized: %dx%d (%d cells), cell size %.0fcm"),
           Width, Height, TotalCells, CellWorldSize);
}

void UMythicTerritoryGrid::RebuildGrid() {
    const int32 TotalCells = WriteBuffer.Num();
    Updates.SetNumUninitialized(TotalCells);
    Biomes.SetNumUninitialized(TotalCells);
    FMemory::Memzero(CellCounts);
    for (int32 Index = 0; Index < TotalCells; ++Index) {
        const int32 X = Index % Width;
        const int32 Y = Index / Width;
        const float Elevation = BiomeValueNoise(X, Y, BiomeWorldSeed ^ 0xA5A5A5A5u, BiomeNoiseFrequency);
        const float Moisture = BiomeValueNoise(X, Y, BiomeWorldSeed ^ 0x5A5A5A5Au, BiomeNoiseFrequency);
        Biomes[Index] = ComputeBiome(Elevation, Moisture, BiomeThresholds);
        const FMythicFactionId Owner = WriteBuffer[Index].DominantFaction;
        if (Owner.IsValid()) {
            ++CellCounts[Owner.Index];
        }
    }
    Capitals.Reset();
    DangerAnchors.Reset();
    LastPublished = nullptr;
    DirtyCells.Init(false, TotalCells);
    PendingChanges = nullptr;
    MergedChanges.Init(false, TotalCells);
    ChangedAt.Init(CommitCount + 1, FMath::DivideAndRoundUp(TotalCells, static_cast<int32>(NumBitsPerDWORD)));
    CommitWrites();
}

void UMythicTerritoryGrid::SetControl(int32 Index, FMythicFactionId Faction, float Influence) {
    FMythicTerritoryCell &Cell = WriteBuffer[Index];
    if (Cell.DominantFaction != Faction) {
        if (Cell.DominantFaction.IsValid()) {
            --CellCounts[Cell.DominantFaction.Index];
        }
        if (Faction.IsValid()) {
            ++CellCounts[Faction.Index];
        }
        Cell.DominantFaction = Faction;
    } else if (Cell.Influence == Influence) {
        return;
    }
    Cell.Influence = Influence;
    DirtyCells[Index] = true;
}

void UMythicTerritoryGrid::SetCellInfluence(const FMythicCellCoord &Coord, FMythicFactionId Faction, float Influence) {
    if (!IsValidCoord(Coord)) {
        return;
    }

    SetControl(CoordToIndex(Coord), Faction, FMath::Clamp(Influence, 0.0f, 1.0f));
}

void UMythicTerritoryGrid::PushInfluence(const FMythicCellCoord &Middle, int32 Reach, FMythicFactionId Faction, float Influence) {
    for (int32 Y = Middle.Y - Reach; Y <= Middle.Y + Reach; ++Y) {
        for (int32 X = Middle.X - Reach; X <= Middle.X + Reach; ++X) {
            const FMythicCellCoord Coord(X, Y);
            if (!IsValidCoord(Coord)) continue;
            const auto Cell = WriteBuffer[CoordToIndex(Coord)];
            const bool bHolds = Cell.DominantFaction == Faction;
            // Nobody can lose land that belongs to somebody else.
            if (!bHolds && Influence < 0.f) continue;
            const float Hold = (bHolds || !Cell.DominantFaction.IsValid() ? Cell.Influence : -Cell.Influence) + Influence;
            const auto Holder = Hold > 0.f ? Faction : bHolds ? FMythicFactionId() : Cell.DominantFaction;
            SetCellInfluence(Coord, Holder, FMath::Abs(bHolds ? FMath::Max(Hold, 0.f) : Hold));
        }
    }
}

void UMythicTerritoryGrid::SetCellPlayerOwned(const FMythicCellCoord &Coord, bool bOwned, uint8 PlayerIndex) {
    if (!IsValidCoord(Coord)) {
        return;
    }

    const int32 Index = CoordToIndex(Coord);
    FMythicTerritoryCell &Cell = WriteBuffer[Index];
    if (Cell.bPlayerOwned == bOwned && Cell.OwningPlayerIndex == PlayerIndex) {
        return;
    }
    Cell.bPlayerOwned = bOwned;
    Cell.OwningPlayerIndex = PlayerIndex;
    DirtyCells[Index] = true;
}

void UMythicTerritoryGrid::PropagateInfluence() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryGrid_PropagateInfluence);


    const int32 TotalCells = Width * Height;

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

        SetControl(i, NewFaction, NewInfluence);
    }
}

void UMythicTerritoryGrid::GetWriteCellCounts(TArray<int32> &OutCountsByFactionIndex) const {
    OutCountsByFactionIndex.Reset();
    OutCountsByFactionIndex.Append(CellCounts, UE_ARRAY_COUNT(CellCounts));
}

void UMythicTerritoryGrid::CommitWrites() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryGrid_CommitWrites);
    bool bAnchorsChanged = false;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryGrid_RefreshDangerAnchors);
        bAnchorsChanged = RefreshDangerAnchors();
    }
    if (LastPublished && !bAnchorsChanged && !DirtyCells.Contains(true)) {
        return;
    }

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTerritoryGrid_PublishSnapshot);
    FMythicTerritorySnapshot &Snapshot = Published.GetWriteBuffer();
    Snapshot.Cells.SetNum(WriteBuffer.Num());
    Snapshot.Factions.SetNum(ChangedAt.Num());
    Snapshot.SinceOlder.SetNumUninitialized(WriteBuffer.Num());
    // When this slot was the previous commit, the older slot survived. Otherwise the previous one survived.
    const uint32 *Carry = nullptr;
    if (LastPublished) {
        Carry = (Snapshot.Commit + 1 == LastPublished->Commit ? LastPublished->SinceOlder : LastPublished->SincePrevious).GetData();
    }
    // The returned slot may have missed any number of swaps while the reader held it.
    for (int32 Word = 0; Word < ChangedAt.Num(); ++Word) {
        const uint32 Changes = DirtyCells.GetData()[Word];
        Snapshot.SinceOlder.GetData()[Word] = Changes | (Carry ? Carry[Word] : 0u);
        if (Changes) {
            ChangedAt[Word] = CommitCount + 1;
        }
        if (ChangedAt[Word] <= Snapshot.Commit) {
            continue;
        }
        const int32 First = Word * NumBitsPerDWORD;
        const int32 End = FMath::Min<int32>(First + NumBitsPerDWORD, WriteBuffer.Num());
        auto &Mask = Snapshot.Factions[Word];
        Mask = {};
        for (int32 Index = First; Index < End; ++Index) {
            const auto &Cell = WriteBuffer[Index];
            Snapshot.Cells[Index] = Cell;
            Mask[Cell.DominantFaction.Index] = true;
        }
    }

    Swap(DirtyCells, Snapshot.SincePrevious);
    DirtyCells.Init(false, WriteBuffer.Num());

    Snapshot.DangerAnchors = DangerAnchors;
    Snapshot.Commit = ++CommitCount;
    LastPublished = &Snapshot;
    Published.SwapWriteBuffers();
}

const FMythicTerritorySnapshot &UMythicTerritoryGrid::AdoptPublished() const {
    check(IsInGameThread());
    if (!bVisitingPublished && Published.IsDirty()) {
        if (PendingChanges && PendingChanges != &MergedChanges) {
            // The producer can reclaim this mask as soon as we return the old read slot.
            MergedChanges.SetRangeFromRange(0, MergedChanges.Num(), *PendingChanges);
            PendingChanges = &MergedChanges;
        }
        const uint64 Previous = Published.Read().Commit;
        Published.SwapReadBuffers();
        const FMythicTerritorySnapshot &Snapshot = Published.Read();
        const auto &Changes = Previous + 1 == Snapshot.Commit ? Snapshot.SincePrevious : Snapshot.SinceOlder;
        if (PendingChanges) {
            MergedChanges.CombineWithBitwiseOR(Changes, EBitwiseOperatorFlags::MaxSize);
        } else {
            PendingChanges = &Changes;
        }
    }
    return Published.Read();
}

bool UMythicTerritoryGrid::RefreshDangerAnchors() {
    const UMythicLivingWorldSubsystem *LivingWorld = GetTypedOuter<UMythicLivingWorldSubsystem>();
    const UMythicSettlementRegistry *Settlements = LivingWorld ? LivingWorld->GetSettlementRegistry() : nullptr;

    CandidateCapitals.Reset();
    if (Settlements) {
        Settlements->GetAllSettlementIds(SettlementIds);
        for (const int32 Id : SettlementIds) {
            const FMythicSettlementData *Data = Settlements->GetSimulatedSettlement(Id);
            if (Data && Data->bIsCapital && !Data->RasterizedCells.IsEmpty()) {
                CandidateCapitals.Add(FMythicDangerCapital{Id, Data->CenterCell, Data->GoverningFaction, Data->RasterizedCells.Num()});
            }
        }
    }
    // Equal distances resolve to the lowest settlement id, independent of map iteration order.
    CandidateCapitals.Sort([](const auto &A, const auto &B) { return A.SettlementId < B.SettlementId; });
    if (Capitals == CandidateCapitals) {
        return false;
    }
    Swap(Capitals, CandidateCapitals);
    if (Capitals.IsEmpty()) {
        DangerAnchors.Reset();
        return true;
    }

    auto Field = MakeShared<TArray<FMythicDangerAnchor>, ESPMode::ThreadSafe>();
    Field->SetNum(WriteBuffer.Num());
    for (int32 Index = 0; Index < Field->Num(); ++Index) {
        const int32 X = Index % Width;
        const int32 Y = Index / Width;
        auto &Anchor = (*Field)[Index];
        int32 Nearest = MAX_int32;
        for (const auto &Capital : Capitals) {
            const int32 Distance = FMath::Square(X - Capital.Center.X) + FMath::Square(Y - Capital.Center.Y);
            if (Distance < Nearest) {
                Nearest = Distance;
                Anchor.Faction = Capital.Faction;
            }
        }
        Anchor.Distance = FMath::Sqrt(static_cast<float>(Nearest)) * CellWorldSize;
    }
    for (const FMythicDangerCapital &Capital : Capitals) {
        for (const FMythicCellCoord &Cell : Settlements->GetSimulatedSettlement(Capital.SettlementId)->RasterizedCells) {
            if (IsValidCoord(Cell)) {
                (*Field)[CoordToIndex(Cell)].bCapital = true;
            }
        }
    }
    UE_LOG(LogMythTerritory, Log, TEXT("Danger map anchored on %d capital(s)."), Capitals.Num());
    DangerAnchors = Field;
    return true;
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
    if (CellWorldSize <= 0.0f || Width <= 0 || Height <= 0) {
        return FMythicCellCoord(0, 0);
    }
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
    return IsValidCoord(Coord) ? Biomes[CoordToIndex(Coord)] : EMythicBiome::Plains;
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
    const FMythicDangerAnchor Anchor = Snapshot.DangerAnchors ? (*Snapshot.DangerAnchors)[Index] : FMythicDangerAnchor{};
    const auto &Center = Snapshot.Cells[Index];
    const bool bSafe = Center.bPlayerOwned || Anchor.bCapital;
    float HostileStrength = 0.0f;
    if (!bSafe && Center.DominantFaction.IsValid()) {
        const FNeighbourhood Area = ReadNeighbourhood(Snapshot, Cell);
        HostileStrength = FMythicDanger::HostileHoldStrength(Area.Cell, Area.Neighbours, Anchor.Faction, HostilityOf(*this));
    }
    return FMythicDanger::ComputeDangerTier(Anchor.Distance, HostileStrength, bSafe, DangerTiers);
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
    TConstArrayView<FMythicCellCoord> Towns, TArray<FMythicCellCoord>& Out) const {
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
            bTransferable &= !WriteBuffer[CoordToIndex(Cell)].bPlayerOwned && !Towns.Contains(Cell);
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
        SetControl(Index, Child, WriteBuffer[Index].Influence);
    }
    return Region.Num();
}

void UMythicTerritoryGrid::CopyFactionCells(const FMythicTerritorySnapshot &Snapshot, FMythicFactionId Faction,
                                            int32 MaxResults, TArray<FMythicCellCoord> &OutCells) const {
    OutCells.Reset();
    if (!Faction.IsValid() || MaxResults <= 0) {
        return;
    }
    for (int32 Word = 0; Word < Snapshot.Factions.Num(); ++Word) {
        if (!Snapshot.Factions[Word][Faction.Index]) {
            continue;
        }
        const int32 First = Word * NumBitsPerDWORD;
        const int32 End = FMath::Min<int32>(First + NumBitsPerDWORD, Snapshot.Cells.Num());
        for (int32 Index = First; Index < End; ++Index) {
            if (Snapshot.Cells[Index].DominantFaction == Faction) {
                OutCells.Emplace(Index % Width, Index / Width);
                if (OutCells.Num() == MaxResults) {
                    return;
                }
            }
        }
    }
}

void UMythicTerritoryGrid::GetFactionCells(FMythicFactionId Faction, int32 MaxResults, TArray<FMythicCellCoord> &OutCells) const {
    CopyFactionCells(AdoptPublished(), Faction, MaxResults, OutCells);
}

void UMythicTerritoryGrid::GetSimulatedFactionCells(FMythicFactionId Faction, int32 MaxResults,
                                                    TArray<FMythicCellCoord> &OutCells) const {
    if (LastPublished) {
        CopyFactionCells(*LastPublished, Faction, MaxResults, OutCells);
    } else {
        OutCells.Reset();
    }
}

void UMythicTerritoryGrid::Serialize(FArchive &Ar) {
    FCheckpoint Pending;
    if (Ar.IsSaving() && !CaptureCheckpoint(Pending)) {
        Ar.SetError();
        return;
    }
    SerializeCheckpoint(Ar, Pending);
    if (Ar.IsLoading() && !Ar.IsError()) InstallCheckpoint(MoveTemp(Pending));
}

bool UMythicTerritoryGrid::CaptureCheckpoint(FCheckpoint &Pending) {
    Pending.Width = Width;
    Pending.Height = Height;
    Pending.CellSize = CellWorldSize;
    Pending.Origin = WorldOrigin;
    Pending.Bleed = InfluenceBleedRate;
    Pending.Threshold = MinControlThreshold;
    Pending.Cells = WriteBuffer;
    return true;
}

void UMythicTerritoryGrid::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsLoading() && Version != SaveVersion) {
        Ar.SetError();
        return;
    }

    Ar << Pending.Width << Pending.Height << Pending.CellSize << Pending.Origin.X << Pending.Origin.Y
       << Pending.Bleed << Pending.Threshold;
    if (Ar.IsLoading()) {
        const int64 Total = static_cast<int64>(Pending.Width) * Pending.Height;
        const int64 Size = Ar.TotalSize();
        if (Ar.IsError() || Pending.Width <= 0 || Pending.Height <= 0 || Total > 100000000
            || (Size >= 0 && Total * SerializedTerritoryCellBytes > Size - Ar.Tell())
            || !FMath::IsFinite(Pending.CellSize) || Pending.CellSize <= 0.f || Pending.Origin.ContainsNaN()
            || !FMath::IsWithinInclusive(Pending.Bleed, 0.f, 1.f) || !FMath::IsWithinInclusive(Pending.Threshold, 0.f, 1.f)) {
            Ar.SetError();
            return;
        }
        Pending.Cells.SetNum(static_cast<int32>(Total));
    }

    constexpr int32 BatchSize = PLATFORM_CACHE_LINE_SIZE / SerializedTerritoryCellBytes;
    static_assert(BatchSize > 0);
    FTerritoryCellWire Batch[BatchSize];
    const bool bSwap = Ar.IsByteSwapping();
    for (int32 First = 0; First < Pending.Cells.Num(); First += BatchSize) {
        const int32 Count = FMath::Min(BatchSize, Pending.Cells.Num() - First);
        const int64 Bytes = Count * SerializedTerritoryCellBytes;
        if (Ar.IsSaving()) {
            for (int32 Index = 0; Index < Count; ++Index) {
                const auto &Cell = Pending.Cells[First + Index];
                auto &Wire = Batch[Index];
                Wire.Faction = Cell.DominantFaction.Index;
                FMemory::Memcpy(Wire.Influence, &Cell.Influence, sizeof(Cell.Influence));
                if (bSwap) Algo::Reverse(Wire.Influence);
                Wire.PlayerOwned = Cell.bPlayerOwned;
                Wire.Player = Cell.OwningPlayerIndex;
            }
            Ar.Serialize(Batch, Bytes);
            if (Ar.IsError()) return;
        } else if (Ar.IsLoading()) {
            Ar.Serialize(Batch, Bytes);
            if (Ar.IsError()) return;
            for (int32 Index = 0; Index < Count; ++Index) {
                auto &Cell = Pending.Cells[First + Index];
                auto &Wire = Batch[Index];
                Cell.DominantFaction.Index = Wire.Faction;
                if (bSwap) Algo::Reverse(Wire.Influence);
                FMemory::Memcpy(&Cell.Influence, Wire.Influence, sizeof(Cell.Influence));
                if (Wire.PlayerOwned > 1 || !FMath::IsWithinInclusive(Cell.Influence, 0.f, 1.f)) {
                    Ar.SetError();
                    return;
                }
                Cell.bPlayerOwned = Wire.PlayerOwned != 0;
                Cell.OwningPlayerIndex = Wire.Player;
            }
        }
    }
}

void UMythicTerritoryGrid::InstallCheckpoint(FCheckpoint &&Pending) {
    Width = Pending.Width;
    Height = Pending.Height;
    CellWorldSize = Pending.CellSize;
    WorldOrigin = Pending.Origin;
    InfluenceBleedRate = Pending.Bleed;
    MinControlThreshold = Pending.Threshold;
    WriteBuffer = MoveTemp(Pending.Cells);
    RebuildGrid();
}
