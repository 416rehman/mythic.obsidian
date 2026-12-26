#pragma once

#include "World/Entity/MythicEntityId.h"

class UMythicLivingWorldSubsystem;

namespace MythicBirthTies {
/**
 * Gives a new resident a household, workmates, friends and rivals among the people who already live there. Somebody who grew up there
 * belongs to the household of their Parent.
 */
void Tie(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, double Now, const FMythicEntityId& Parent = {});
}
