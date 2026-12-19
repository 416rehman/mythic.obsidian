#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "MassAbilities/Grants.h"
#include "MassAbilities/Participant.h"

struct FMythicWornOutcomes {
    UE::MassAbilities::FParticipant Owner;
    TArray<UE::MassAbilities::FGrantHandle> Grants;
};

#endif
