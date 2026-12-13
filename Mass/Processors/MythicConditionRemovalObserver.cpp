#include "Mass/Processors/MythicConditionRemovalObserver.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicConditionRemovalObserver)

UMythicConditionObserver::UMythicConditionObserver() : Conditions(*this) {
    ObservedTypes.Add(FMythicConditionFragment::StaticStruct());
    ObservedOperations = EMassObservedOperationFlags::Add | EMassObservedOperationFlags::Remove;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
}

void UMythicConditionObserver::ConfigureQueries(const TSharedRef<FMassEntityManager> &) {
    Conditions.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadWrite);
}

void UMythicConditionObserver::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    auto *World = EntityManager.GetWorld();
    const auto *Event = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>();
    if (!Event || !World) return;
    if (Event->GetOperationType() == EMassObservedOperation::AddElement || Event->GetOperationType() == EMassObservedOperation::CreateEntity) {
        const double Birth = UMythicClockSubsystem::Now(*World);
        Conditions.ForEachEntityChunk(Context, [Birth](FMassExecutionContext &Chunk) {
            for (auto &Row : Chunk.GetMutableFragmentView<FMythicConditionFragment>()) {
                if (!Row.Values.IsSet()) Row.Values.WrittenAt = Birth;
            }
        });
        return;
    }

    auto *Game = World->GetGameInstance();
    auto *Living = Game ? Game->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (!Living || Living->GetWorld() != World || !Living->GetBodyStatusSpillCount()) return;
    Conditions.ForEachEntityChunk(Context, [Living](FMassExecutionContext &Chunk) {
        const auto Rows = Chunk.GetFragmentView<FMythicConditionFragment>();
        for (int32 Index = 0; Index < Rows.Num(); ++Index) {
            const int32 Slot = Rows[Index].StatusSpill;
            if (Slot != INDEX_NONE) Living->FreeBodyStatusSpill(Chunk.GetEntity(Index), Slot);
        }
    });
}
