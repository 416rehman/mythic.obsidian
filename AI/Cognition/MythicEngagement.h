#pragma once

#include "CoreMinimal.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/Entity/MythicEntityId.h"

enum class EMythicStrikeRole : uint8 { Melee, Ranged, Flank };
enum class EMythicEngagementAction : uint8 { Strike, Circle, Threaten, Wait };

// Only active strikes need storage. An overflow response can be reproduced from the two identities.
class FMythicEngagementSlots {
public:
    EMythicEngagementAction Request(const FMythicEntityId &Attacker, const FMythicEntityId &Target,
                                    EMythicStrikeRole Role, const FMythicEngagementLimits &Limits);
    void Release(const FMythicEntityId &Attacker);
    void Retire(const FMythicEntityId &Entity);
    bool Holds(const FMythicEntityId &Attacker) const { return Strikes.Contains(Attacker); }
    bool Holds(const FMythicEntityId &Attacker, const FMythicEntityId &Target) const;

private:
    struct FStrike {
        FMythicEntityId Target;
        EMythicStrikeRole Role;
    };

    TMap<FMythicEntityId, FStrike> Strikes;
    TMap<FMythicEntityId, FMythicEngagementLimits> Counts;
};
