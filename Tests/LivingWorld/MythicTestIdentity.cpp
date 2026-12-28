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
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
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

void SetStanding(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who, FMythicFactionId Faction, float Standing) {
    Living.GetWorld()->GetSubsystem<UMythicJusticeSubsystem>()->Credit(Who, Faction, TAG_LIVINGWORLD_ACTION_SERVICE_QUEST,
        Standing - Living.GetReputation()->GetStanding(Who, Faction));
}

void MakeEnemy(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who, FMythicFactionId Faction) {
    SetStanding(Living, Who, Faction, -UMythicRelationsAndLawSettings::Get().StandingLimit);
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

FMassEntityHandle SpawnThinker(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction, TOptional<FVector> Position) {
    const auto Entity = SpawnNpc(Living, Role, Faction, Position);
    if (!Entity.IsSet()) return {};
    auto& Manager = Living.GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Traits = FMythicNPCGenerator::FindPersonality(Living, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity));
    Manager.Defer().PushCommand<FMassCommandAddFragmentInstances<FMythicPersonalityFragment, FMythicSocialFragment, FMythicHydratedTag>>(
        Entity, Traits, FMythicSocialFragment(), FMythicHydratedTag());
    Manager.FlushCommands();
    return Entity;
}

bool SpeaksUp(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who) {
    const auto Temper = FMythicNPCGenerator::FindPersonality(Living, Who);
    const auto Vent = [&Temper](EMythicVentChannel Channel) { return Temper.VentWeights[static_cast<int32>(Channel)]; };
    const auto* Record = Living.GetPersistentNPCRegistry()->FindIdentityRecord(Who);
    const bool bOfficer = Record && Record->Origin.Role == GuardRole();
    return Vent(EMythicVentChannel::Flee) < .5f && (bOfficer ? Vent(EMythicVentChannel::Enforce) > .7f : Vent(EMythicVentChannel::Report) > .5f);
}

FMassEntityHandle SpawnOfficer(UMythicLivingWorldSubsystem& Living, FMythicFactionId Faction, TOptional<FVector> Position) {
    auto& Manager = Living.GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    for (int32 Try = 0; Try < 100; ++Try) {
        const auto Entity = SpawnNpc(Living, GuardRole(), Faction, Position);
        if (!Entity.IsSet() || SpeaksUp(Living, Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId())) return Entity;
        MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
        Manager.DestroyEntity(Entity);
    }
    return {};
}

void Witnessed(UWorld& World, const FMythicActionEvent& Act, TConstArrayView<FMythicEyewitness> Seen) {
    auto& Actions = *World.GetSubsystem<UMythicActionEventSubsystem>();
    Actions.SubmitAction(Act);
    auto& Pending = Actions.GetPendingEvents();
    World.GetSubsystem<UMythicJusticeSubsystem>()->Report(Pending.Last(), Seen);
    Pending.Last().bFullyProcessed = true;
    Actions.FlushProcessedEvents();
}

}
#endif
