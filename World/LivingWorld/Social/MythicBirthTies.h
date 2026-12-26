#pragma once

#include "World/Entity/MythicEntityId.h"

class UMythicLivingWorldSubsystem;

namespace MythicBirthTies {
/** Gives a new resident a household, workmates, friends and rivals among the people who already live there. */
void Tie(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, double Now);
}
