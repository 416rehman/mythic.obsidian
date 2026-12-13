
#include "Mass/Processors/BeliefPropagationProcessor.h"
#include "Mass/Processors/PressureProcessor.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

UMythicBeliefPropagationProcessor::UMythicBeliefPropagationProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(UMythicPressureProcessor::StaticClass()->GetFName());

    HydratedSocialQuery.RegisterWithProcessor(*this);
}

void UMythicBeliefPropagationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    HydratedSocialQuery.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    HydratedSocialQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    HydratedSocialQuery.AddRequirement<FMythicSocialFragment>(EMassFragmentAccess::ReadWrite);
    HydratedSocialQuery.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly);
    HydratedSocialQuery.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
}

void UMythicBeliefPropagationProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicBeliefPropagation_Execute);

    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    const UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    const UGameInstance *Game = World->GetGameInstance();
    if (!Clock || Clock->IsPaused() || !Game) {
        return;
    }

    UMythicLivingWorldSubsystem *Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !Living->IsSystemActive()) {
        return;
    }

    const double Interval = GetDefault<UMythicClockSettings>()->SimulationInterval();
    const double WorldTime = Clock->GetWorldTime();
    if (Interval <= 0. || (WorldTime >= LastPropagationTime && WorldTime - LastPropagationTime < Interval)) {
        return;
    }
    LastPropagationTime = WorldTime;

    UMythicSocialGraph *Graph = Living->GetSocialGraph();
    if (!Graph) {
        return;
    }
    const auto *Knowledge = GetDefault<UMythicKnowledgeSettings>();
    Graph->PruneDue(WorldTime, *Knowledge);
    if (!Graph->GetTotalEdgeCount() || Knowledge->MaxBeliefPropagationsPerTick <= 0) {
        return;
    }

    ReportsByTarget.Reset();
    ReportsByTarget.Reserve(Knowledge->MaxBeliefPropagationsPerTick);
    FMythicSignificanceRescorePass Pass(NextSource, Knowledge->MaxBeliefPropagationsPerTick);
    HydratedSocialQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &Chunk) {
        const int32 Count = Chunk.GetNumEntities();
        const int32 Start = Pass.BeginChunk(Count);
        if (Pass.Remaining <= 0 || Start == Count) {
            return;
        }
        auto Significance = Chunk.GetMutableFragmentView<FMythicSignificanceFragment>();
        auto Social = Chunk.GetMutableFragmentView<FMythicSocialFragment>();
        const auto Minds = Chunk.GetFragmentView<FMythicPsychodynamicFragment>();
        for (int32 Index = Start; Index < Count && Pass.Remaining > 0; ++Index) {
            auto &Witness = Significance[Index];
            auto &Delivery = Social[Index];
            if (!Witness.UnsharedWitnesses && !Delivery.ReportsInFlight) {
                continue;
            }
            float Pressure = 0;
            for (const float Amount : Minds[Index].Pressure) {
                Pressure += Amount;
            }
            if (Pressure < Knowledge->BeliefPropagationPressureThreshold) {
                continue;
            }

            const auto Contacts = Graph->Outgoing(Chunk.GetEntity(Index));
            if (!Delivery.ReportsInFlight) {
                if (Contacts.IsEmpty()) {
                    continue;
                }
                const float Retained = Witness.UnsharedWitnesses * (1.f - Knowledge->BeliefPropagationDecay);
                Delivery.ReportsInFlight = static_cast<uint16>(FMath::Max(1, FMath::TruncToInt(Retained)));
                Witness.UnsharedWitnesses = 0;
            }
            while (Delivery.NextContact < Contacts.Num() && Pass.Remaining > 0) {
                const FMythicSocialEdge &Edge = Contacts[Delivery.NextContact++];
                if (Edge.Relation == EMythicSocialRelation::Rival || !EntityManager.IsEntityActive(Edge.TargetEntity)) {
                    continue;
                }
                ReportsByTarget.FindOrAdd(Edge.TargetEntity) += Delivery.ReportsInFlight;
                Pass.Consume(Index);
            }
            if (Delivery.NextContact >= Contacts.Num()) {
                Delivery = {};
            }
        }
    });
    Pass.Finish();

    // Collect before writing so reciprocal links and chunk order cannot affect this pass.
    for (const auto &[Target, Reports] : ReportsByTarget) {
        if (auto *Listener = EntityManager.GetFragmentDataPtr<FMythicSignificanceFragment>(Target)) {
            Listener->AddRelevantEvents(Reports);
        }
    }
}
