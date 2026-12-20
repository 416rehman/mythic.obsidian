#include "AI/NPCs/MythicNPCData.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

FMythicNPCData FMythicNPCData::ForCombat(const FMythicIdentityFragment& Identity, int32 Level) {
    FMythicNPCData Data;
    Data.EntityId = Identity.GetEntityId();
    Data.Role = Identity.GetRoleTag();
    Data.Assignment = Identity.GetAssignment();
    Data.CombatLevel = Level;
    return Data;
}

const FMythicNpcAssignment* FMythicNPCData::FindAssignment() const {
    return Assignment.IsValid() ? MythicNpcSpawner::GetRoles().FindAssignment(Assignment) : nullptr;
}
