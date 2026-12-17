#include "AI/NPCs/MythicNPCData.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

const FMythicNpcAssignment* FMythicNPCData::FindAssignment() const {
    return Assignment.IsValid() ? MythicNpcSpawner::GetRoles().FindAssignment(Assignment) : nullptr;
}
