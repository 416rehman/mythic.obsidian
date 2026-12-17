#include "Tests/LivingWorld/MythicTestIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicCharacter_Player.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicTestIdentity {
int32 CountNpcPawns(const UWorld& World) {
    int32 Count = 0;
    for (TActorIterator<APawn> Pawn(&World); Pawn; ++Pawn) {
        if (!Pawn->IsA<AMythicCharacter_Player>() && !Pawn->IsA<AMythicRiddenPawn>() && !Pawn->IsPlayerControlled()) ++Count;
    }
    return Count;
}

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
    Request.Role = Role;
    if (Job && Job->IsHostile()) {
        Request.Purpose = EMythicNpcPurpose::Ambush;
        Request.Faction = Living.GetRoleCatalog().EnemyFaction;
        if (Living.GetFactionDatabase()->FindFactionId(Request.Faction) != Faction) return {};
    } else {
        Request.Purpose = Job && Job->IsMilitary() ? EMythicNpcPurpose::Patrol : EMythicNpcPurpose::Passerby;
        Request.SourceFaction = Faction;
    }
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

FMassEntityHandle SpawnThinkingGuard(UMythicLivingWorldSubsystem& Living, FMythicFactionId Faction) {
    FMythicFactionData Data;
    if (!Living.GetFactionDatabase()->GetFaction(Faction, Data)) return {};
    const auto Entity = SpawnNpc(Living, GuardRole(), Faction);
    if (!Entity.IsSet()) return {};
    auto& Manager = Living.GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto Traits = FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), Data.Ideology,
        Living.GetRoleCatalog().Find(Identity.GetRoleTag()));
    Manager.Defer().PushCommand<FMassCommandAddFragmentInstances<FMythicPsychodynamicFragment,
        FMythicPersonalityFragment, FMythicSocialFragment, FMythicHydratedTag>>(
        Entity, FMythicPsychodynamicFragment(), Traits, FMythicSocialFragment(), FMythicHydratedTag());
    Manager.FlushCommands();
    return Entity;
}

AMythicNpcHusk* SpawnCombatant(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                                TOptional<FVector> Position) {
    const auto Entity = SpawnNpc(Living, Role, Faction, Position);
    if (!Entity.IsSet()) return nullptr;
    const auto& Manager = Living.GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
    return Living.ClaimHit(Entity, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
}

AMythicNpcHusk* StartWorldWithGuard(UWorld& World) {
    if (!World.SetGameMode(FURL())) return nullptr;
    World.InitializeActorsForPlay(FURL());
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    return Living && Living->IsSystemActive() ? SpawnCombatant(*Living, GuardRole(), CivicFaction(*Living)) : nullptr;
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
