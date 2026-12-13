#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "HAL/Event.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicDeveloperSettings.h"
#include "UObject/StrongObjectPtr.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
class FTerritoryMeasuredArchive final : public FMemoryWriter {
public:
    explicit FTerritoryMeasuredArchive(TArray<uint8> &OutBytes) : FMemoryWriter(OutBytes) {}

    void Serialize(void *Data, int64 Size) override {
        ++Calls;
        FMemoryWriter::Serialize(Data, Size);
    }

    int32 Calls = 0;
};

bool VerifyTerritoryWire(FAutomationTestBase &Test, UMythicTerritoryGrid &Grid, int32 ByteCount) {
    UMythicTerritoryGrid::FCheckpoint Snapshot;
    if (!Grid.CaptureCheckpoint(Snapshot)) return false;
    for (const bool bSwap : {false, true}) {
        TArray<uint8> Scalar, Batched;
        Scalar.Reserve(ByteCount);
        Batched.Reserve(ByteCount);
        FTerritoryMeasuredArchive Reference(Scalar);
        FTerritoryMeasuredArchive Packed(Batched);
        Reference.SetByteSwapping(bSwap);
        Packed.SetByteSwapping(bSwap);

        const uint64 Start = FPlatformTime::Cycles64();
        int32 Version = UMythicTerritoryGrid::SaveVersion;
        Reference << Version << Snapshot.Width << Snapshot.Height << Snapshot.CellSize << Snapshot.Origin.X
                  << Snapshot.Origin.Y << Snapshot.Bleed << Snapshot.Threshold;
        for (auto &Cell : Snapshot.Cells) {
            uint8 Owned = Cell.bPlayerOwned;
            Reference << Cell.DominantFaction.Index << Cell.Influence << Owned << Cell.OwningPlayerIndex;
        }
        const uint64 Encoded = FPlatformTime::Cycles64();
        UMythicTerritoryGrid::SerializeCheckpoint(Packed, Snapshot);
        const uint64 Finished = FPlatformTime::Cycles64();
        if (!Test.TestTrue(TEXT("territory batches retain the exact field layout"),
                           !Reference.IsError() && !Packed.IsError() && Batched == Scalar)
            || !Test.TestTrue(TEXT("one archive call covers multiple cells"), Packed.Calls < Reference.Calls)) return false;

        FMemoryReader Reader(Batched);
        Reader.SetByteSwapping(bSwap);
        UMythicTerritoryGrid::FCheckpoint Restored;
        UMythicTerritoryGrid::SerializeCheckpoint(Reader, Restored);
        if (!Test.TestTrue(TEXT("the grid consumes every row in either byte order"),
                           !Reader.IsError() && Reader.AtEnd() && Restored.Cells.Num() == Snapshot.Cells.Num())) return false;
        for (int32 Index = 0; Index < Snapshot.Cells.Num(); ++Index) {
            const auto &Before = Snapshot.Cells[Index];
            const auto &After = Restored.Cells[Index];
            if (Before.Influence != After.Influence || Before.DominantFaction != After.DominantFaction
                || Before.bPlayerOwned != After.bPlayerOwned || Before.OwningPlayerIndex != After.OwningPlayerIndex) {
                Test.AddError(TEXT("A restored territory cell differs from its owner."));
                return false;
            }
        }
        Test.AddInfo(FString::Printf(TEXT("TerritoryWire cells=%d swap=%d scalar_writes=%d batch_writes=%d scalar_ms=%.4f batch_ms=%.4f"),
            Snapshot.Cells.Num(), bSwap ? 1 : 0, Reference.Calls, Packed.Calls,
            FPlatformTime::ToMilliseconds64(Encoded - Start), FPlatformTime::ToMilliseconds64(Finished - Encoded)));
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTerritoryPublicationTest,
    "Mythic.LivingWorld.Territory.SparsePublication",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTerritoryPublicationTest::RunTest(const FString &Parameters) {
    const auto *LivingWorld = GetDefault<UMythicDeveloperSettings>()->LivingWorldSettings.LoadSynchronous();
    const auto *Settings = LivingWorld ? LivingWorld->TerritorySettings.LoadSynchronous() : nullptr;
    const auto *Factions = LivingWorld ? LivingWorld->FactionSettings.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("shipped grid"), Settings) || !TestNotNull(TEXT("shipped factions"), Factions)) {
        return false;
    }
    auto *Database = NewObject<UMythicFactionDatabase>();
    Database->Initialize(Factions);
    FMythicFactionId First, Second;
    Database->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &) {
        if (!First.IsValid()) {
            First = Id;
        } else if (!Second.IsValid()) {
            Second = Id;
        }
    });
    if (!TestTrue(TEXT("two active factions are available"), First.IsValid() && Second.IsValid())) {
        return false;
    }
    TStrongObjectPtr<UMythicTerritoryGrid> Grid(NewObject<UMythicTerritoryGrid>());
    Grid->Initialize(Settings);
    const int32 Width = Grid->GetWidth();
    const int32 Total = Width * Grid->GetHeight();
    const auto Coord = [Width](int32 Index) { return FMythicCellCoord(Index % Width, Index / Width); };
    if (!TestTrue(TEXT("the grid spans multiple dirty words"), Total > NumBitsPerDWORD)) {
        return false;
    }

    TArray<FMythicCellCoord> Cells;
    const auto Collect = [&] {
        Cells.Reset();
        Grid->VisitChangedCells([&](FMythicCellCoord Cell, const FMythicTerritoryCell &) { Cells.Add(Cell); });
    };
    Collect();
    TestTrue(TEXT("initial publication has no pending edits"), Cells.IsEmpty());
    FEventRef Halfway, Resume;
    const FTimespan Timeout = FTimespan::FromSeconds(10);
    const double Start = FPlatformTime::Seconds();
    // The reader deliberately misses the first half so a recycled slot must catch up across many swaps.
    auto Producer = Async(EAsyncExecution::Thread, [&, Writer = Grid.Get()] {
        for (int32 Index = 1; Index < Total - 1; ++Index) {
            const auto Owner = (Index & 1) ? First : Second;
            Writer->SetCellInfluence(Coord(0), Owner, 1.f);
            Writer->SetCellInfluence(Coord(Total - 1), Owner, 1.f);
            Writer->SetCellInfluence(Coord(Index), Second, 1.f);
            Writer->CommitWrites();
            if (Index == Total / 2) {
                Halfway->Trigger();
                if (!Resume->Wait(Timeout)) {
                    return false;
                }
            }
        }
        return true;
    });
    const bool bStarted = Halfway->Wait(Timeout);
    bool bCoherent = true;
    bool bOrdered = true;
    bool bFirstChanged = false;
    bool bLastChanged = false;
    int32 Expected = 1;
    int32 Reads = 0;
    auto Read = [&] {
        Grid->GetFactionCells(First, Total, Cells);
        bCoherent &= Cells.IsEmpty() || (Cells.Num() == 2 && Cells[0] == Coord(0) && Cells[1] == Coord(Total - 1));
        // Only the two markers can change more than once. Draining while the producer writes must never replay an interior cell.
        Grid->VisitChangedCells([&](FMythicCellCoord Cell, const FMythicTerritoryCell &State) {
            const int32 Index = Cell.Y * Width + Cell.X;
            if (Index == 0) {
                bFirstChanged = true;
                bCoherent &= State.DominantFaction == Grid->GetDominantFaction(Coord(Total - 1));
            } else if (Index == Total - 1) {
                bLastChanged = true;
            } else {
                bOrdered &= Index == Expected && State.DominantFaction == Second;
                ++Expected;
            }
        });
        ++Reads;
    };
    Read();
    Resume->Trigger();
    while (!Producer.IsReady()) {
        Read();
    }
    const bool bFinished = Producer.Get();
    Read();
    const double Elapsed = FPlatformTime::Seconds() - Start;
    TestTrue(TEXT("writer and reader exchanged publications"), bStarted && bFinished);
    TestTrue(TEXT("the two distant marker cells never tear"), bCoherent);
    AddInfo(FString::Printf(TEXT("%d sparse commits and %d faction reads in %.3f ms"), Total - 2, Reads, Elapsed * 1000));

    TestTrue(TEXT("all changes survive skipped commits and concurrent drains without replay"),
             bFirstChanged && bLastChanged && bOrdered && Expected == Total - 1);
    Grid->CommitWrites();
    Collect();
    TestTrue(TEXT("an idle commit does not replay consumed changes"), Cells.IsEmpty());

    Grid->SetCellInfluence(Coord(1), First, 1.f);
    Grid->CommitWrites();
    TestTrue(TEXT("a normal query adopts the first edit"), Grid->GetDominantFaction(Coord(1)) == First);
    Grid->SetCellInfluence(Coord(2), First, 1.f);
    Grid->CommitWrites();
    Grid->VisitChangedCells([&](FMythicCellCoord Cell, const FMythicTerritoryCell &State) {
        if (Cells.IsEmpty()) {
            Grid->SetCellInfluence(Coord(1), Second, 1.f);
            Grid->SetCellInfluence(Coord(2), Second, 1.f);
            Grid->CommitWrites();
        }
        Cells.Add(Cell);
        TestTrue(TEXT("nested reads remain on the visited commit"),
                 Grid->GetDominantFaction(Cell) == First && State.DominantFaction == First);
    });
    TestTrue(TEXT("both edits merge in row order"), Cells.Num() == 2 && Cells[0] == Coord(1) && Cells[1] == Coord(2));
    Collect();
    TestTrue(TEXT("the next visit receives the reversal"),
             Cells.Num() == 2 && Grid->GetDominantFaction(Coord(1)) == Second && Grid->GetDominantFaction(Coord(2)) == Second);

    TArray<int32> Counts;
    Grid->GetWriteCellCounts(Counts);
    Grid->GetFactionCells(Second, Total, Cells);
    TestEqual(TEXT("faction occupancy matches its published cells"), Cells.Num(), Counts[Second.Index]);
    TestEqual(TEXT("counts cover every controlled cell"), Counts[First.Index] + Counts[Second.Index], Total);
    const FMythicCellCoord Middle = Coord(Total / 2);
    Grid->SetCellInfluence(Middle, First, 1.f);
    Grid->SetCellPlayerOwned(Middle, true, First.Index);
    TestTrue(TEXT("simulation sees the edit first"), Grid->GetSimulatedDominantFaction(Middle) == First);
    TestTrue(TEXT("reader still sees the last commit"), Grid->GetDominantFaction(Middle) == Second);
    Grid->GetSimulatedFactionCells(First, Total, Cells);
    TestFalse(TEXT("region selection uses the last committed membership"), Cells.Contains(Middle));
    Grid->CommitWrites();
    Grid->GetFactionCells(First, Total, Cells);
    TestTrue(TEXT("the new faction owns the cell after publication"), Cells.Contains(Middle));
    TestTrue(TEXT("player ownership survives the handoff"), Grid->GetCell(Middle).bPlayerOwned != 0);
    Collect();
    TestTrue(TEXT("two edits of one cell produce one replication update"), Cells.Num() == 1 && Cells[0] == Middle);

    TArray<uint8> Saved;
    FMemoryWriter Writer(Saved);
    Grid->Serialize(Writer);
    if (!TestFalse(TEXT("grid saved"), Writer.IsError()) || !VerifyTerritoryWire(*this, *Grid.Get(), Saved.Num())) {
        return false;
    }
    const auto InitialBiome = Grid->GetBiomeAtCell(Middle);
    Grid->Initialize(Settings);
    TestFalse(TEXT("reinitializing the same dimensions clears ownership"), Grid->GetDominantFaction(Middle).IsValid());
    FMemoryReader Reader(Saved);
    Grid->Serialize(Reader);
    TestFalse(TEXT("valid grid restored"), Reader.IsError());
    TestTrue(TEXT("restored cell and danger agree"), Grid->GetDominantFaction(Middle) == First
        && Grid->GetCellDangerTier(Middle) == EMythicDangerTier::Safe);
    TestEqual(TEXT("biome survives restoration"), Grid->GetBiomeAtCell(Middle), InitialBiome);
    Grid->GetWriteCellCounts(Counts);
    Grid->GetSimulatedFactionCells(First, Total, Cells);
    TestEqual(TEXT("restore rebuilds counts and the faction index"), Counts[First.Index], Cells.Num());
    Saved.Pop(EAllowShrinking::No);
    FMemoryReader Truncated(Saved);
    Grid->Serialize(Truncated);
    TestTrue(TEXT("truncated rows fail without replacing the active grid"),
        Truncated.IsError() && Grid->GetDominantFaction(Middle) == First && Grid->GetCell(Middle).bPlayerOwned);

    int32 Commits = 0;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicTerritoryCommits="), Commits) && Commits > 0) {
        const int32 Words = FMath::DivideAndRoundUp(Total, static_cast<int32>(NumBitsPerDWORD));
        const auto Measure = [&](const TCHAR *Scenario, int32 DirtyWords, int32 ReadEvery) {
            // Exclude initial buffer allocation from all four measurements.
            for (const auto Owner : {First, Second, First}) {
                for (int32 Index = 0; Index < Total; ++Index) {
                    Grid->SetCellInfluence(Coord(Index), Owner, 1.f);
                }
                Grid->CommitWrites();
                Collect();
            }
            const int32 Sweep = DirtyWords ? Words / DirtyWords : 1;
            uint64 PublishCycles = 0;
            uint64 ReadCycles = 0;
            int64 Delivered = 0;
            int32 Drains = 0;
            bool bValidRows = true;
            for (int32 Pass = 0; Pass < Commits; ++Pass) {
                const auto Owner = ((Pass / Sweep) & 1) ? First : Second;
                const int32 Base = (Pass % Sweep) * DirtyWords;
                for (int32 Word = 0; Word < DirtyWords; ++Word) {
                    Grid->SetCellInfluence(Coord((Base + Word) * NumBitsPerDWORD), Owner, 1.f);
                }
                const uint64 PublishStart = FPlatformTime::Cycles64();
                Grid->CommitWrites();
                PublishCycles += FPlatformTime::Cycles64() - PublishStart;
                if ((Pass + 1) % ReadEvery == 0 || Pass + 1 == Commits) {
                    const uint64 ReadStart = FPlatformTime::Cycles64();
                    Grid->VisitChangedCells([&](FMythicCellCoord Cell, const FMythicTerritoryCell &State) {
                        bValidRows &= (Cell.Y * Width + Cell.X) % NumBitsPerDWORD == 0 && State.DominantFaction == Owner;
                        ++Delivered;
                    });
                    ReadCycles += FPlatformTime::Cycles64() - ReadStart;
                    ++Drains;
                }
            }
            TestEqual(TEXT("every benchmark edit reached replication once"), Delivered, static_cast<int64>(Commits) * DirtyWords);
            TestTrue(TEXT("replication visits the expected cells and owners"), bValidRows);
            Grid->GetWriteCellCounts(Counts);
            Grid->GetFactionCells(Second, Total, Cells);
            TestEqual(TEXT("the final faction index agrees with the producer"), Cells.Num(), Counts[Second.Index]);
            AddInfo(FString::Printf(TEXT("Territory %s grid=%dx%d commits=%d dirty_words=%d publish_ms=%.4f drains=%d read_ms=%.4f cells=%lld"),
                Scenario, Width, Grid->GetHeight(), Commits, DirtyWords, FPlatformTime::ToMilliseconds64(PublishCycles),
                Drains, FPlatformTime::ToMilliseconds64(ReadCycles), Delivered));
        };
        Measure(TEXT("idle"), 0, 1);
        Measure(TEXT("sparse"), 1, 1);
        Measure(TEXT("sparse skipped"), 1, Words);
        Measure(TEXT("all words"), Words, 1);
    }
    return true;
}

#endif
