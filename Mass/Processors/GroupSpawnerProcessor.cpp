
#include "Mass/Processors/GroupSpawnerProcessor.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/Processors/PopulationSpawnerProcessor.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Groups/GroupTypes.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

namespace {
    constexpr uint32 GroupChanceSalt = 0x47727043u;
    constexpr uint32 GroupPickSalt = 0x47727050u;
    constexpr uint32 GroupIdSalt = 0x47727000u;
}

UMythicGroupSpawnerProcessor::UMythicGroupSpawnerProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    QueryBasedPruning = EMassQueryBasedPruning::Never;

    ExecutionOrder.ExecuteAfter.Add(UMythicPopulationSpawnerProcessor::StaticClass()->GetFName());

    ExistingGroupQuery.RegisterWithProcessor(*this);
}

void UMythicGroupSpawnerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    ExistingGroupQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    ExistingGroupQuery.AddRequirement<FMythicGroupFragment>(EMassFragmentAccess::ReadOnly);
    ExistingGroupQuery.AddTagRequirement<FMythicGroupMemberTag>(EMassFragmentPresence::All);
}

void UMythicGroupSpawnerProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicGroupSpawner_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    if (!ClockSettings || !UMythicClockSubsystem::TryStepCadence(
            World, ClockSettings->GroupSpawnerCadenceId, LastRunTime)) {
        return;
    }

    const auto &Pop = UMythicPopulationSettings::Get();
    const auto &Spawner = Pop.GroupSpawner;
    if (Spawner.MaxGroupSpawnsPerTick <= 0 || Spawner.MaxGroupMemberSpawnsPerTick <= 0) {
        return;
    }

    UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
    const auto *Registry = LWS->GetSettlementRegistry();
    if (!Grid || !FactionDB || !Registry) {
        return;
    }
    const UMythicSettlementRegistry::FReadScope Towns(*Registry);
    const UMythicFactionDatabase::FReadScope Factions(*FactionDB);

    UMythicPersistentNPCRegistry *PersistentRegistry = LWS->GetPersistentNPCRegistry();
    if (!PersistentRegistry) {
        return;
    }

    const auto &TemplatesArr = LWS->GetRoleCatalog().Groups;
    if (TemplatesArr.IsEmpty()) {
        return;
    }

    const auto PlayerCells = FMythicMassViewers::Read(*World).Cells(*Grid);
    if (PlayerCells.IsEmpty()) {
        return;
    }

    const UMythicPopulationCensusSubsystem *Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>();

    TSet<uint32> ActiveGroupIds;
    ExistingGroupQuery.ForEachEntityChunk(Context, [&ActiveGroupIds](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto GroupView = ChunkContext.GetFragmentView<FMythicGroupFragment>();
        for (int32 i = 0; i < NumEntities; ++i) {
            if (GroupView[i].GroupId != 0) {
                ActiveGroupIds.Add(GroupView[i].GroupId);
            }
        }
    });
    int32 ActiveGroupCount = ActiveGroupIds.Num();

    const float SpawnRadiusSq = FMath::Square(Spawner.GroupSpawnRadius);
    const int32 SpawnRadiusCells = FMath::CeilToInt(Spawner.GroupSpawnRadius);

    int32 GroupBudget = Spawner.MaxGroupSpawnsPerTick;
    int32 MemberBudget = Spawner.MaxGroupMemberSpawnsPerTick;
    const int32 PerCellCap = FMath::Max(0, Pop.Spawner.MaxEntitiesPerCell);

    struct FMythicGroupMemberSpawnData {
        FMythicHumanoidPedData Ped;
        FMythicGroupFragment Group;
    };

    MythicPedFactory::FRoleBatch Draws[MaxGroupMembers];
    TArray<FMythicGroupMemberSpawnData> SpawnData;
    struct FMythicGroupSpan {
        int32 Start;
        int32 Count;
        EMythicSocialRelation Relation;
        float EdgeStrength;
    };
    TArray<FMythicGroupSpan> GroupSpans;

    TSet<FMythicCellCoord> ConsideredCells;
    for (const FMythicCellCoord &PlayerCell : PlayerCells) {
        for (int32 DY = -SpawnRadiusCells; DY <= SpawnRadiusCells && GroupBudget > 0 && MemberBudget > 0; ++DY) {
            for (int32 DX = -SpawnRadiusCells; DX <= SpawnRadiusCells && GroupBudget > 0 && MemberBudget > 0; ++DX) {
                if ((DX * DX + DY * DY) > SpawnRadiusSq) {
                    continue;
                }
                if (ActiveGroupCount >= Spawner.MaxActiveGroups) {
                    DY = SpawnRadiusCells + 1;
                    break;
                }

                const FMythicCellCoord CandidateCell(PlayerCell.X + DX, PlayerCell.Y + DY);
                if (!Grid->IsValidCoord(CandidateCell)) {
                    continue;
                }

                if (ConsideredCells.Contains(CandidateCell)) {
                    continue;
                }
                ConsideredCells.Add(CandidateCell);

                const auto *Town = Registry->GetSettlementAtCell(CandidateCell);
                if (!Town || Town->bIsHostileCamp) {
                    continue;
                }
                const auto &Settlement = *Town;
                const auto *Governor = Factions.Find(Settlement.GoverningFaction);
                if (!Governor || !Governor->bAlive || Governor->Status != EMythicFactionStatus::Active) {
                    continue;
                }
                const auto &FactionData = *Governor;

                const uint32 ChanceSeed = FMythicNPCGenerator::GenerateNameHash(
                    Settlement.GoverningFaction.Index, CandidateCell, static_cast<int32>(GroupChanceSalt));
                const float ChanceRoll = static_cast<float>(ChanceSeed & 0xFFFFFFu) / 16777216.0f;
                if (ChanceRoll >= Spawner.GroupSpawnChancePerCell) {
                    continue;
                }

                const EMythicSettlementEconomy EffEconomy =
                    MythicPedFactory::ResolveEconomy(Settlement.Economy, FactionData.BaseProduction);

                const uint32 PickSeed = FMythicNPCGenerator::GenerateNameHash(
                    Settlement.GoverningFaction.Index, CandidateCell, static_cast<int32>(GroupPickSalt));
                int32 TemplateIndex = INDEX_NONE;
                if (!PickTemplateIndex(TemplatesArr, EffEconomy, FactionData, PickSeed, TemplateIndex)) {
                    continue;
                }
                const FMythicGroupTemplate &Template = TemplatesArr[TemplateIndex];

                const int32 CurrentCount = Census ? Census->GetNpcCountAtCell(CandidateCell) : 0;
                const int32 CellHeadroom = FMath::Max(0, PerCellCap - CurrentCount);
                const int32 Slots = FMath::Min(MaxGroupMembers, FMath::Min(CellHeadroom, MemberBudget));
                int32 SpareSlots = Slots;
                for (const auto &Spec : Template.Members) SpareSlots -= Spec.MinCount;
                if (SpareSlots < 0) continue;

                // Resolve every distinct role before issuing an identity, so a rejected leader cannot leave an escort.
                FMythicPedSpawnRequest Request;
                Request.Purpose = EMythicPedPurpose::Group;
                Request.SourceFaction = Settlement.GoverningFaction;
                Request.Cell = CandidateCell;
                Request.SettlementEconomy = Settlement.Economy;
                TArray<int32, TInlineAllocator<MaxGroupMembers>> Members;
                int32 NumDraws = 0;
                for (const auto &Spec : Template.Members) {
                    int32 DrawIndex = 0;
                    while (DrawIndex < NumDraws && Draws[DrawIndex].RequestedRole != Spec.RoleTag) {
                        ++DrawIndex;
                    }
                    if (DrawIndex == NumDraws) {
                        Request.Role = Spec.RoleTag;
                        if (!MythicPedFactory::Resolve(*LWS, Request, Draws[DrawIndex])) {
                            Members.Reset();
                            break;
                        }
                        ++NumDraws;
                    }
                    const uint32 CountSeed = FMythicNPCGenerator::GenerateNameHash(
                        Settlement.GoverningFaction.Index, CandidateCell, TemplateIndex * 31 + Members.Num());
                    const int32 Count = FMath::Min(RollMemberCount(Spec, CountSeed), Spec.MinCount + SpareSlots);
                    SpareSlots -= Count - Spec.MinCount;
                    for (int32 Index = 0; Index < Count; ++Index) {
                        Members.Add(DrawIndex);
                    }
                }
                if (Members.Num() < 2) continue;

                const int32 LeaderSerial = PersistentRegistry->AllocateNameSeedSerial();
                const uint32 GroupId = HashCombine(GetTypeHash(CandidateCell),
                                                   HashCombine(GroupIdSalt, static_cast<uint32>(LeaderSerial)));
                const int32 SpanStart = SpawnData.Num();
                for (int32 Index = 0; Index < Members.Num(); ++Index) {
                    const auto &Draw = Draws[Members[Index]];
                    Request.Role = Draw.RequestedRole;
                    const int32 Serial = Index == 0 ? LeaderSerial : PersistentRegistry->AllocateNameSeedSerial();
                    Request.Seed = static_cast<int32>(FMythicNPCGenerator::GenerateNameHash(
                        Settlement.GoverningFaction.Index, CandidateCell, Serial));
                    FMythicGroupMemberSpawnData Data;
                    if (!MythicPedFactory::PrepareSpawn(*LWS, Request, Draw, Data.Ped)) break;
                    Data.Group.ActivityTag = Template.GroupTag;
                    Data.Group.GroupId = GroupId;
                    Data.Group.bIsLeader = Index == 0;
                    SpawnData.Add(MoveTemp(Data));
                }

                const int32 SpawnedThisGroup = SpawnData.Num() - SpanStart;
                if (SpawnedThisGroup != Members.Num()) {
                    for (int32 Index = SpanStart; Index < SpawnData.Num(); ++Index) {
                        LWS->TryRetireEntityIdentity(SpawnData[Index].Ped.Identity.GetEntityId());
                    }
                    SpawnData.SetNum(SpanStart, EAllowShrinking::No);
                    continue;
                }

                GroupSpans.Add({SpanStart, SpawnedThisGroup, Template.IntraRelation, Template.IntraEdgeStrength});

                MemberBudget -= SpawnedThisGroup;
                --GroupBudget;
                ++ActiveGroupCount;
            }
        }
    }

    if (SpawnData.IsEmpty()) {
        return;
    }

    const double WorldTime = UMythicClockSubsystem::Now(*World);
    Context.Defer().PushCommand<FMassDeferredCreateCommand>(
        [SpawnData = MoveTemp(SpawnData), GroupSpans = MoveTemp(GroupSpans), LWS, WorldTime](FMassEntityManager &Manager) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicGroupSpawner_DeferredCreate);

            const auto Spawned = MythicPedFactory::CreateEntities(Manager, EMythicNpcTemplate::Group, SpawnData.Num(),
                [&](TConstArrayView<FMassEntityHandle> Entities) {
                    for (int32 Index = 0; Index < Entities.Num(); ++Index) {
                        const auto &Data = SpawnData[Index];
                        const auto Entity = Entities[Index];
                        Data.Ped.Initialize(Manager, Entity);
                        Manager.GetFragmentDataChecked<FMythicGroupFragment>(Entity) = Data.Group;
                    }
                });
            if (Spawned.IsEmpty()) {
                for (const auto &Data : SpawnData) LWS->TryRetireEntityIdentity(Data.Ped.Identity.GetEntityId());
                return;
            }
            UMythicSocialGraph *SocialGraph = LWS->GetSocialGraph();
            if (!SocialGraph) return;
            for (const FMythicGroupSpan &Span : GroupSpans) {
                const int32 End = Span.Start + Span.Count;
                const bool bSubordinate = Span.Relation == EMythicSocialRelation::Subordinate;
                for (int32 From = Span.Start; From < End; ++From) {
                    if (bSubordinate && SpawnData[From].Group.bIsLeader) {
                        continue;
                    }
                    for (int32 To = Span.Start; To < End; ++To) {
                        if (From == To || (bSubordinate && !SpawnData[To].Group.bIsLeader)) {
                            continue;
                        }
                        SocialGraph->AddOrStrengthenEdge(Spawned[From], Spawned[To], Span.Relation,
                            Span.EdgeStrength, WorldTime, SpawnData[To].Ped.Identity.GetFaction());
                    }
                }
            }
        });
}


bool UMythicGroupSpawnerProcessor::TemplateEligible(const FMythicGroupTemplate &Template,
                                                    const FMythicFactionData &Faction,
                                                    EMythicSettlementEconomy EffEconomy) {
    if (Template.RelativeWeight <= 0.0f || Template.Members.Num() == 0) {
        return false;
    }
    if (Faction.MilitaryStrength < Template.MinFactionMilitaryStrength) {
        return false;
    }
    if (Faction.Population < Template.MinFactionPopulation) {
        return false;
    }
    if (Faction.Reserves.Wealth < Template.MinReserveWealth) {
        return false;
    }
    if (Template.AllowedEconomies.Num() > 0 && !Template.AllowedEconomies.Contains(EffEconomy)) {
        return false;
    }
    return true;
}

bool UMythicGroupSpawnerProcessor::PickTemplateIndex(const TArray<FMythicGroupTemplate> &Templates,
                                                     EMythicSettlementEconomy EffEconomy,
                                                     const FMythicFactionData &Faction, uint32 Seed,
                                                     int32 &OutIndex) {
    float Total = 0.0f;
    for (const FMythicGroupTemplate &T : Templates) {
        if (TemplateEligible(T, Faction, EffEconomy)) {
            Total += FMath::Max(0.0f, T.RelativeWeight);
        }
    }
    if (Total <= UE_KINDA_SMALL_NUMBER) {
        return false;
    }

    const float Roll = (static_cast<float>(Seed & 0xFFFFFFu) / 16777216.0f) * Total;

    float Cumulative = 0.0f;
    int32 LastEligible = INDEX_NONE;
    for (int32 i = 0; i < Templates.Num(); ++i) {
        const FMythicGroupTemplate &T = Templates[i];
        if (!TemplateEligible(T, Faction, EffEconomy)) {
            continue;
        }
        const float W = FMath::Max(0.0f, T.RelativeWeight);
        if (W <= 0.0f) {
            continue;
        }
        LastEligible = i;
        Cumulative += W;
        if (Roll < Cumulative) {
            OutIndex = i;
            return true;
        }
    }

    if (LastEligible != INDEX_NONE) {
        OutIndex = LastEligible;
        return true;
    }
    return false;
}

int32 UMythicGroupSpawnerProcessor::RollMemberCount(const FMythicGroupMemberSpec &Spec, uint32 Seed) {
    const int32 Min = FMath::Max(1, Spec.MinCount);
    const int32 Max = FMath::Max(Min, Spec.MaxCount);
    if (Max == Min) {
        return Min;
    }
    const uint32 Mixed = HashCombine(Seed, GetTypeHash(Spec.RoleTag));
    const int32 Range = (Max - Min) + 1;
    return Min + static_cast<int32>(Mixed % static_cast<uint32>(Range));
}
