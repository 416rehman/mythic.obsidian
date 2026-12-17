#include "Tests/LivingWorld/MythicTestIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntitySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicTestIdentity {
FMythicFactionId CivicFaction(const UMythicLivingWorldSubsystem& Living) {
    FMythicFactionId Result;
    Living.GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Data) {
        if (!Result.IsValid() && Data.bCanNegotiate && Data.bHasCivilianPopulation && Data.Status == EMythicFactionStatus::Active) {
            Result = Id;
        }
    });
    return Result;
}

FMassEntityHandle SpawnNpc(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                           TOptional<FVector> Position) {
    const auto* Grid = Living.GetTerritoryGrid();
    auto* Mass = Living.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Grid || !Mass) return {};

    FMythicNpcSpawnRequest Request;
    const auto* Job = Living.GetRoleCatalog().Find(Role);
    Request.Purpose = Job && Job->IsMilitary() ? EMythicNpcPurpose::Patrol : EMythicNpcPurpose::Passerby;
    Request.Role = Role;
    Request.SourceFaction = Faction;
    Request.Cell = Position ? Grid->WorldToCell(*Position) : FMythicCellCoord(Grid->GetWidth() / 2, Grid->GetHeight() / 2);
    Request.Location = Position.Get(Grid->CellToWorld(Request.Cell));
    FMythicNpcSpawn Spawn;
    if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Spawn)) return {};

    auto& Manager = Mass->GetMutableEntityManager();
    Manager.FlushCommands();
    const auto Members = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Spawn, 1));
    if (Members.Num() != 1) return {};
    const MythicNpcSpawner::FAgentSite Site{Members[0], Request.Location};
    MythicNpcSpawner::ActivateAgents(Manager, Living, MakeArrayView(&Site, 1));
    return Members[0];
}

AMythicNpcHusk* SpawnCombatant(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                                TOptional<FVector> Position) {
    const auto Entity = SpawnNpc(Living, Role, Faction, Position);
    if (!Entity.IsSet()) return nullptr;
    const auto& Manager = Living.GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    return Living.ClaimHit(Entity, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
}

AMythicNpcHusk* BorrowForEffect(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity) {
    auto& World = *Living.GetWorld();
    auto& Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (!Manager.IsEntityActive(Entity)) return nullptr;
    const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    const auto Now = UMythicClockSubsystem::Now(World);
    if (!Living.RequestHusk(Entity, Id, EMythicHuskDemand::Effect, {}, 0., Now)) return nullptr;
    Living.ServiceHusks(Manager, Now);
    return Living.FindHusk(Entity);
}

bool ReleaseEffectHost(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity) {
    auto& World = *Living.GetWorld();
    auto& Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    Living.CancelHuskRequest(Entity);
    Living.ServiceHusks(Manager, UMythicClockSubsystem::Now(World));
    return !Living.HasHuskDemand(Entity);
}
}
#endif
