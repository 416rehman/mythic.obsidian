
#include "Mass/Processors/SignificanceProcessor.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Replication/MythicMassViewers.h"
#include "Mass/Processors/PressureProcessor.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "MassCommonFragments.h"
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
#include "AI/Party/PartySubsystem.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"

TRACE_DECLARE_INT_COUNTER(MythicPromotionDemand, TEXT("Mythic/Population/QueuedPromotions"));
TRACE_DECLARE_INT_COUNTER(MythicDemotionDemand, TEXT("Mythic/Population/QueuedDemotions"));

UMythicSignificanceProcessor::UMythicSignificanceProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPressureProcessor::StaticClass()->GetFName());

    AllSignificanceQuery.RegisterWithProcessor(*this);
}

void UMythicSignificanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    AllSignificanceQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    AllSignificanceQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    AllSignificanceQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    AllSignificanceQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    AllSignificanceQuery.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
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

    const auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Grid = LWS->GetTerritoryGrid();
    if (!Clock || !Grid) return;
    const auto &Observers = FMythicMassViewers::Read(*World);
    const auto &Policy = UMythicPopulationSettings::Get();
    const auto Limits = FMythicAdmissionLimits::Resolve(World->GetNetMode(), Observers);
    if (Limits.IntervalSeconds <= 0.) return;
    const double Now = Clock->GetWorldTime();
    const bool bGather = Now >= NextCensus || Now < LastTime || PromotionsByViewer.Num() != Observers.All().Num() + 1;
    LastTime = Now;
    if (!bGather && !Waiting && DemotionCandidates.IsEmpty()) return;

    const auto &SigPolicy = Policy.Significance;
    const float PromotionThreshold = SigPolicy.PromotionThreshold;
    const float DemotionThreshold = SigPolicy.DemotionThreshold;
    const float Hysteresis = SigPolicy.SignificanceHysteresisMargin;
    const auto* Decisions = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const auto PlayerCells = Observers.Cells(*Grid);
    const auto Rescore = [&](FMythicSignificanceFragment& State, const FMythicIdentityFragment& Identity,
                             const FMythicPsychodynamicFragment* Mind) {
        const float Proximity = ComputeProximityScore(Identity.Cell, PlayerCells, Policy.Spawner.PopulationSpawnRadius);
        const float Events = FMath::Min(1.f, static_cast<float>(State.RelevantEventCount) / SigPolicy.EventCountFullScore);
        float Pressure = 0.f;
        if (Mind) {
            for (int32 Channel = 0; Channel < PressureChannelCount; ++Channel) Pressure += Mind->Pressure[Channel];
        }
        const float Emotion = FMath::Min(1.f, Pressure / SigPolicy.EmotionalPressureFullScore);
        State.Score = FMath::Clamp(SigPolicy.ProximityWeight * Proximity + SigPolicy.EventCountWeight * Events
            + SigPolicy.EmotionalIntensityWeight * Emotion, 0.f, 1.f);
        State.bDirty = false;
    };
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
        PromotionsByViewer.SetNum(Observers.All().Num() + 1, EAllowShrinking::No);
        NextViewer %= PromotionsByViewer.Num();
        for (auto& Queue : PromotionsByViewer) Queue.Reset();
        Waiting = 0;

        struct FDecisions {
            TArray<FPromotion> Promotions;
            TArray<FDemotionCandidate> Demotions;
        };
        TMpscQueue<FDecisions> Results;
        AllSignificanceQuery.ParallelForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
            const bool bScheduled = Chunk.DoesArchetypeHaveElement<FMythicScheduleFragment>();
            const bool bDebug = Chunk.DoesArchetypeHaveTag<FMythicDebugNpcTag>();
            const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
            auto States = Chunk.GetMutableFragmentView<FMythicSignificanceFragment>();
            const auto Minds = Chunk.GetFragmentView<FMythicPsychodynamicFragment>();
            const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
            FDecisions Batch;
            for (int32 Index = 0; Index < Identities.Num(); ++Index) {
                const auto& Identity = Identities[Index];
                auto& State = States[Index];
                if (ShouldRescore(State.bDirty, State.Tier)) {
                    Rescore(State, Identity, Minds.IsEmpty() ? nullptr : &Minds[Index]);
                }
                const auto* Transform = Transforms.IsEmpty() ? nullptr : &Transforms[Index];
                int32 Viewer;
                const double Distance = Observers.NearestSquared(Identity.GetSimulatedPosition(*Grid, Transform), 0., &Viewer);
                const bool bSpatial = (SigPolicy.bHydrateNearbyNpcs || bDebug) && Viewer != INDEX_NONE;
                const float Score = bSpatial ? 1.f : State.Score;
                if (State.Tier == EMythicSignificanceTier::Tier0_Ambient) {
                    if (!QualifiesForPromotion(Score, PromotionThreshold, Hysteresis)) continue;
                    const bool bEngaged = Decisions && Decisions->GetEngagements().Holds(Identity.GetEntityId());
                    Batch.Promotions.Add({Chunk.GetEntity(Index), Identity.GetEntityId(), {Distance, Viewer, bEngaged}, bSpatial, bScheduled, bDebug});
                } else if (QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)) {
                    Batch.Demotions.Add({Chunk.GetEntity(Index), Identity.GetEntityId()});
                }
            }
            if (!Batch.Promotions.IsEmpty() || !Batch.Demotions.IsEmpty()) Results.Enqueue(MoveTemp(Batch));
        });

        DemotionCandidates.Reset();
        FDecisions Batch;
        while (Results.Dequeue(Batch)) {
            Waiting += Batch.Promotions.Num();
            for (auto& Op : Batch.Promotions) PromotionsByViewer[Op.Rank.Viewer + 1].Add(MoveTemp(Op));
            DemotionCandidates.Append(MoveTemp(Batch.Demotions));
        }

        DemotionCandidates.Heapify();
        for (auto& Queue : PromotionsByViewer) Queue.Heapify();
    }

    const double StopAt = FPlatformTime::Seconds() + FTimespan::FromMicroseconds(Limits.Microseconds).GetTotalSeconds();
    const auto CurrentState = [&](const auto& Candidate, EMythicSignificanceTier Expected,
                                  const FMythicIdentityFragment*& Id) -> FMythicSignificanceFragment* {
        const auto Entity = Candidate.Entity;
        if (!EntityManager.IsEntityActive(Entity) || EntityManager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) return nullptr;
        Id = EntityManager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
        if (!Id || Id->GetEntityId() != Candidate.Identity) return nullptr;
        auto* State = EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(Entity);
        return State && State->Tier == Expected ? State : nullptr;
    };
    if (Waiting) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_DrainPromotions);
        const UMythicFactionDatabase::FReadScope Factions(*LWS->GetFactionDatabase());
        const auto& Roles = LWS->GetRoleCatalog();
        const FMythicIdeologyProfile DefaultIdeology;
        int32 Remaining = Limits.Promotions;
        for (int32 Visited = 0; Visited < PromotionsByViewer.Num() && Remaining && Waiting; ++Visited) {
            const int32 Bucket = NextViewer;
            NextViewer = (NextViewer + 1) % PromotionsByViewer.Num();
            auto& Queue = PromotionsByViewer[Bucket];
            for (int32 Used = 0; Used < Policy.PromotionsPerPlayer && Remaining && !Queue.IsEmpty(); ++Used) {
                FPromotion Op;
                Queue.HeapPop(Op, EAllowShrinking::No);
                --Waiting;
                --Remaining;
                const auto Entity = Op.Entity;
                const FMythicIdentityFragment* Id = nullptr;
                auto* State = CurrentState(Op, EMythicSignificanceTier::Tier0_Ambient, Id);
                if (!State) continue;
                const auto& Identity = *Id;
                auto& Sig = *State;
                if (!Op.bSpatial && !QualifiesForPromotion(Sig.Score, PromotionThreshold, Hysteresis)) continue;
                if (Op.bSpatial) {
                    const auto* Transform = EntityManager.GetFragmentDataPtr<FTransformFragment>(Entity);
                    int32 Viewer;
                    Observers.NearestSquared(Identity.GetSimulatedPosition(*Grid, Transform), 0., &Viewer);
                    if (Viewer != Op.Rank.Viewer) continue;
                }
#if WITH_GAMEPLAY_DEBUGGER
                FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Op.Identity) : nullptr,
                    Sig, TEXT("Admitted ranked promotion"));
#endif
                if (Op.bScheduled) {
                    const auto* Faction = Factions.Find(Identity.GetFaction());
                    const auto GenPersonality = (Faction || Op.bDebug)
                        ? FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), Faction ? Faction->Ideology : DefaultIdeology,
                                                                   Roles.Find(Identity.GetRoleTag()))
                        : FMythicPersonalityFragment();

                    Context.Defer().PushCommand<FMassCommandAddFragmentInstances<
                        FMythicPsychodynamicFragment, FMythicPersonalityFragment, FMythicSocialFragment, FMythicHydratedTag>>(
                        Entity,
                        FMythicPsychodynamicFragment(),
                        GenPersonality,
                        FMythicSocialFragment(),
                        FMythicHydratedTag());

                    if (Faction && !Op.bDebug) {
                        LWS->ReportLeaderCandidate(
                            Identity.GetFaction(),
                            Identity.GetEntityId(),
                            Sig.Score);
                    }
                } else {
                    Context.Defer().AddTag<FMythicHydratedTag>(Entity);
                }
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = Op.bSpatial ? TEXT("An observer is within preparation range")
                                                  : TEXT("Weighted significance reached hydration threshold");
                Decision.EffectiveScore = Op.bSpatial ? 1.f : Sig.Score;
                Decision.Threshold = PromotionThreshold + Hysteresis;
                if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Entity, true);
#endif

                Sig.Tier = EMythicSignificanceTier::Tier1_Reactive;
                if (FPlatformTime::Seconds() >= StopAt) {
                    Remaining = 0;
                    break;
                }
            }
        }
    }
    TRACE_COUNTER_SET(MythicPromotionDemand, Waiting);

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicPopulation_DrainDemotions);
    const auto* PartySubsystem = World->GetSubsystem<UMythicPartySubsystem>();
    for (int32 Used = 0; Used < Limits.Demotions && !DemotionCandidates.IsEmpty(); ++Used) {
        if (Used && FPlatformTime::Seconds() >= StopAt) break;
        FDemotionCandidate Candidate;
        DemotionCandidates.HeapPop(Candidate, EAllowShrinking::No);
        const auto Entity = Candidate.Entity;
        const FMythicIdentityFragment* Id = nullptr;
        auto* State = CurrentState(Candidate, EMythicSignificanceTier::Tier1_Reactive, Id);
        if (!State) continue;
        auto& Sig = *State;
        if (!bGather) {
            if (SigPolicy.bHydrateNearbyNpcs || EntityManager.DoesEntityHaveElement<FMythicDebugNpcTag>(Entity)) {
                const auto* Transform = EntityManager.GetFragmentDataPtr<FTransformFragment>(Entity);
                int32 Viewer;
                Observers.NearestSquared(Id->GetSimulatedPosition(*Grid, Transform), 0., &Viewer);
                if (Viewer != INDEX_NONE) continue;
            }
            Rescore(Sig, *Id, EntityManager.GetFragmentDataPtr<FMythicPsychodynamicFragment>(Entity));
            if (!QualifiesForDemotion(Sig.Score, DemotionThreshold, Hysteresis)) continue;
        }
#if WITH_GAMEPLAY_DEBUGGER
        FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Candidate.Identity) : nullptr,
            Sig, TEXT("Score reached the demotion threshold"));
        Decision.EffectiveScore = Sig.Score;
        Decision.Threshold = DemotionThreshold - Hysteresis;
#endif
        if ((PartySubsystem && PartySubsystem->IsCompanionEntity(Entity))
            || (Decisions && Decisions->GetEngagements().Holds(Candidate.Identity))) {
#if WITH_GAMEPLAY_DEBUGGER
            Decision.Reason = TEXT("Active engagement or party membership keeps detailed simulation");
#endif
            continue;
        }
        if (EntityManager.DoesEntityHaveElement<FMythicScheduleFragment>(Entity)) {
            Context.Defer().PushCommand<FMassCommandRemoveElements<
                FMythicHydratedTag, FMythicPsychodynamicFragment, FMythicPersonalityFragment, FMythicSocialFragment>>(Entity);
        } else {
            Context.Defer().RemoveTag<FMythicHydratedTag>(Entity);
        }
        Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
        Sig.ClearEvents();
#if WITH_GAMEPLAY_DEBUGGER
        if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Entity, false);
#endif
    }
    TRACE_COUNTER_SET(MythicDemotionDemand, DemotionCandidates.Num());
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

bool UMythicSignificanceProcessor::ShouldRescore(bool bDirty, EMythicSignificanceTier Tier) {
    return bDirty || Tier != EMythicSignificanceTier::Tier0_Ambient;
}
