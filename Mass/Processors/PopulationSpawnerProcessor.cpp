
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Roles/RoleTypes.h"
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "GameFramework/PlayerController.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

namespace {
    EMythicSpawnPointPurpose PurposeForRole(const FGameplayTag &RoleTag) {
        if (RoleTag == TAG_NPC_ROLE_GUARD || RoleTag == TAG_NPC_ROLE_SOLDIER) {
            return EMythicSpawnPointPurpose::Guard;
        }
        if (RoleTag == TAG_NPC_ROLE_BANDIT) {
            return EMythicSpawnPointPurpose::Enemy;
        }
        return EMythicSpawnPointPurpose::Civilian;
    }

    const FMythicSpawnPoint *PickPointForCell(const FMythicSettlementData &Settlement, const FMythicCellCoord &Cell,
                                              EMythicSpawnPointPurpose Desired, uint32 NameHash) {
        if (Settlement.SpawnPoints.Num() == 0) {
            return nullptr;
        }

        for (int32 Pass = 0; Pass < 2; ++Pass) {
            const EMythicSpawnPointPurpose Want = (Pass == 0) ? Desired : EMythicSpawnPointPurpose::Any;
            int32 MatchCount = 0;
            for (const FMythicSpawnPoint &P : Settlement.SpawnPoints) {
                if (P.Cell == Cell && P.Purpose == Want) {
                    ++MatchCount;
                }
            }
            if (MatchCount == 0) {
                continue;
            }
            const int32 Target = static_cast<int32>(NameHash % static_cast<uint32>(MatchCount));
            int32 Seen = 0;
            for (const FMythicSpawnPoint &P : Settlement.SpawnPoints) {
                if (P.Cell == Cell && P.Purpose == Want) {
                    if (Seen == Target) {
                        return &P;
                    }
                    ++Seen;
                }
            }
        }
        return nullptr;
    }
}

UMythicPopulationSpawnerProcessor::UMythicPopulationSpawnerProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExistingNPCQuery.RegisterWithProcessor(*this);
}

void UMythicPopulationSpawnerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    ExistingNPCQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    ExistingNPCQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    ExistingNPCQuery.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
    ExistingNPCQuery.AddTagRequirement<FMythicEncounterEntityTag>(EMassFragmentPresence::None);
    ExistingNPCQuery.AddTagRequirement<FMythicTravelerTag>(EMassFragmentPresence::None);
}

void UMythicPopulationSpawnerProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulationSpawner_Execute);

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

    const UMythicPartySubsystem *PartySubsystem = World->GetSubsystem<UMythicPartySubsystem>();

    TimeSinceLastTick += Context.GetDeltaTimeSeconds();
    if (TimeSinceLastTick < Settings->PopulationSpawnIntervalSeconds) {
        return;
    }
    TimeSinceLastTick = 0.0f;

    UE_LOG(LogMythLivingWorld, Verbose, TEXT("PopulationSpawner: tick fired (interval %.1fs)"),
           Settings->PopulationSpawnIntervalSeconds);

    UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    UMythicSettlementRegistry *Registry = LWS->GetSettlementRegistry();
    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();

    if (!Grid || !Registry || !FactionDB) {
        return;
    }

    UMythicPersistentNPCRegistry *PersistentRegistry = LWS->GetPersistentNPCRegistry();
    if (!PersistentRegistry) {
        return;
    }

    const UMythicRoleDatabase *RoleDB = Settings->RoleDatabase.LoadSynchronous();

    TConstArrayView<FMythicArchetypeRow> ArchetypeCatalog;
    if (const UMythicArchetypeCatalog *Catalog = Settings->ArchetypeCatalog.LoadSynchronous()) {
        ArchetypeCatalog = Catalog->Archetypes;
    } else {
        ArchetypeCatalog = MythicArchetypeDefaults::GetCodeDefaultArchetypes();
    }

    float GameHour;
    const UMythicEnvironmentSubsystem *Env = GI->GetSubsystem<UMythicEnvironmentSubsystem>();
    if (Env && Env->GetEnvironmentController() != nullptr) {
        const FTimespan Timespan = Env->GetEnvironmentController()->GetTimespan();
        GameHour = Timespan.GetHours() + Timespan.GetMinutes() / 60.0f;
    } else {
        const float DayLengthSeconds = FMath::Max(1.0f, Settings->DayLengthSeconds);
        const float DayProgress = FMath::Fmod(static_cast<float>(World->GetTimeSeconds()), DayLengthSeconds) / DayLengthSeconds;
        GameHour = DayProgress * 24.0f;
    }
    const float DayFactor = 0.5f * (1.0f + FMath::Cos(2.0f * UE_PI * (GameHour - 12.0f) / 24.0f));

    const float MaxReserve = FMath::Max(1.0f, Settings->MaxReserve);

    const FGameplayTag HostileRoleTag =
        Settings->BanditRoleTag.IsValid() ? Settings->BanditRoleTag : TAG_NPC_ROLE_BANDIT;


    TSet<FMythicEntityId> ActiveIdentities;
    ExistingNPCQuery.ForEachEntityChunk(Context, [&ActiveIdentities, PersistentRegistry](FMassExecutionContext &Chunk) {
        for (const FMythicIdentityFragment &Identity : Chunk.GetFragmentView<FMythicIdentityFragment>()) {
            ActiveIdentities.Add(Identity.EntityId);
            PersistentRegistry->UpdateResidentCell(Identity.EntityId, Identity.Cell);
        }
    });

    struct FResidentProjection {
        FMythicIdentityFragment Identity;
        FMythicScheduleFragment Schedule;
    };

    TArray<int32> SettlementIds;
    LWS->CopyAllSettlementIds(SettlementIds);
    SettlementIds.Sort();

    int32 RosterBudget = FMath::Max(1, Settings->MaxSpawnsPerTick);
    int32 ProjectionBudget = RosterBudget;
    TArray<FResidentProjection> Projections;
    Projections.Reserve(ProjectionBudget);

    const int32 SettlementCount = SettlementIds.Num();
    const int32 StartOffset = SettlementCount > 0 ? NextSettlementOffset % SettlementCount : 0;
    for (int32 Offset = 0; Offset < SettlementCount && (RosterBudget > 0 || ProjectionBudget > 0); ++Offset) {
        const int32 SettlementIndex = (StartOffset + Offset) % SettlementCount;
        FMythicSettlementData Settlement;
        FMythicFactionData Faction;
        if (!LWS->CopySettlementById(SettlementIds[SettlementIndex], Settlement)
            || !FactionDB->GetFaction(Settlement.GoverningFaction, Faction)
            || Settlement.RasterizedCells.IsEmpty()) {
            continue;
        }

        const int32 Cells = Settlement.RasterizedCells.Num();
        const int32 Capacity = Faction.ControlledCellCount * Settings->PopulationPerCell;
        const int32 TargetDensity = ComputeTargetDensity(
            Settlement.MaxPopulationDensity, Settings->MaxEntitiesPerCell, Faction.Population, Capacity);
        const int32 TargetPopulation = FMath::Min(TargetDensity * Cells, Settings->MaxSettlementResidents);
        for (int32 CellIndex = 0; CellIndex < Cells && (RosterBudget > 0 || ProjectionBudget > 0); ++CellIndex) {
            const FMythicCellCoord Cell = Settlement.RasterizedCells[CellIndex];
            if (!Grid->IsValidCoord(Cell)) {
                continue;
            }

            // Spread the capped roster across the settlement instead of filling the first cells to capacity.
            const int32 Target = ((CellIndex + 1) * TargetPopulation / Cells) - (CellIndex * TargetPopulation / Cells);
            const int32 Missing = Target - PersistentRegistry->FindResidentsAtHome(Cell).Num();
            const int32 ToCreate = FMath::Clamp(Missing, 0, RosterBudget);
            for (int32 Index = 0; Index < ToCreate; ++Index) {
                --RosterBudget;
                FMythicIdentityFragment Identity;
                Identity.Cell = Cell;
                Identity.Faction = Settlement.GoverningFaction;
                if (!FMythicNPCGenerator::CreateGeneratedIdentity(*PersistentRegistry,
                        EMythicEntityIdentityProvenance::SettlementPopulation, Identity, Faction.Population > 50)) {
                    continue;
                }
                const uint32 Seed = Identity.NameSeed;
                FMythicArchetypeContext Archetype;
                Archetype.WealthNorm = FMath::Clamp(Faction.Reserves.Wealth / MaxReserve, 0.0f, 1.0f);
                Archetype.Military = FMath::Clamp(Faction.MilitaryStrength, 0.0f, 1.0f);
                Archetype.Economy = ResolveEconomy(Settlement.Economy, Faction.BaseProduction);
                Archetype.Biome = Grid->GetBiomeAtCell(Cell);
                Archetype.DayFactor = DayFactor;
                Archetype.FactionTag = Faction.FactionTag;

                const FMythicArchetypeRow *ChosenRow = nullptr;
                const FGameplayTag Role = DeriveArchetype(ArchetypeCatalog, Archetype, Seed, ChosenRow);
                FMythicResidentRecord Resident;
                Resident.Faction = Settlement.GoverningFaction;
                Resident.RoleTag = Settlement.bIsHostileCamp
                    ? HostileRoleTag : ApplyFactionGate(RoleDB, Role, Faction.FactionTag);
                Resident.HomeCell = Cell;
                Resident.LastCell = Cell;
                const FMythicCellCoord NearbyWork(
                    Cell.X + static_cast<int32>((Seed >> 4) % 3) - 1,
                    Cell.Y + static_cast<int32>((Seed >> 8) % 3) - 1);
                Resident.WorkCell = Settlement.RasterizedCells.Contains(NearbyWork) ? NearbyWork : Cell;
                Resident.Name = FMythicNPCGenerator::ReconstructNameFromHash(Seed, Resident.Faction.Index).ToString();
                Resident.VisualArchetype = Identity.VisualArchetype;
                Resident.DemographicFlags = Identity.DemographicFlags;
                if (!LWS->RegisterResident(Identity.EntityId, MoveTemp(Resident))) {
                    LWS->TryRetireEntityIdentity(Identity.EntityId);
                }
            }

            for (const FMythicEntityId &Id : PersistentRegistry->FindResidentsAtHome(Cell)) {
                if (ProjectionBudget <= 0) {
                    break;
                }
                if (ActiveIdentities.Contains(Id)) {
                    continue;
                }
                const FMythicResidentRecord *Resident = PersistentRegistry->FindResident(Id);
                const FMythicPersistentEntityIdentityRecord *Record = PersistentRegistry->FindIdentityRecord(Id);
                if (!Resident || !Record) {
                    continue;
                }

                FResidentProjection &Spawn = Projections.AddDefaulted_GetRef();
                Spawn.Identity.EntityId = Id;
                Spawn.Identity.NameSeed = Record->NameSeed;
                Spawn.Identity.Cell = Grid->IsValidCoord(Resident->LastCell) ? Resident->LastCell : Cell;
                Spawn.Identity.Faction = Resident->Faction;
                Spawn.Identity.RoleTag = Resident->RoleTag;
                Spawn.Identity.VisualArchetype = Resident->VisualArchetype;
                Spawn.Identity.DemographicFlags = Resident->DemographicFlags;
                Spawn.Schedule.HomeCell = Resident->HomeCell;
                Spawn.Schedule.WorkCell = Resident->WorkCell;
                if (const FMythicSpawnPoint *Point = PickPointForCell(
                        Settlement, Spawn.Identity.Cell, PurposeForRole(Resident->RoleTag), Record->NameSeed)) {
                    Spawn.Identity.SpawnOverridePos = Point->WorldLocation;
                    Spawn.Identity.bHasSpawnOverride = true;
                }
                ActiveIdentities.Add(Id);
                --ProjectionBudget;
            }
        }
    }
    NextSettlementOffset = StartOffset + 1;

    if (!Projections.IsEmpty()) {
        Context.Defer().PushCommand<FMassDeferredCreateCommand>(
            [Projections = MoveTemp(Projections)](FMassEntityManager &Manager) {
                const UScriptStruct *Composition[] = {
                    FMythicIdentityFragment::StaticStruct(),
                    FMythicScheduleFragment::StaticStruct(),
                    FMythicSignificanceFragment::StaticStruct(),
                    FMythicNPCTag::StaticStruct()
                };
                const FMassArchetypeHandle Archetype = Manager.CreateArchetype(MakeArrayView(Composition));
                TArray<FMassEntityHandle> Entities;
                Manager.BatchCreateEntities(Archetype, Projections.Num(), Entities);
                for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                    Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entities[Index]) = Projections[Index].Identity;
                    Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Entities[Index]) = Projections[Index].Schedule;
                }
            });
    }

    TArray<TPair<FVector, float>, TInlineAllocator<4>> ObserverRanges;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        const APlayerController *Controller = It->Get();
        if (const APawn *Pawn = Controller ? Controller->GetPawn() : nullptr) {
            const float RemovalDistance = MythicPlacement::GetPreparationDistance(*Pawn) + Grid->GetCellSize();
            ObserverRanges.Emplace(Pawn->GetActorLocation(), FMath::Square(RemovalDistance));
        }
    }
    int32 RemovalBudget = Settings->MaxDespawnsPerTick;
    ExistingNPCQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        const auto Significance = Chunk.GetFragmentView<FMythicSignificanceFragment>();
        for (int32 Index = 0; Index < Identities.Num() && RemovalBudget > 0; ++Index) {
            const FMythicIdentityFragment &Identity = Identities[Index];
            const FMythicEntityId &Id = Identity.EntityId;
            if (!PersistentRegistry->IsPermaDead(Id)) {
                if (PersistentRegistry->FindResident(Id) || Significance[Index].Tier != EMythicSignificanceTier::Tier0_Ambient) {
                    continue;
                }
                const FVector Position = Grid->CellToWorld(Identity.Cell);
                if (ObserverRanges.ContainsByPredicate([&Position](const auto &Range) {
                        return FVector::DistSquaredXY(Position, Range.Key) <= Range.Value;
                    })) {
                    continue;
                }
            }
            const FMassEntityHandle Entity = Chunk.GetEntity(Index);
            if (LWS->FindEmbodiedActor(Entity) || (PartySubsystem && PartySubsystem->IsCompanionEntity(Entity))) {
                continue;
            }
            if (!UMythicLivingWorldSubsystem::AuthorizesLogicalEntityDestruction(LWS->TryRetireEntityIdentity(Id))) {
                continue;
            }
            if (UMythicSocialGraph *SocialGraph = LWS->GetSocialGraph()) {
                TArray<FMassEntityHandle> Connections;
                SocialGraph->RemoveAllEdges(Entity, Connections);
            }
            Context.Defer().DestroyEntity(Entity);
            --RemovalBudget;
        }
    });
}

int32 UMythicPopulationSpawnerProcessor::ComputeTargetDensity(
    int32 SettlementMaxDensity,
    int32 SystemMaxPerCell,
    int32 FactionPopulation,
    int32 FactionCapacity) {
    const int32 EffectiveMax = FMath::Min(SettlementMaxDensity, SystemMaxPerCell);

    if (FactionCapacity <= 0) {
        return 0;
    }

    const float FillRatio = FMath::Clamp(static_cast<float>(FactionPopulation) / static_cast<float>(FactionCapacity), 0.0f, 1.0f);
    return FMath::CeilToInt(EffectiveMax * FillRatio);
}

EMythicSettlementEconomy UMythicPopulationSpawnerProcessor::ResolveEconomy(
    EMythicSettlementEconomy Authored,
    const FMythicResourceStock &FactionBaseProduction) {
    if (Authored != EMythicSettlementEconomy::Generic) {
        return Authored;
    }

    const float Food = FactionBaseProduction.Food;
    const float Materials = FactionBaseProduction.Materials;
    const float Arms = FactionBaseProduction.Arms;
    const float Wealth = FactionBaseProduction.Wealth;

    const float MaxVal = FMath::Max(FMath::Max(Food, Materials), FMath::Max(Arms, Wealth));
    if (MaxVal <= UE_KINDA_SMALL_NUMBER) {
        return EMythicSettlementEconomy::Generic;
    }

    if (Arms >= MaxVal) {
        return EMythicSettlementEconomy::Military;
    }
    if (Food >= MaxVal) {
        return EMythicSettlementEconomy::Farming;
    }
    if (Materials >= MaxVal) {
        return EMythicSettlementEconomy::Mining;
    }
    return EMythicSettlementEconomy::Trade;
}

FGameplayTag UMythicPopulationSpawnerProcessor::DeriveArchetype(
    TConstArrayView<FMythicArchetypeRow> Catalog,
    const FMythicArchetypeContext &Ctx,
    uint32 NameHash,
    const FMythicArchetypeRow *&OutChosen) {
    OutChosen = nullptr;

    const int32 EcoIdx = static_cast<int32>(Ctx.Economy);
    const int32 BiomeIdx = static_cast<int32>(Ctx.Biome);

    auto EffectiveWeight = [&Ctx, EcoIdx, BiomeIdx](const FMythicArchetypeRow &Row) -> float {
        if (!Row.RequiredFactionTags.IsEmpty()) {
            const FGameplayTagContainer FactionTagContainer(Ctx.FactionTag);
            if (!Row.RequiredFactionTags.HasAny(FactionTagContainer)) {
                return 0.0f;
            }
        }
        if (Ctx.bWildernessContext && (Row.bRequiresSettlement || !Row.bAllowedAlone)) {
            return 0.0f;
        }

        float W = FMath::Max(0.0f, Row.BaseWeight);
        if (W <= 0.0f) {
            return 0.0f;
        }

        W *= FMath::Lerp(1.0f, FMath::Max(0.0f, Row.WealthFavor), Ctx.WealthNorm);
        W *= FMath::Lerp(1.0f, FMath::Max(0.0f, Row.WealthDisfavor), 1.0f - Ctx.WealthNorm);

        {
            const float MF = FMath::Max(0.0f, Row.MilitaryFavor);
            W *= (MF > 1.0f) ? FMath::Lerp(1.0f / MF, MF, Ctx.Military)
                             : FMath::Lerp(1.0f, MF, Ctx.Military);
        }

        if (Row.EconomyWeights.IsValidIndex(EcoIdx)) {
            W *= FMath::Max(0.0f, Row.EconomyWeights[EcoIdx]);
        }
        if (Row.BiomeWeights.IsValidIndex(BiomeIdx)) {
            W *= FMath::Max(0.0f, Row.BiomeWeights[BiomeIdx]);
        }

        W *= FMath::Lerp(FMath::Max(0.0f, Row.NightWeight), FMath::Max(0.0f, Row.DayWeight),
                         FMath::Clamp(Ctx.DayFactor, 0.0f, 1.0f));

        return FMath::Max(0.0f, W);
    };

    float Total = 0.0f;
    for (const FMythicArchetypeRow &Row : Catalog) {
        Total += EffectiveWeight(Row);
    }

    if (Total <= UE_KINDA_SMALL_NUMBER) {
        return TAG_NPC_ROLE_CIVILIAN;
    }

    const uint32 Seed = HashCombine(NameHash, 0x41726368u);
    const float Roll = (static_cast<float>(Seed & 0xFFFFFFu) / 16777216.0f) * Total;

    float Cumulative = 0.0f;
    const FMythicArchetypeRow *Last = nullptr;
    for (const FMythicArchetypeRow &Row : Catalog) {
        const float W = EffectiveWeight(Row);
        if (W <= 0.0f) {
            continue;
        }
        Last = &Row;
        Cumulative += W;
        if (Roll < Cumulative) {
            OutChosen = &Row;
            return Row.RoleTag.IsValid() ? Row.RoleTag : TAG_NPC_ROLE_CIVILIAN;
        }
    }

    if (Last) {
        OutChosen = Last;
        return Last->RoleTag.IsValid() ? Last->RoleTag : TAG_NPC_ROLE_CIVILIAN;
    }
    return TAG_NPC_ROLE_CIVILIAN;
}

FGameplayTag UMythicPopulationSpawnerProcessor::ApplyFactionGate(
    const UMythicRoleDatabase *RoleDB,
    const FGameplayTag &DerivedRole,
    const FGameplayTag &FactionTag) {
    if (!RoleDB || !DerivedRole.IsValid()) {
        return DerivedRole;
    }

    const FMythicRoleDefinition *RoleDef = RoleDB->FindRole(DerivedRole);
    if (!RoleDef || RoleDef->RequiredFactionTags.IsEmpty()) {
        return DerivedRole;
    }

    const FGameplayTagContainer FactionTagContainer(FactionTag);
    if (!RoleDef->RequiredFactionTags.HasAny(FactionTagContainer)) {
        return TAG_NPC_ROLE_CIVILIAN;
    }

    return DerivedRole;
}
