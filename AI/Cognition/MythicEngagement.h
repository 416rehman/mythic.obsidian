#pragma once

#include "CoreMinimal.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/Entity/MythicEntityId.h"

enum class EMythicStrikeRole : uint8 { Melee, Ranged, Flank };
enum class EMythicEngagementAction : uint8 { Strike, Circle, Threaten, Wait };

// Only active strikes need storage. An overflow response can be reproduced from the two identities.
class FMythicEngagementSlots {
public:
    static EMythicStrikeRole RoleFor(bool bRanged, const FVector &Offset, const FVector &TargetFacing) {
        if (bRanged) return EMythicStrikeRole::Ranged;
        return FVector::DotProduct(Offset, TargetFacing) < 0. ? EMythicStrikeRole::Flank : EMythicStrikeRole::Melee;
    }

    EMythicEngagementAction Request(const FMythicEntityId &Attacker, const FMythicEntityId &Target,
                                    EMythicStrikeRole Role, const FMythicEngagementLimits &Limits, bool bCanReserve = true);
    void Release(const FMythicEntityId &Attacker);
    void Retire(const FMythicEntityId &Entity);
    FMythicEngagementLimits Occupied(const FMythicEntityId &Target) const { return Counts.FindRef(Target); }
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
