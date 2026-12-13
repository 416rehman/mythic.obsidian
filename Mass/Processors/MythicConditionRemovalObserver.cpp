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
    Conditions.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

void UMythicConditionObserver::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    auto *World = EntityManager.GetWorld();
    const auto *Event = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>();
    if (!Event || !World) return;
    auto *Game = World->GetGameInstance();
    auto *Living = Game ? Game->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (Living && Living->GetWorld() != World) Living = nullptr;
    if (Event->GetOperationType() == EMassObservedOperation::AddElement || Event->GetOperationType() == EMassObservedOperation::CreateEntity) {
        const double Birth = UMythicClockSubsystem::Now(*World);
        Conditions.ForEachEntityChunk(Context, [Birth, Living](FMassExecutionContext &Chunk) {
            auto Rows = Chunk.GetMutableFragmentView<FMythicConditionFragment>();
            const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
            for (int32 Index = 0; Index < Rows.Num(); ++Index) {
                auto &Row = Rows[Index];
                if (!Row.Values.IsSet()) Row.Values.WrittenAt = Birth;
                if (Living && !Identities.IsEmpty() && !Living->DetachedConditions.Rows.IsEmpty()) {
                    Living->AttachBodyCondition(Chunk.GetEntity(Index), Identities[Index].EntityId, Row);
                }
            }
        });
        return;
    }

    if (!Living) return;
    Conditions.ForEachEntityChunk(Context, [Living](FMassExecutionContext &Chunk) {
        const auto Rows = Chunk.GetFragmentView<FMythicConditionFragment>();
        for (int32 Index = 0; Index < Rows.Num(); ++Index) {
            Living->DetachBodyCondition(Chunk.GetEntity(Index), Rows[Index]);
        }
    });
}
