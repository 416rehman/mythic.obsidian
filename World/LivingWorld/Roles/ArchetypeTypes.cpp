
#include "World/LivingWorld/Roles/ArchetypeTypes.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/MythicBiome.h"

FMythicArchetypeContext::FMythicArchetypeContext()
    : Economy(EMythicSettlementEconomy::Generic)
    , Biome(EMythicBiome::Plains) {}
