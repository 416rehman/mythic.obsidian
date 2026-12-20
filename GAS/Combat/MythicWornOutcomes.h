#pragma once

#include "MassAbilities/Participant.h"
#include "World/Entity/MythicEntityId.h"

/** A previous inventory cannot revoke the replacement's grants when it closes. */
struct FMythicWornOutcomes {
    FMythicEntityId Subject;
    UE::MassAbilities::FParticipant Owner;
};
