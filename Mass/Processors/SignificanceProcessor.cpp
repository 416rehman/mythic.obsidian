
#include "Mass/Processors/SignificanceProcessor.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/PressureProcessor.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "Containers/MpscQueue.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "AI/Party/PartySubsystem.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicAIController.h"
#include "AbilitySystemComponent.h"
#include "GameFramework/Pawn.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/LivingWorldTypes.h"

TRACE_DECLARE_INT_COUNTER(MythicPromotionDemand, TEXT("Mythic/Population/QueuedPromotions"));

namespace {
bool IsInPreparationRange(const FVector& Location, const FMythicMassViewers& Observers, float ExtraDistance) {
    return Observers.NearestSquared(Location, ExtraDistance) < TNumericLimits<double>::Max();
}
}

UMythicSignificanceProcessor::UMythicSignificanceProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPressureProcessor::StaticClass()->GetFName());

    AllSignificanceQuery.RegisterWithProcessor(*this);
    HydratedCountQuery.RegisterWithProcessor(*this);
    DomesticFallbackQuery.RegisterWithProcessor(*this);
}

void UMythicSignificanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    AllSignificanceQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    AllSignificanceQuery.AddRequirement<FMythicPlacementFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    AllSignificanceQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    AllSignificanceQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    AllSignificanceQuery.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    AllSignificanceQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);

    HydratedCountQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    HydratedCountQuery.AddTagRequirement<FMythicDebugPedTag>(EMassFragmentPresence::None);
    HydratedCountQuery.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
    HydratedCountQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    HydratedCountQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    HydratedCountQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);

    DomesticFallbackQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    DomesticFallbackQuery.AddTagRequirement<FMythicDebugPedTag>(EMassFragmentPresence::None);
    DomesticFallbackQuery.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
    DomesticFallbackQuery.AddRequirement<FMythicPlacementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    DomesticFallbackQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    DomesticFallbackQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicSignificanceProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSignificance_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }


    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicPartySubsystem *PartySubsystem = World->GetSubsystem<UMythicPartySubsystem>();

    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Grid = LWS->GetTerritoryGrid();
    if (!Clock || !Grid) return;
    const auto &Observers = FMythicMassViewers::Read(*World);
    const auto &Policy = UMythicPopulationSettings::Get();
    const auto Limits = FMythicAdmissionLimits::Resolve(World->GetNetMode(), Observers);
    if (Limits.IntervalSeconds <= 0.) return;
    const double Now = Clock->GetWorldTime();
    const bool bGather = Now >= NextCensus || Now < LastTime || Demand.Num() != Observers.All().Num() + 1;
    LastTime = Now;
    if (!bGather && Promotions.IsEmpty()) return;

    const auto &SigPolicy = Policy.Significance;
    const float PromotionThreshold = SigPolicy.PromotionThreshold;
    const float DemotionThreshold = SigPolicy.DemotionThreshold;
    const float Hysteresis = SigPolicy.SignificanceHysteresisMargin;
    const float ProxWeight = SigPolicy.ProximityWeight;
    const float EventWeight = SigPolicy.EventCountWeight;
    const float EmotionWeight = SigPolicy.EmotionalIntensityWeight;
    const float SpawnRadius = Policy.Spawner.PopulationSpawnRadius;
    const float EventCountFullScore = SigPolicy.EventCountFullScore;
    const float EmotionalPressureFullScore = SigPolicy.EmotionalPressureFullScore;
    const bool bProxEmbodiment = SigPolicy.bProximityForcesEmbodiment;
#if WITH_GAMEPLAY_DEBUGGER
    const bool bHasWatches = FMythicLivingWorldDecisionHistory::HasWatches(*World);
#endif
    if (bGather) {
        NextCensus = Now + Limits.IntervalSeconds;
        if (auto* Population = LWS->GetDomesticPopulation(); Population && Population->HasSites()) {
            Context.Defer().PushCommand<FMassDeferredCreateCommand>([Weak = MakeWeakObjectPtr(Population)](FMassEntityManager& Manager) {
                if (auto* Active = Weak.Get()) {
                    TArray<FVector, TInlineAllocator<4>> Eyes;
                    for (const auto& Viewer : FMythicMassViewers::Read(*Manager.GetWorld()).All()) Eyes.Add(Viewer.Eye);
                    Active->UpdateSites(Manager, Eyes);
                }
            });
        }
        Demand.Reset();
        Demand.AddDefaulted(Observers.All().Num() + 1);
        Promotions.Reset();
        const auto *Decisions = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
        int32 DemotionBudget = Limits.Promotions;
        const auto PlayerCells = Observers.Cells(*Grid);

        FMythicSignificanceRescorePass Rescores(NextRescoreIndex, Limits.Rescores);
        AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
            const int32 NumEntities = ChunkContext.GetNumEntities();
            const int32 Start = Rescores.BeginChunk(NumEntities);
            if (Rescores.Remaining <= 0 || Start == NumEntities) {
                return;
            }
            const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
            auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();

            const bool bHasPsycho = ChunkContext.GetFragmentView<FMythicPsychodynamicFragment>().Num() > 0;
            const FMythicPsychodynamicFragment *PsychoData = nullptr;
            if (bHasPsycho) {
                PsychoData = ChunkContext.GetFragmentView<FMythicPsychodynamicFragment>().GetData();
            }

            for (int32 i = Start; i < NumEntities && Rescores.Remaining > 0; ++i) {
                FMythicSignificanceFragment &Sig = SignificanceView[i];

                if (!ShouldRescore(Sig.bDirty, Sig.Tier)) {
                    continue;
                }

                Rescores.Consume(i);

                const float ProximityScore = ComputeProximityScore(IdentityView[i].Cell, PlayerCells, SpawnRadius);

                const float EventScore = FMath::Min(1.0f, static_cast<float>(Sig.RelevantEventCount) / EventCountFullScore);

                float EmotionScore = 0.0f;
                if (bHasPsycho && PsychoData) {
                    float TotalPressure = 0.0f;
                    for (int32 c = 0; c < PressureChannelCount; ++c) {
                        TotalPressure += PsychoData[i].Pressure[c];
                    }
                    EmotionScore = FMath::Min(1.0f, TotalPressure / EmotionalPressureFullScore);
                }

                const float WeightedScore = FMath::Clamp(
                    ProxWeight * ProximityScore + EventWeight * EventScore + EmotionWeight * EmotionScore,
                    0.0f, 1.0f);

                Sig.Score = WeightedScore;
                Sig.bDirty = false;
            }
        });
        Rescores.Finish();

        int32 CognitiveActorCount = 0;
        int32 CreatureActiveCount = 0;
        int32 LivestockActiveCount = 0;
        int32 LocalLivestockActiveCount = 0;
        int32 LocalLivestockDemand = 0;
        TSet<FVector> LocalLivestockAnchors;
        TSet<FVector> RequestedLivestockAnchors;
        const UMythicPersistentNPCRegistry *CreatureRegistry = LWS->GetPersistentNPCRegistry();
        TStaticBitArray<256> SpeciesHasBodyClass;
        for (const auto &Pair : LWS->GetCreatureEmbodimentClasses()) {
            if (Pair.Value) {
                SpeciesHasBodyClass[Pair.Key] = true;
            }
        }

        HydratedCountQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
            const bool bCreatureChunk = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();
            const int32 NumEntities = ChunkContext.GetNumEntities();
            const auto SignificanceView = ChunkContext.GetFragmentView<FMythicSignificanceFragment>();
            const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
            const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
            for (int32 i = 0; i < NumEntities; ++i) {
                if (SignificanceView[i].Tier < EMythicSignificanceTier::Tier1_Reactive) {
                    continue;
                }
                const auto &Identity = Identities[i];
                const bool bLivestock = bCreatureChunk && Creatures.IsValidIndex(i) && Creatures[i].IsDomestic();
                const bool bLocalLivestock = bLivestock && Identity.bHasSpawnOverride && CreatureRegistry
                    && CreatureRegistry->ContainsEntityIdentity(Identity.GetEntityId())
                    && SpeciesHasBodyClass[Creatures[i].SpeciesId]
                    && IsInPreparationRange(Identity.SpawnOverridePos, Observers, 0.0f);
                const FVector Home = Identity.bHasSpawnOverride ? Identity.SpawnOverridePos : Grid->CellToWorld(Identity.Cell);
                int32 Viewer;
                Observers.NearestSquared(Home, Grid->GetCellSize(), &Viewer);
                auto &Player = Demand[Viewer + 1];
                if (bCreatureChunk) {
                    ++CreatureActiveCount;
                    ++Player.Species;
                } else {
                    ++CognitiveActorCount;
                    ++Player.Modular;
                }
                if (bLivestock) {
                    ++LivestockActiveCount;
                }
                if (bLocalLivestock) {
                    ++LocalLivestockActiveCount;
                    RequestedLivestockAnchors.Add(Identity.SpawnOverridePos);
                }
            }
        });

        auto CountDomesticLivestock = [&](const FMythicIdentityFragment &Identity, const FMythicCreatureFragment &Creature) {
            if (Creature.IsDomestic() && Identity.bHasSpawnOverride && CreatureRegistry
                && CreatureRegistry->ContainsEntityIdentity(Identity.GetEntityId())
                && SpeciesHasBodyClass[Creature.SpeciesId]
                && IsInPreparationRange(Identity.SpawnOverridePos, Observers, 0.0f)) {
                ++LocalLivestockDemand;
                LocalLivestockAnchors.Add(Identity.SpawnOverridePos);
            }
        };
        if (const UMythicPopulationCensusSubsystem *Census = World->GetSubsystem<UMythicPopulationCensusSubsystem>()) {
            for (const FMassEntityHandle Entity : Census->GetDomesticCreatures()) {
                if (!EntityManager.IsEntityValid(Entity)) {
                    continue;
                }
                const FMythicIdentityFragment *Identity = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
                const FMythicCreatureFragment *Creature = EntityManager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
                if (Identity && Creature) {
                    CountDomesticLivestock(*Identity, *Creature);
                }
            }
        } else {
            DomesticFallbackQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
                const int32 NumEntities = ChunkContext.GetNumEntities();
                const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
                const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
                for (int32 i = 0; i < NumEntities; ++i) {
                    CountDomesticLivestock(Identities[i], Creatures[i]);
                }
            });
        }

        const int32 MaxCognitiveActors = Limits.Minds;
        const int32 MaxEmbodiedActors = Limits.Modular;
        const bool bHumanoidClassConfigured = LWS->GetRoleBodyClass() != nullptr;
        const int32 MaxCreatureActors = Limits.Species;
        const int32 LivestockReserve = FMythicCreatureBodyBudget::ComputeLivestockReserve(
            MaxCreatureActors, LocalLivestockDemand, LocalLivestockAnchors.Num());
        const float RetentionMarginDistance = Policy.BodyRetentionMarginCells * Grid->GetCellSize();

        EmbodiedSnapshot.Reset();
        EmbodiedSnapshot.Reserve(LWS->GetEmbodiedActors().Num());
        for (const auto &Pair : LWS->GetEmbodiedActors()) {
            if (const AMythicNPCCharacter *Body = Pair.Value.Get()) {
                EmbodiedSnapshot.Add(Pair.Key, {Body->GetActorLocation(), HasActiveBodyUse(Body)});
            }
        }

        auto EvaluateEntity = [&](const FMassEntityHandle Entity, FMythicSignificanceFragment &Sig,
            const FMythicIdentityFragment &Identity, const FMythicCreatureFragment *Creature,
            bool bChunkIsCreature, bool bDebugPed, bool bAgentOnly, bool bBodyRequested, bool bDespawnRequested,
            TArray<FPromotion> &OutPromotions, TArray<FDemotionCandidate> &OutDemotions,
            FMythicWatchedDecision *Decision) {
            const FEmbodiedDecisionSnapshot *BodySnap = EmbodiedSnapshot.Find(Entity);
            const bool bLivestock = !bDebugPed && bChunkIsCreature && Creature && Creature->IsDomestic();
            const FVector Home = (bLivestock || bDebugPed) && Identity.bHasSpawnOverride
                ? Identity.SpawnOverridePos : Grid->CellToWorld(Identity.Cell);
            const bool bLocalLivestock = bLivestock && Identity.bHasSpawnOverride && IsInPreparationRange(Home, Observers, 0.0f);
            const FVector Location = BodySnap ? BodySnap->Location : Home;
            const float RetentionMargin = BodySnap ? RetentionMarginDistance : 0.0f;
            const bool bProximityAdmission = bProxEmbodiment || bDebugPed;
            int32 Viewer;
            const double Distance = Observers.NearestSquared(Location, RetentionMargin, &Viewer);
            const bool bSpatialDemand = bProximityAdmission && Viewer != INDEX_NONE;
            const bool bHasBodyClass = !bChunkIsCreature || (Creature && SpeciesHasBodyClass[Creature->SpeciesId]);
            Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::None;
            if (!bHasBodyClass && !BodySnap) {
                Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::NoBodyClass;
                Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::NoSpeciesBody;
                if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient) {
                    return;
                }
            }
            const bool bBodyDemand = !bAgentOnly && bHasBodyClass && (!bDebugPed || Identity.bHasSpawnOverride)
                && (bSpatialDemand || QualifiesForPromotion(Sig.Score, SigPolicy.Tier2PromotionThreshold, 0.0f));
            const float Score = bSpatialDemand ? 1.0f : Sig.Score;
            const bool bMayHydrate = Sig.Tier == EMythicSignificanceTier::Tier0_Ambient
                && QualifiesForPromotion(Score, PromotionThreshold, Hysteresis);
            const bool bMayRequestBody = Sig.Tier == EMythicSignificanceTier::Tier1_Reactive
                && bBodyDemand && !bBodyRequested && !bDespawnRequested;

            if (!BodySnap && bHasBodyClass) {
                if (!bChunkIsCreature && !bHumanoidClassConfigured) {
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::NoBodyClass;
                }
                else if (bMayHydrate || bMayRequestBody) {
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::PromotionBudget;
                }
                else if (!bBodyDemand) {
                    Sig.BodyPromotionBlocker = bProximityAdmission && !bSpatialDemand
                        ? EMythicBodyAdmissionBlocker::NoViewerInRange : EMythicBodyAdmissionBlocker::WaitingForScore;
                }
                else if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient && !bMayHydrate) {
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::WaitingForScore;
                }
            }
            if (bMayHydrate || bMayRequestBody) {
                const bool bSlot = Decisions && Decisions->GetEngagements().Holds(Identity.GetEntityId());
                OutPromotions.Add({Entity, Identity.GetEntityId(), {Distance, Viewer, bSlot}, bMayHydrate,
                    bBodyDemand && !bBodyRequested, bSpatialDemand, bChunkIsCreature, bDebugPed,
                    bLivestock, bLocalLivestock});
            }
            else if (Sig.Tier == EMythicSignificanceTier::Tier1_Reactive
                && QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)
                && !bBodyRequested && !bDespawnRequested) {
                OutDemotions.Add({Entity, Identity.GetEntityId(), Viewer, Score, bChunkIsCreature, bDebugPed, bLivestock, bLocalLivestock, false});
            }
            else if (Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive
                && QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)
                && !bDespawnRequested && !(BodySnap && BodySnap->bActiveBodyUse)) {
                OutDemotions.Add({Entity, Identity.GetEntityId(), Viewer, Score, bChunkIsCreature, bDebugPed, bLivestock, bLocalLivestock, true});
            }
#if WITH_GAMEPLAY_DEBUGGER
            else if (Decision && Decision->History && Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                Decision->EffectiveScore = Score;
                Decision->Threshold = DemotionThreshold - Hysteresis;
                if (bDespawnRequested) {
                    Decision->Reason = TEXT("Waiting for queued body release");
                } else if (!QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)) {
                    Decision->Reason = bSpatialDemand ? TEXT("Observer in retention range keeps the body active")
                        : TEXT("Significance remains above the release threshold");
                } else {
                    Decision->Reason = TEXT("Body release deferred by active use or companion state");
                }
            }
#endif
        };

        DemotionCandidates.Reset();
        bool bRunParallel = true;
#if WITH_GAMEPLAY_DEBUGGER
        bRunParallel = !bHasWatches;
#endif
        if (bRunParallel) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicSignificance_DecisionParallel);
            struct FChunkDecisionBatch {
                TArray<FPromotion> ChunkPromotions;
                TArray<FDemotionCandidate> ChunkDemotions;
            };
            TMpscQueue<FChunkDecisionBatch> BatchQueue;
            AllSignificanceQuery.ParallelForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
                const int32 NumEntities = ChunkContext.GetNumEntities();
                auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();
                const bool bChunkIsCreature = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();
                const bool bDebugPed = ChunkContext.DoesArchetypeHaveTag<FMythicDebugPedTag>();
                const bool bAgentOnly = ChunkContext.DoesArchetypeHaveTag<FMythicEncounterEntityTag>()
                    || !ChunkContext.GetFragmentView<FMythicPlacementFragment>().IsEmpty();
                const bool bBodyRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>();
                const bool bDespawnRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>();
                const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
                const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
                TArray<FPromotion> LocalPromotions;
                TArray<FDemotionCandidate> LocalDemotions;
                for (int32 i = 0; i < NumEntities; ++i) {
                    const FMythicCreatureFragment *Creature = Creatures.IsValidIndex(i) ? &Creatures[i] : nullptr;
                    EvaluateEntity(ChunkContext.GetEntity(i), SignificanceView[i], Identities[i], Creature,
                        bChunkIsCreature, bDebugPed, bAgentOnly, bBodyRequested, bDespawnRequested, LocalPromotions, LocalDemotions, nullptr);
                }
                if (!LocalPromotions.IsEmpty() || !LocalDemotions.IsEmpty()) {
                    FChunkDecisionBatch ChunkBatch{MoveTemp(LocalPromotions), MoveTemp(LocalDemotions)};
                    BatchQueue.Enqueue(MoveTemp(ChunkBatch));
                }
            });
            FChunkDecisionBatch Batch;
            while (BatchQueue.Dequeue(Batch)) {
                Promotions.Append(MoveTemp(Batch.ChunkPromotions));
                DemotionCandidates.Append(MoveTemp(Batch.ChunkDemotions));
            }
        }
#if WITH_GAMEPLAY_DEBUGGER
        else {
            AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
                const int32 NumEntities = ChunkContext.GetNumEntities();
                auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();
                const bool bChunkIsCreature = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();
                const bool bDebugPed = ChunkContext.DoesArchetypeHaveTag<FMythicDebugPedTag>();
                const bool bAgentOnly = ChunkContext.DoesArchetypeHaveTag<FMythicEncounterEntityTag>()
                    || !ChunkContext.GetFragmentView<FMythicPlacementFragment>().IsEmpty();
                const bool bBodyRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>();
                const bool bDespawnRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>();
                const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
                const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
                for (int32 i = 0; i < NumEntities; ++i) {
                    FMythicSignificanceFragment &Sig = SignificanceView[i];
                    FMythicWatchedDecision Decision(FMythicLivingWorldDecisionHistory::Find(*World, Identities[i].GetEntityId()),
                        FMythicWatchedDecision::ESystem::Significance, Sig, TEXT("Evaluated tier and body demand"));
                    const FMythicCreatureFragment *Creature = Creatures.IsValidIndex(i) ? &Creatures[i] : nullptr;
                    EvaluateEntity(ChunkContext.GetEntity(i), Sig, Identities[i], Creature,
                        bChunkIsCreature, bDebugPed, bAgentOnly, bBodyRequested, bDespawnRequested, Promotions, DemotionCandidates, &Decision);
                }
            });
        }
#endif

        if (!DemotionCandidates.IsEmpty()) {
            DemotionCandidates.Sort([](const FDemotionCandidate &A, const FDemotionCandidate &B) {
                if (A.Identity.GetAuthorityGuid() != B.Identity.GetAuthorityGuid()) {
                    return A.Identity.GetAuthorityGuid() < B.Identity.GetAuthorityGuid();
                }
                return A.Entity.Index < B.Entity.Index;
            });
            for (const FDemotionCandidate &Candidate : DemotionCandidates) {
                FMythicSignificanceFragment &Sig = EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Candidate.Entity);
#if WITH_GAMEPLAY_DEBUGGER
                FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Candidate.Identity) : nullptr,
                    FMythicWatchedDecision::ESystem::Significance, Sig, TEXT("Evaluated tier and body demand"));
#endif
                if (PartySubsystem && PartySubsystem->IsCompanionEntity(Candidate.Entity)) {
#if WITH_GAMEPLAY_DEBUGGER
                    if (Decision.History && Candidate.bTier2) {
                        Decision.EffectiveScore = Candidate.Score;
                        Decision.Threshold = DemotionThreshold - Hysteresis;
                        Decision.Reason = TEXT("Party membership retains this companion");
                    }
#endif
                    continue;
                }
                if (DemotionBudget <= 0) {
#if WITH_GAMEPLAY_DEBUGGER
                    if (Decision.History && Candidate.bTier2) {
                        Decision.EffectiveScore = Candidate.Score;
                        Decision.Threshold = DemotionThreshold - Hysteresis;
                        Decision.Reason = TEXT("Body release deferred by this frame's demotion budget");
                    }
#endif
                    continue;
                }
                --DemotionBudget;
                if (!Candidate.bTier2) {
                    if (!Candidate.bDebugPed) {
                        --(Candidate.bChunkIsCreature ? CreatureActiveCount : CognitiveActorCount);
                        auto &Player = Demand[Candidate.Viewer + 1];
                        int32 &Count = Candidate.bChunkIsCreature ? Player.Species : Player.Modular;
                        if (Count > 0) --Count;
                    }
                    if (Candidate.bLivestock) {
                        --LivestockActiveCount;
                        if (Candidate.bLocalLivestock) {
                            --LocalLivestockActiveCount;
                        }
                    }

                    if (!Candidate.bChunkIsCreature) {
                        Context.Defer().PushCommand<FMassCommandRemoveElements<
                            FMythicHydratedTag, FMythicPsychodynamicFragment, FMythicPersonalityFragment, FMythicSocialFragment>>(
                            Candidate.Entity);
                    } else {
                        Context.Defer().RemoveTag<FMythicHydratedTag>(Candidate.Entity);
                    }

                    Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
                    Sig.ClearEvents();
#if WITH_GAMEPLAY_DEBUGGER
                    Decision.Reason = TEXT("Effective significance fell to demotion threshold; releasing hydration");
                    Decision.EffectiveScore = Candidate.Score;
                    Decision.Threshold = DemotionThreshold - Hysteresis;
                    if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Candidate.Entity, false);
#endif
                    UE_LOG(LogMythLivingWorld, Verbose, TEXT("Significance: Demoted entity to Tier0_Ambient (score=%.2f, cognitive=%d/%d)"),
                           Sig.Score, CognitiveActorCount, MaxCognitiveActors);
                } else {
                    Context.Defer().PushCommand<FMassCommandAddElements<
                        FMythicBodyReleaseFragment, FMythicActorDespawnRequestTag>>(Candidate.Entity);
#if WITH_GAMEPLAY_DEBUGGER
                    Decision.Reason = TEXT("Requested body release at demotion cutoff");
                    Decision.EffectiveScore = Candidate.Score;
                    Decision.Threshold = DemotionThreshold - Hysteresis;
#endif
                }
            }
        }
        Promotions.Sort([](const FPromotion &A, const FPromotion &B) {
            if (A.Rank < B.Rank) return true;
            if (B.Rank < A.Rank) return false;
            return A.Identity.GetAuthorityGuid() < B.Identity.GetAuthorityGuid();
        });
        // Count prospective grants before issuing any deferred composition changes.
        int32 Kept = 0;
        for (const auto &Op : Promotions) {
            if (Op.bHydrate && !Op.bDebug) {
                auto &Player = Demand[Op.Rank.Viewer + 1];
                const auto &Identity = EntityManager.GetFragmentDataChecked<FMythicIdentityFragment>(Op.Entity);
                const int32 People = MaxCognitiveActors + (Op.bRequest ? MaxEmbodiedActors : 0);
                const int32 Local = Policy.MindsPerPlayer + (Op.bRequest ? Policy.ModularBodiesPerPlayer : 0);
                const bool bFarm = Op.bLocalLivestock && !RequestedLivestockAnchors.Contains(Identity.SpawnOverridePos)
                    && RequestedLivestockAnchors.Num() < MaxCreatureActors;
                const bool bSpeciesFull = Op.bLivestock
                    ? CreatureActiveCount >= MaxCreatureActors && !bFarm && !(Op.bLocalLivestock && LocalLivestockActiveCount < LivestockReserve)
                    : CreatureActiveCount >= MaxCreatureActors || CreatureActiveCount - LivestockActiveCount >= MaxCreatureActors - LivestockReserve;
                const bool bLimited = Op.bSpecies
                    ? bSpeciesFull || (Player.Species >= Policy.SpeciesBodiesPerPlayer && !bFarm)
                    : CognitiveActorCount >= People || Player.Modular >= Local;
                if (bLimited) {
                    EntityManager.GetFragmentDataChecked<FMythicSignificanceFragment>(Op.Entity).BodyPromotionBlocker =
                        EMythicBodyAdmissionBlocker::HydratedBudget;
                    continue;
                }
                ++(Op.bSpecies ? CreatureActiveCount : CognitiveActorCount);
                ++(Op.bSpecies ? Player.Species : Player.Modular);
                if (Op.bLivestock) {
                    ++LivestockActiveCount;
                    if (Op.bLocalLivestock) {
                        ++LocalLivestockActiveCount;
                        RequestedLivestockAnchors.Add(Identity.SpawnOverridePos);
                    }
                }
            } else if (Op.bDebug && !Op.bRequest) {
                continue;
            }
            Promotions[Kept++] = Op;
        }
        Promotions.SetNum(Kept, EAllowShrinking::No);
    }

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_DrainPromotions);
    for (auto &Player : Demand) Player.Promotions = 0;
    int32 Remaining = Limits.Promotions;
    int32 Waiting = 0;
    for (const auto &Op : Promotions) {
        auto &Used = Demand[Op.Rank.Viewer + 1].Promotions;
        if (Remaining <= 0 || Used >= Policy.PromotionsPerPlayer) {
            Promotions[Waiting++] = Op;
            continue;
        }
        const FMassEntityHandle Entity = Op.Entity;
        if (!EntityManager.IsEntityValid(Entity) || EntityManager.DoesEntityHaveElement<FMythicDeadTag>(Entity)
            || EntityManager.DoesEntityHaveElement<FMythicActorDespawnRequestTag>(Entity)
            || EntityManager.DoesEntityHaveElement<FMythicActorSpawnRequestTag>(Entity)) continue;
        const auto *Id = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
        auto *State = EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(Entity);
        if (!Id || Id->GetEntityId() != Op.Identity || !State || State->Tier != (Op.bHydrate
            ? EMythicSignificanceTier::Tier0_Ambient : EMythicSignificanceTier::Tier1_Reactive)) continue;
        const auto &Identity = *Id;
        auto &Sig = *State;
        if (Op.bSpatial) {
            const FVector Home = (Op.bLivestock || Op.bDebug) && Identity.bHasSpawnOverride
                ? Identity.SpawnOverridePos : Grid->CellToWorld(Identity.Cell);
            int32 CurrentViewer;
            Observers.NearestSquared(Home, 0.f, &CurrentViewer);
            if (CurrentViewer == INDEX_NONE || CurrentViewer != Op.Rank.Viewer) continue;
        }
        --Remaining;
        ++Used;
        Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::None;
#if WITH_GAMEPLAY_DEBUGGER
        FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Identity.GetEntityId()) : nullptr,
            FMythicWatchedDecision::ESystem::Significance, Sig, TEXT("Admitted ranked promotion"));
#endif
        if (Op.bHydrate) {
            if (!Op.bSpecies) {
                UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
                FMythicFactionData FData;
                const bool bHasFaction = FactionDB && Identity.GetFaction().IsValid() && FactionDB->GetFaction(Identity.GetFaction(), FData);
                const FMythicPersonalityFragment GenPersonality = (bHasFaction || Op.bDebug)
                    ? FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), FData.Ideology, LWS->GetRoleCatalog().Find(Identity.GetRoleTag()))
                    : FMythicPersonalityFragment();

                Context.Defer().PushCommand<FMassCommandAddFragmentInstances<
                    FMythicPsychodynamicFragment, FMythicPersonalityFragment, FMythicSocialFragment, FMythicHydratedTag>>(
                    Entity,
                    FMythicPsychodynamicFragment(),
                    GenPersonality,
                    FMythicSocialFragment(),
                    FMythicHydratedTag());

                if (bHasFaction && !Op.bDebug) {
                    LWS->ReportLeaderCandidate(
                        Identity.GetFaction(),
                        Identity.GetEntityId(),
                        Sig.Score);
                }
            } else {
                Context.Defer().AddTag<FMythicHydratedTag>(Entity);
            }
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = Op.bSpatial ? TEXT("Observer in preparation range supplied proximity override")
                                              : TEXT("Weighted significance reached hydration threshold");
            Decision.EffectiveScore = Op.bSpatial ? 1.f : Sig.Score;
            Decision.Threshold = PromotionThreshold + Hysteresis;
            if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Entity, true);
#endif

            Sig.Tier = EMythicSignificanceTier::Tier1_Reactive;
        }
        if (Op.bRequest) {
            Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::Requested;
            Sig.BodyAdmissionBlocker = EMythicBodyAdmissionBlocker::None;
            Context.Defer().AddTag<FMythicActorSpawnRequestTag>(Entity);
        }
    }
    Promotions.SetNum(Waiting, EAllowShrinking::No);
    TRACE_COUNTER_SET(MythicPromotionDemand, Waiting);
}

float UMythicSignificanceProcessor::ComputeProximityScore(const FMythicCellCoord &EntityCell, TConstArrayView<FMythicCellCoord> PlayerCells, float SpawnRadius) {
    float ProximityScore = 0.0f;
    const float SafeRadius = FMath::Max(SpawnRadius, 1.0f);
    for (const FMythicCellCoord &PlayerCell : PlayerCells) {
        const float CellDist = static_cast<float>(
            FMath::Abs(EntityCell.X - PlayerCell.X) + FMath::Abs(EntityCell.Y - PlayerCell.Y));
        ProximityScore = FMath::Max(ProximityScore, FMath::Max(0.0f, 1.0f - (CellDist / SafeRadius)));
    }
    return ProximityScore;
}

bool UMythicSignificanceProcessor::QualifiesForPromotion(float Score, float Threshold, float Hysteresis) {
    return Score >= Threshold + Hysteresis;
}

bool UMythicSignificanceProcessor::QualifiesForDemotion(float Score, float Threshold, float Hysteresis) {
    return Score <= Threshold - Hysteresis;
}

bool UMythicSignificanceProcessor::HasActiveBodyUse(const AMythicNPCCharacter* Body) {
    if (!Body) return false;
    const auto* AI = Cast<AMythicAIController>(Body->GetController());
    const auto* ASC = Body->GetAbilitySystemComponent();
    return Body->IsPlayerControlled() || IsValid(Body->GetEngagedTarget())
        || (AI && IsValid(AI->GetCurrentHostileTarget())) || (ASC && ASC->GetAnimatingAbility());
}

bool UMythicSignificanceProcessor::ShouldRescore(bool bDirty, EMythicSignificanceTier Tier) {
    return bDirty || Tier != EMythicSignificanceTier::Tier0_Ambient;
}
