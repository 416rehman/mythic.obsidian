#include "Mass/MythicMassSignals.h"

#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntitySubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "MassSignalSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

FName MythicMass::Died() {
    return TAG_WORLD_EVENT_DEATH_PERMANENT.GetTag().GetTagName();
}

namespace {
bool PublishDeath(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Victim, bool bDeferred) {
    UWorld* World = Manager.GetWorld();
    if (!World || World->bIsTearingDown || !Manager.IsEntityValid(Entity) || !Manager.IsEntityBuilt(Entity)
        || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
        return false;
    }
    const auto* Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    auto* Signals = World->GetSubsystem<UMassSignalSubsystem>();
    if (!Identity || Identity->GetEntityId() != Victim || !Signals) return false;
    if (bDeferred) {
        // A restore can replace the identity ledger before Mass flushes the command.
        const auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
        const auto* Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
        if (!Registry || !Registry->IsPermaDead(Victim)) return false;
    }

    FMassArchetypeCompositionDescriptor Additions;
    Additions.Add<FMythicDeadTag>();
    if (Manager.DoesEntityHaveElement<FMythicSignificanceFragment>(Entity)) {
        Additions.Add<FMythicBodyReleaseFragment>();
    }
    Manager.AddCompositionToEntity_GetDelta(Entity, Additions);
    if (auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        Views->Record(Entity, EMythicMassRowEventKind::Death, 0, 0.f);
    }
    Signals->SignalEntity(MythicMass::Died(), Entity);
    return true;
}
}

bool MythicMass::MarkDead(UWorld& World, FMassEntityHandle Entity, const FMythicEntityId& Victim) {
    check(IsInGameThread());
    if (!Entity.IsSet() || !Victim.IsValid() || World.bIsTearingDown || World.GetNetMode() == NM_Client) return false;
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return false;
    auto& Manager = Mass->GetMutableEntityManager();
    if (Manager.RequiresDeferredCommands()) {
        Manager.Defer().PushCommand<FMassDeferredChangeCompositionCommand>([Entity, Victim](FMassEntityManager& Flushing) {
            PublishDeath(Flushing, Entity, Victim, true);
        });
        return true;
    }
    return PublishDeath(Manager, Entity, Victim, false);
}
