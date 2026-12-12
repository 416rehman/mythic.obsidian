
#include "Mass/Processors/CreatureSpawnerProcessor.h"
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "ProfilingDebugging/CountersTrace.h"

TRACE_DECLARE_INT_COUNTER(MythicWildlifeCells, TEXT("Mythic/Creatures/WildlifeCellsChecked"));
TRACE_DECLARE_INT_COUNTER(MythicWildlifeScheduled, TEXT("Mythic/Creatures/WildlifeScheduled"));
TRACE_DECLARE_INT_COUNTER(MythicLivestockAnchors, TEXT("Mythic/Creatures/LivestockAnchors"));
TRACE_DECLARE_INT_COUNTER(MythicLivestockScheduled, TEXT("Mythic/Creatures/LivestockScheduled"));

namespace {
struct FMythicLivestockCount {
    int32 Count = 0;
    uint16 PackId = 0;
};

struct FMythicWildCellPopulation {
    int32 Count = 0;
    TArray<FMythicWildSpeciesCount, TInlineAllocator<4>> Species;

    void Add(uint8 SpeciesId) {
        ++Count;
        if (FMythicWildSpeciesCount *Entry = Species.FindByPredicate([SpeciesId](const FMythicWildSpeciesCount &Value) {
                return Value.SpeciesId == SpeciesId;
            })) {
            ++Entry->Count;
        } else {
            Species.Add({SpeciesId, 1});
        }
    }
};
}

UMythicCreatureSpawnerProcessor::UMythicCreatureSpawnerProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExecutionOrder.ExecuteAfter.Add(UMythicTerritoryPatrolSpawnerProcessor::StaticClass()->GetFName());

    ExistingCreatureQuery.RegisterWithProcessor(*this);
}

void UMythicCreatureSpawnerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    ExistingCreatureQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    ExistingCreatureQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly);
    ExistingCreatureQuery.AddRequirement<FMythicBodyReleaseFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    ExistingCreatureQuery.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
}

int32 UMythicCreatureSpawnerProcessor::ComputeCreatureTargetDensity(int32 MaxCreaturesPerBiomeCell, float DensityScale, int32 SystemCap) {
    if (MaxCreaturesPerBiomeCell <= 0 || DensityScale <= 0.0f) {
        return 0;
    }
    const int32 Scaled = FMath::RoundToInt(static_cast<float>(MaxCreaturesPerBiomeCell) * DensityScale);
    return FMath::Clamp(Scaled, 0, FMath::Max(0, SystemCap));
}

bool UMythicCreatureSpawnerProcessor::IsLivestockSpeciesEligible(const FMythicSpawnPoint &Anchor,
                                                                const FMythicCreatureSpeciesRow &Species) {
    return Anchor.Purpose == EMythicSpawnPointPurpose::Livestock && Species.Habitat == EMythicCreatureHabitat::Domestic
        && Species.DomesticAnimalsPerAnchor > 0 && Species.SpeciesTag.IsValid()
        && (Anchor.LivestockSpecies.IsEmpty() || Anchor.LivestockSpecies.HasTagExact(Species.SpeciesTag));
}

const FMythicCreatureSpeciesRow *UMythicCreatureSpawnerProcessor::PickWildSpecies(
    TConstArrayView<const FMythicCreatureSpeciesRow *> Eligible, TConstArrayView<FMythicWildSpeciesCount> Population,
    float Carrion, const FRandomStream &Stream) {
    const uint8 OnlyPresentSpecies = Population.Num() == 1 ? Population[0].SpeciesId : 0;
    TArray<TPair<const FMythicCreatureSpeciesRow *, float>, TInlineAllocator<8>> Choices;
    float TotalWeight = 0.0f;
    float UnrepresentedWeight = 0.0f;
    for (const FMythicCreatureSpeciesRow *Row : Eligible) {
        if (Row->SpawnWeight <= 0.0f) {
            continue;
        }
        const FMythicWildSpeciesCount *Local = Population.FindByPredicate([Row](const FMythicWildSpeciesCount &Entry) {
            return Entry.SpeciesId == Row->SpeciesId;
        });
        const float CarrionWeight = Row->bIsScavenger ? 1.0f + FMath::Max(0.0f, Carrion) : 1.0f;
        const float Weight = Row->SpawnWeight * CarrionWeight / (1.0f + (Local ? Local->Count : 0));
        Choices.Emplace(Row, Weight);
        TotalWeight += Weight;
        if (!Local) {
            UnrepresentedWeight += Weight;
        }
    }
    const bool bSeekSecondSpecies = OnlyPresentSpecies != 0 && UnrepresentedWeight > 0.0f;
    float Roll = Stream.FRandRange(0.0f, bSeekSecondSpecies ? UnrepresentedWeight : TotalWeight);
    const FMythicCreatureSpeciesRow *Last = nullptr;
    for (const auto &Choice : Choices) {
        if (bSeekSecondSpecies && Choice.Key->SpeciesId == OnlyPresentSpecies) {
            continue;
        }
        Last = Choice.Key;
        Roll -= Choice.Value;
        if (Roll <= 0.0f) {
            return Choice.Key;
        }
    }
    return Last;
}

void UMythicCreatureSpawnerProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureSpawner_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    UGameInstance *GI = World->GetGameInstance();
    if (!GI) {
        return;
    }
    UMythicLivingWorldSubsystem *LWS = GI->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }
    const UMythicLivingWorldSettings *Settings = LWS->GetSettings();
    if (!Settings) {
        return;
    }

    TimeSinceLastTick += Context.GetDeltaTimeSeconds();
    if (TimeSinceLastTick < Settings->CreatureSpawnIntervalSeconds) {
        return;
    }
    TimeSinceLastTick = 0.0f;

    UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    UMythicPersistentNPCRegistry *PersistentRegistry = LWS->GetPersistentNPCRegistry();
    if (!Grid || !PersistentRegistry) {
        return;
    }

    TArray<FMythicCellCoord, TInlineAllocator<4>> PlayerCells;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        if (const APlayerController *PC = It->Get()) {
            if (const APawn *Pawn = PC->GetPawn()) {
                PlayerCells.AddUnique(Grid->WorldToCell(Pawn->GetActorLocation()));
            }
        }
    }
    const auto DomesticSpecies = LWS->GetDomesticCreatureSpecies();
    if (PlayerCells.IsEmpty() && DomesticSpecies.IsEmpty()) {
        return;
    }

    TMap<FMythicCellCoord, FMythicWildCellPopulation> WildPopulations;
    TMap<FVector, TMap<uint8, FMythicLivestockCount>> LivestockCounts;
    ExistingCreatureQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        if (ChunkContext.DoesArchetypeHaveTag<FMythicDebugPedTag>()) {
            return;
        }
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
        for (int32 i = 0; i < NumEntities; ++i) {
            if (PersistentRegistry->IsPermaDead(IdentityView[i].EntityId)) {
                continue;
            }
            const FMythicCreatureFragment &Creature = Creatures[i];
            if (Creature.IsDomestic()) {
                FMythicLivestockCount &Stock = LivestockCounts.FindOrAdd(IdentityView[i].SpawnOverridePos).FindOrAdd(Creature.SpeciesId);
                ++Stock.Count;
                Stock.PackId = Creature.PackId;
            } else {
                WildPopulations.FindOrAdd(IdentityView[i].Cell).Add(Creature.SpeciesId);
            }
        }
    });

    const float SpawnRadius = Settings->CreatureSpawnRadius;
    const float SpawnRadiusSq = FMath::Square(SpawnRadius);
    const int32 SpawnRadiusCells = FMath::CeilToInt(SpawnRadius);
    int32 SpawnBudget = FMath::Max(0, Settings->MaxCreatureSpawnsPerTick);
    TArray<FMythicCreaturePedData> SpawnDataArray;
    SpawnDataArray.Reserve(SpawnBudget);

    const auto QueueCreature = [&](const FMythicCreatureSpeciesRow &Species, FMythicCellCoord Cell, uint16 PackId,
                                   const FMythicSpawnPoint *LivestockAnchor) {
        FMythicPedSpawnRequest Request;
        Request.Purpose = EMythicPedPurpose::Ecology;
        Request.Species = Species.SpeciesTag;
        Request.Cell = Cell;
        Request.PackId = PackId;
        const uint32 Hash = HashCombine(GetTypeHash(Cell), static_cast<uint32>(Species.SpeciesId));
        Request.Seed = static_cast<int32>(FMythicNPCGenerator::HashStep(HashCombine(Hash, ++SpawnCounter)));
        if (LivestockAnchor) {
            Request.Location = LivestockAnchor->WorldLocation;
            Request.LivestockRadius = LivestockAnchor->LivestockRadius;
        }
        FMythicCreaturePedData Data;
        if (!MythicPedFactory::PrepareSpawn(*LWS, Request, Data)) return false;
        SpawnDataArray.Add(MoveTemp(Data));
        return true;
    };

    TSet<FMythicCellCoord> LivestockCells;
    TSet<FVector> ActiveLivestockAnchors;
    int32 LivestockAnchorCount = 0;
    if (!DomesticSpecies.IsEmpty()) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureSpawner_Livestock);
        TArray<FMythicSpawnPoint> Anchors;
        LWS->CopyLivestockAnchors(Anchors);
        LivestockAnchorCount = Anchors.Num();
        for (const FMythicSpawnPoint &Anchor : Anchors) {
            LivestockCells.Add(Anchor.Cell);
            ActiveLivestockAnchors.Add(Anchor.WorldLocation);
        }

        const int32 Start = Anchors.IsEmpty() ? 0 : NextLivestockAnchor % Anchors.Num();
        int32 LivestockBudget = PlayerCells.IsEmpty() ? SpawnBudget : FMath::DivideAndRoundUp(SpawnBudget, 2);
        for (int32 Offset = 0; Offset < Anchors.Num() && LivestockBudget > 0; ++Offset) {
            const FMythicSpawnPoint &Anchor = Anchors[(Start + Offset) % Anchors.Num()];
            auto &Counts = LivestockCounts.FindOrAdd(Anchor.WorldLocation);
            int32 RemainingCapacity = Settings->MaxEntitiesPerCell;
            for (const auto &SpeciesCount : Counts) {
                RemainingCapacity -= SpeciesCount.Value.Count;
            }

            const uint32 UnspecifiedChoice = GetTypeHash(Anchor.WorldLocation) % DomesticSpecies.Num();
            for (int32 SpeciesIndex = 0; SpeciesIndex < DomesticSpecies.Num() && LivestockBudget > 0 && RemainingCapacity > 0;
                 ++SpeciesIndex) {
                const FMythicCreatureSpeciesRow &Species = *DomesticSpecies[SpeciesIndex];
                if (!IsLivestockSpeciesEligible(Anchor, Species)
                    || (Anchor.LivestockSpecies.IsEmpty() && SpeciesIndex != static_cast<int32>(UnspecifiedChoice))) {
                    continue;
                }
                FMythicLivestockCount &Stock = Counts.FindOrAdd(Species.SpeciesId);
                const int32 Requested = FMath::Min3(static_cast<int32>(Species.DomesticAnimalsPerAnchor) - Stock.Count,
                    LivestockBudget, RemainingCapacity);
                if (Requested > 0 && Stock.PackId == 0 && Species.bIsPackAnimal) {
                    Stock.PackId = LWS->AllocateCreaturePackId();
                }
                for (int32 Index = 0; Index < Requested; ++Index) {
                    --LivestockBudget;
                    --SpawnBudget;
                    if (QueueCreature(Species, Anchor.Cell, Stock.PackId, &Anchor)) {
                        ++Stock.Count;
                        --RemainingCapacity;
                    }
                }
            }
        }
        NextLivestockAnchor = Anchors.IsEmpty() ? 0 : (Start + 1) % Anchors.Num();
    }
    const int32 LivestockScheduled = SpawnDataArray.Num();
    if (LivestockScheduled > 0) {
        UE_LOG(LogMythLivingWorld, Verbose, TEXT("Livestock roster scheduled %d logical animals across %d registered farm anchors."),
            LivestockScheduled, LivestockAnchorCount);
    }
    TRACE_COUNTER_SET(MythicLivestockAnchors, LivestockAnchorCount);
    TRACE_COUNTER_SET(MythicLivestockScheduled, LivestockScheduled);

    const UMythicCorpseHazardSubsystem *CarrionHazard = World->GetSubsystem<UMythicCorpseHazardSubsystem>();
    if (CarrionHazard && CarrionHazard->GetRegisteredCorpseCount() <= 0) {
        CarrionHazard = nullptr;
    }
    const float CarrionQueryRadius = Grid->GetCellSize();

    TSet<FMythicCellCoord> ConsideredCells;
    {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureSpawner_Wildlife);
    for (const FMythicCellCoord &PlayerCell : PlayerCells) {
        for (int32 DY = -SpawnRadiusCells; DY <= SpawnRadiusCells && SpawnBudget > 0; ++DY) {
            for (int32 DX = -SpawnRadiusCells; DX <= SpawnRadiusCells && SpawnBudget > 0; ++DX) {
                if ((DX * DX + DY * DY) > SpawnRadiusSq) {
                    continue;
                }

                const FMythicCellCoord Cell(PlayerCell.X + DX, PlayerCell.Y + DY);
                if (!Grid->IsValidCoord(Cell) || LivestockCells.Contains(Cell)) {
                    continue;
                }

                if (ConsideredCells.Contains(Cell)) {
                    continue;
                }
                ConsideredCells.Add(Cell);

                if (LWS->IsSettlementCell(Cell)) {
                    continue;
                }
                const FMythicTerritoryCell TC = Grid->GetCell(Cell);
                if (TC.DominantFaction.IsValid()) {
                    continue;
                }

                const EMythicBiome Biome = Grid->GetBiomeAtCell(Cell);
                const auto Eligible = LWS->FindWildCreatureSpecies(Biome);
                if (Eligible.IsEmpty()) {
                    continue;
                }

                const int32 TargetCount = ComputeCreatureTargetDensity(
                    Settings->MaxCreaturesPerBiomeCell, Settings->CreatureSpawnDensityScale, Settings->MaxEntitiesPerCell);
                const FMythicWildCellPopulation *Population = WildPopulations.Find(Cell);
                const int32 CurrentCount = Population ? Population->Count : 0;

                float Carrion = 0.0f;
                if (CarrionHazard) {
                    Carrion = CarrionHazard->GetTotalCarrionAttractivenessNear(Grid->CellToWorld(Cell), CarrionQueryRadius);
                }
                const int32 CarrionBonus = (Carrion > 0.0f)
                    ? FMath::Clamp(FMath::RoundToInt(Carrion), 0, FMath::Max(0, Settings->MaxEntitiesPerCell - TargetCount))
                    : 0;

                const int32 Deficit = (TargetCount + CarrionBonus) - CurrentCount;
                if (Deficit <= 0) {
                    continue;
                }

                const uint32 CellSeed = HashCombine(GetTypeHash(Cell), HashCombine(0x53706563u, ++WildlifeRefillSequence));
                FRandomStream Stream(static_cast<int32>(CellSeed));

                const TConstArrayView<FMythicWildSpeciesCount> Existing = Population
                    ? MakeArrayView(Population->Species) : TConstArrayView<FMythicWildSpeciesCount>();
                const FMythicCreatureSpeciesRow *Picked = PickWildSpecies(Eligible, Existing, Carrion, Stream);
                if (!Picked) {
                    continue;
                }

                const bool bPack = Picked->bIsPackAnimal;
                uint16 PackId = 0;
                int32 DesiredMembers = 1;
                if (bPack) {
                    const int32 MinPack = FMath::Max<int32>(1, Picked->MinPackSize);
                    const int32 MaxPack = FMath::Max<int32>(MinPack, Picked->MaxPackSize);
                    DesiredMembers = Stream.RandRange(MinPack, MaxPack);
                    PackId = LWS->AllocateCreaturePackId();
                }

                const bool bLeaveRoomForSecondSpecies = CurrentCount == 0 && Deficit > 1
                    && Eligible.ContainsByPredicate([Picked](const FMythicCreatureSpeciesRow *Row) {
                        return Row != Picked && Row->SpawnWeight > 0.0f;
                    });
                const int32 Available = Deficit - (bLeaveRoomForSecondSpecies ? 1 : 0);
                const int32 ToSpawn = FMath::Min3(Available, DesiredMembers, SpawnBudget);
                for (int32 SpawnIdx = 0; SpawnIdx < ToSpawn; ++SpawnIdx) {
                    QueueCreature(*Picked, Cell, PackId, nullptr);
                }
                SpawnBudget -= ToSpawn;
            }
        }
    }
    }
    TRACE_COUNTER_SET(MythicWildlifeCells, ConsideredCells.Num());
    TRACE_COUNTER_SET(MythicWildlifeScheduled, SpawnDataArray.Num() - LivestockScheduled);

    if (SpawnDataArray.Num() > 0) {
        Context.Defer().PushCommand<FMassDeferredCreateCommand>([SpawnDataArray = MoveTemp(SpawnDataArray)](FMassEntityManager &Manager) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicCreatureSpawner_DeferredSpawn);
            MythicPedFactory::CreateCreatureEntities(Manager, SpawnDataArray);
        });
    }

    const float DespawnRadiusSq = FMath::Square(Settings->CreatureDespawnDistance);
    int32 DespawnBudget = Settings->MaxCreatureSpawnsPerTick;

    ExistingCreatureQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        if (DespawnBudget <= 0) {
            return;
        }
        const bool bDebugPeds = ChunkContext.DoesArchetypeHaveTag<FMythicDebugPedTag>();
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();

        for (int32 i = 0; i < NumEntities && DespawnBudget > 0; ++i) {
            const bool bDomestic = !bDebugPeds && Creatures[i].IsDomestic();
            const bool bDead = PersistentRegistry->IsPermaDead(IdentityView[i].EntityId);
            const bool bStillAtFarm = bDomestic && ActiveLivestockAnchors.Contains(IdentityView[i].SpawnOverridePos);
            if (!bDead && (bStillAtFarm || (!bDomestic && PlayerCells.IsEmpty()))) {
                continue;
            }
            const FMythicCellCoord &EntityCell = IdentityView[i].Cell;

            bool bNearPlayer = false;
            for (const FMythicCellCoord &PlayerCell : PlayerCells) {
                const float DistSq = static_cast<float>(
                    FMath::Square(EntityCell.X - PlayerCell.X) + FMath::Square(EntityCell.Y - PlayerCell.Y));
                if (DistSq <= DespawnRadiusSq) {
                    bNearPlayer = true;
                    break;
                }
            }

            if (bDead || bDomestic || !bNearPlayer) {
                const FMassEntityHandle DespawnEntity = ChunkContext.GetEntity(i);
                if (LWS->FindEmbodiedActor(DespawnEntity)) {
                    auto Releases = ChunkContext.GetMutableFragmentView<FMythicBodyReleaseFragment>();
                    if (Releases.IsValidIndex(i)) {
                        Releases[i].bPopulationRemoval = true;
                    } else {
                        FMythicBodyReleaseFragment Release;
                        Release.bPopulationRemoval = true;
                        Context.Defer().PushCommand<FMassCommandAddFragmentInstances<FMythicBodyReleaseFragment>>(DespawnEntity, MoveTemp(Release));
                    }
                    Context.Defer().AddTag<FMythicActorDespawnRequestTag>(DespawnEntity);
                    --DespawnBudget;
                    continue;
                }
                const EMythicEntityRetirementResult Retirement =
                    LWS->TryRetireEntityIdentity(IdentityView[i].EntityId);
                if (!UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(
                        Retirement)) {
                    continue;
                }
                Context.Defer().DestroyEntity(DespawnEntity);
                --DespawnBudget;
            }
        }
    });
}
