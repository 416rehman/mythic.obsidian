#include "Mass/Processors/MythicHabitatProcessor.h"

#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassExecutionContext.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

TRACE_DECLARE_INT_COUNTER(MythicHabitatCells, TEXT("Mythic/Population/HabitatCells"));
TRACE_DECLARE_INT_COUNTER(MythicHabitatPending, TEXT("Mythic/Population/HabitatPending"));
TRACE_DECLARE_INT_COUNTER(MythicHabitatAdmitted, TEXT("Mythic/Population/HabitatAdmitted"));

FMythicHomeDraw FMythicHomeDraw::ForCell(const FMythicCreatureSpeciesRow &Kind, FMythicCellCoord Cell,
                                        uint32 WorldSeed, float Carrion) {
    if (Kind.Habitat != EMythicCreatureHabitat::Wild || Kind.HomeSpacingCells < 1 || !(Kind.SpawnWeight > 0.f)
        || Cell.X < 0 || Cell.Y < 0) return {};

    // Adjacent tiles can jitter towards each other without crossing the kind's minimum separation.
    const uint32 Gap = Kind.HomeSpacingCells;
    const uint32 Jitter = Gap / 2;
    const uint32 Tile = Gap + Jitter;
    const uint32 Salt = HashCombine(WorldSeed, Kind.SpeciesId);
    // The low bits of FRandomStream repeat, especially for spans that are powers of two.
    const auto Pick = [](FRandomStream &Stream, uint32 Span) {
        return uint32((uint64(Stream.GetUnsignedInt()) * Span) >> 32);
    };
    FRandomStream Offset(Salt);
    const uint64 X = uint64(Cell.X) + Pick(Offset, Tile);
    const uint64 Y = uint64(Cell.Y) + Pick(Offset, Tile);
    if (X % Tile > Jitter || Y % Tile > Jitter) return {};
    const uint32 Seed = HashCombine(Salt, HashCombine(uint32(X / Tile), uint32(Y / Tile)));
    FRandomStream Draw(Seed);
    if (X % Tile != Pick(Draw, Jitter + 1) || Y % Tile != Pick(Draw, Jitter + 1)) return {};

    const double Odds = Kind.SpawnWeight * (Kind.bIsScavenger ? 1. + FMath::Max(0.f, Carrion) : 1.);
    const bool bAvailable = Draw.GetFraction() < Odds / (1. + Odds);
    const int32 Size = Kind.bIsPackAnimal ? Draw.RandRange(Kind.MinPackSize, Kind.MaxPackSize) : 1;
    return {Seed, Size, bAvailable};
}

UMythicHabitatProcessor::UMythicHabitatProcessor() : Members(*this) {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UMythicTerritoryPatrolSpawnerProcessor::StaticClass()->GetFName());
}

void UMythicHabitatProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &) {
    Members.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Members.AddTagRequirement<FMythicEncounterEntityTag>(EMassFragmentPresence::None);
    Members.AddTagRequirement<FMythicDebugPedTag>(EMassFragmentPresence::None);
    Members.AddRequirement<FMythicPlacementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Members.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Members.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly);
}

bool UMythicHabitatProcessor::IsLivestockEligible(const FMythicSpawnPoint &Anchor, const FMythicCreatureSpeciesRow &Kind) {
    return Anchor.Purpose == EMythicSpawnPointPurpose::Livestock && Kind.Habitat == EMythicCreatureHabitat::Domestic
        && Kind.DomesticAnimalsPerAnchor > 0 && Kind.SpeciesTag.IsValid()
        && (Anchor.LivestockSpecies.IsEmpty() || Anchor.LivestockSpecies.HasTagExact(Kind.SpeciesTag));
}

void UMythicHabitatProcessor::Gather(UMythicLivingWorldSubsystem &Living, const UMythicPopulationCensusSubsystem &Census,
                                     const FMythicMassViewers &Viewers, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicHabitat_Gather);
    const auto &Grid = *Living.GetTerritoryGrid();
    const auto &Registry = *Living.GetPersistentNPCRegistry();
    const double Day = GetDefault<UMythicClockSettings>()->DayLengthSeconds;
    const uint32 WorldSeed = Grid.GetBiomeWorldSeed();
    Visited.Reset();
    Anchors.Reset();
    Pending.Reset();
    NextMember = 0;

    const auto GatherHome = [&](const FMythicCreatureSpeciesRow &Kind, FMythicCellCoord Cell,
                                const FMythicHomeDraw &Draw, const FMythicSpawnPoint *Anchor) {
        const int32 First = Pending.Num();
        FMythicHabitatSlot Slot;
        Slot.Kind = Kind.SpeciesTag;
        Slot.Cell = Cell;
        Slot.bAtAnchor = Anchor != nullptr;
        if (Anchor) Slot.Anchor = Anchor->WorldLocation;
        uint16 PackId = 0;
        for (int32 Index = 0; Index < Draw.Size; ++Index) {
            Slot.Member = static_cast<uint8>(Index);
            const auto *Member = Registry.FindHabitatMember(Slot);
            if (Member) {
                if (const uint16 *Live = Census.FindLivePack(Member->Id)) {
                    PackId = *Live;
                    continue;
                }
                if (Member->LostAt >= 0. && (!Draw.bAvailable || !Member->CanReplace(Now, Day * Kind.RecoveryDays))) continue;
            } else if (!Draw.bAvailable) {
                continue;
            }
            const uint32 Seed = FMythicNPCGenerator::HashStep(HashCombine(Draw.Seed, Index));
            Pending.Add({Slot, Seed, Anchor ? Anchor->LivestockRadius : 0.f});
        }
        if (Kind.bIsPackAnimal && Pending.Num() != First) {
            if (!PackId) PackId = Living.AllocateCreaturePackId();
            for (int32 Index = First; Index < Pending.Num(); ++Index) Pending[Index].PackId = PackId;
        }
    };

    const auto Stock = Living.GetDomesticCreatureSpecies();
    if (!Stock.IsEmpty()) {
        TArray<FMythicSpawnPoint> Farms;
        Living.CopyLivestockAnchors(Farms);
        for (const auto &Anchor : Farms) {
            bool bSeen = false;
            Anchors.Add(Anchor.WorldLocation, &bSeen);
            if (bSeen) continue;
            const uint32 Seed = HashCombine(WorldSeed, GetTypeHash(Anchor.WorldLocation));
            const auto *Default = Anchor.LivestockSpecies.IsEmpty() ? Stock[Seed % Stock.Num()] : nullptr;
            for (const auto *Kind : Stock) {
                if ((Default && Default != Kind) || !IsLivestockEligible(Anchor, *Kind)) continue;
                GatherHome(*Kind, Anchor.Cell, {HashCombine(Seed, Kind->SpeciesId), Kind->DomesticAnimalsPerAnchor, true}, &Anchor);
            }
        }
    }

    const auto *Hazard = GetWorld()->GetSubsystem<UMythicCorpseHazardSubsystem>();
    if (Hazard) Hazard->CollectCarrion(Grid, CarrionByCell);
    const double CellSize = Grid.GetCellSize();
    for (const auto &Viewer : Viewers.All()) {
        if (!Viewer.bTracksBody) continue;
        const auto Center = Grid.WorldToCell(Viewer.Location);
        const int32 Radius = FMath::CeilToInt(Viewer.PreparationDistance / CellSize);
        const double RangeSq = FMath::Square(Viewer.PreparationDistance);
        const int32 LastX = FMath::Min(Center.X + Radius, Grid.GetWidth() - 1);
        const int32 LastY = FMath::Min(Center.Y + Radius, Grid.GetHeight() - 1);
        for (int32 Y = FMath::Max(0, Center.Y - Radius); Y <= LastY; ++Y) {
            for (int32 X = FMath::Max(0, Center.X - Radius); X <= LastX; ++X) {
                const FMythicCellCoord Cell(X, Y);
                const FVector Home = Grid.CellToWorld(Cell);
                if (FVector::DistSquaredXY(Home, Viewer.Location) > RangeSq) continue;
                bool bSeen = false;
                Visited.Add(Cell, &bSeen);
                if (bSeen || Living.IsSettlementCell(Cell)) continue;
                const auto Kinds = Living.FindWildCreatureSpecies(Grid.GetBiomeAtCell(Cell));
                const float Carrion = Hazard ? CarrionByCell.FindRef(Cell) : 0.f;
                for (const auto *Kind : Kinds) {
                    const auto Draw = FMythicHomeDraw::ForCell(*Kind, Cell, WorldSeed, Carrion);
                    if (Draw.Size) GatherHome(*Kind, Cell, Draw, nullptr);
                }
            }
        }
    }
    TRACE_COUNTER_SET(MythicHabitatCells, Visited.Num());
}

void UMythicHabitatProcessor::Retire(UMythicLivingWorldSubsystem &Living, const FMythicMassViewers &Viewers,
                                     FMassExecutionContext &Context, int32 Budget) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicHabitat_Retire);
    const auto &Grid = *Living.GetTerritoryGrid();
    const double Margin = Grid.GetCellSize() * UMythicPopulationSettings::Get().BodyRetentionMarginCells;
    Members.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        if (Budget <= 0) return;
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Rows = Chunk.GetFragmentView<FMythicCreatureFragment>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities() && Budget > 0; ++Index) {
            const auto &Row = Rows[Index];
            const auto &Identity = Identities[Index];
            if (Row.bPlayerOwned || Living.HasHuskDemand(Chunk.GetEntity(Index))) continue;
            if (Row.IsDomestic()) {
                if (Anchors.Contains(Identity.SpawnOverridePos)) continue;
            } else if (Visited.Contains(Row.DenCell) ||
                       Viewers.NearestSquared(Grid.CellToWorld(Identity.Cell), Margin) < TNumericLimits<double>::Max()) {
                continue;
            }
            if (Living.AuthorizesLogicalEntityDestruction(Living.TryRetireEntityIdentity(Identity.GetEntityId()))) {
                Context.Defer().DestroyEntity(Chunk.GetEntity(Index));
                --Budget;
            }
        }
    });
}

void UMythicHabitatProcessor::Execute(FMassEntityManager &, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicHabitat_Execute);
    UWorld *World = GetWorld();
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    auto *Census = UWorld::GetSubsystem<UMythicPopulationCensusSubsystem>(World);
    if (!Census || !Living || !Living->IsSystemActive() || !Living->GetTerritoryGrid() || !Living->GetPersistentNPCRegistry()) return;
    if (SimulationRun != Living->GetSimulationRun()) {
        SimulationRun = Living->GetSimulationRun();
        Pending.Reset();
        NextMember = 0;
        LastRunTime = -1.;
    }
    const int32 Budget = UMythicPopulationSettings::Get().Ecology.HabitatWorkPerFrame;
    if (Budget <= 0) return;
    double Now;
    if (NextMember == Pending.Num()) {
        if (!UMythicClockSubsystem::TryStepCadence(World, GetDefault<UMythicClockSettings>()->HabitatCadenceId, LastRunTime, &Now)) return;
        const auto &Viewers = FMythicMassViewers::Read(*World);
        Gather(*Living, *Census, Viewers, Now);
        Retire(*Living, Viewers, Context, Budget);
    } else {
        const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Clock || Clock->IsPaused()) return;
        Now = Clock->GetWorldTime();
    }

    TArray<FMythicCreaturePedData> Batch;
    const int32 End = NextMember + FMath::Min(Budget, Pending.Num() - NextMember);
    Batch.Reserve(End - NextMember);
    for (; NextMember < End; ++NextMember) {
        FMythicCreaturePedData Ped;
        if (MythicPedFactory::PrepareSpawn(*Living, Pending[NextMember], Now, Ped)) Batch.Add(MoveTemp(Ped));
    }
    TRACE_COUNTER_SET(MythicHabitatPending, Pending.Num() - NextMember);
    TRACE_COUNTER_SET(MythicHabitatAdmitted, Batch.Num());
    if (Batch.IsEmpty()) return;
    Context.Defer().PushCommand<FMassDeferredCreateCommand>([Batch = MoveTemp(Batch)](FMassEntityManager &Manager) {
        MythicPedFactory::CreateCreatureEntities(Manager, Batch);
    });
}
