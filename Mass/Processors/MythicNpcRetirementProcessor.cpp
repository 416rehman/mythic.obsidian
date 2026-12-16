#include "Mass/Processors/MythicNpcRetirementProcessor.h"

#include "AI/Party/PartySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassExecutionContext.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Social/SocialGraph.h"

UMythicNpcRetirementProcessor::UMythicNpcRetirementProcessor() : Deaths(*this) {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    ExecutionOrder.ExecuteAfter.Add(UMythicNpcFightProcessor::StaticClass()->GetFName());
}

void UMythicNpcRetirementProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>&) {
    Deaths.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::All);
    Deaths.AddTagRequirement<FMythicEncounterEntityTag>(EMassFragmentPresence::None);
    Deaths.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    Deaths.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcRetirementProcessor::Execute(FMassEntityManager&, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRetirement_Execute);
    auto* World = GetWorld();
    auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!Living || !Living->IsSystemActive() || !Living->GetPersistentNPCRegistry()) return;

    const auto* Party = World->GetSubsystem<UMythicPartySubsystem>();
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Social = Living->GetSocialGraph();
    int32 Remaining = UMythicPopulationSettings::Get().Spawner.MaxDespawnsPerTick;
    TArray<FMassEntityHandle> Connections;
    Deaths.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        if (Remaining <= 0) return;
        const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
        for (int32 Index = 0; Remaining > 0 && Index < Identities.Num(); ++Index) {
            const auto Entity = Chunk.GetEntity(Index);
            if ((Views && Views->Lingers(Entity)) || (Party && Party->IsCompanionEntity(Entity))) continue;
            if (Living->TryRetireEntityIdentity(Identities[Index].GetEntityId()) != EMythicEntityRetirementResult::Tombstoned) continue;
            if (Social) Social->RemoveAllEdges(Entity, Connections);
            Chunk.Defer().DestroyEntity(Entity);
            --Remaining;
        }
    });
}
