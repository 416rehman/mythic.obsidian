#include "World/LivingWorld/Territory/MythicDanger.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

bool FMythicDangerTierParams::AreBandsAscending() const {
    return LowTierDistance > 0.0f && LowTierDistance < ModerateTierDistance && ModerateTierDistance < HighTierDistance
        && HighTierDistance < ExtremeTierDistance;
}

TOptional<float> FMythicDanger::StrongestHostileNeighbour(const FMythicTerritoryCell& Cell,
                                                          TConstArrayView<FMythicTerritoryCell> Neighbours,
                                                          TFunctionRef<bool(FMythicFactionId, FMythicFactionId)> AreHostile) {
    TOptional<float> Strongest;
    const FMythicFactionId Holder = Cell.DominantFaction;
    if (!Holder.IsValid()) {
        return Strongest;
    }

    for (const FMythicTerritoryCell& Neighbour : Neighbours) {
        if (Neighbour.DominantFaction.IsValid() && Neighbour.DominantFaction != Holder
            && AreHostile(Holder, Neighbour.DominantFaction)) {
            Strongest = FMath::Max(Strongest.Get(0.0f), Neighbour.Influence);
        }
    }
    return Strongest;
}

float FMythicDanger::HostileHoldStrength(const FMythicTerritoryCell& Cell, TConstArrayView<FMythicTerritoryCell> Neighbours,
                                         FMythicFactionId CapitalFaction,
                                         TFunctionRef<bool(FMythicFactionId, FMythicFactionId)> AreHostile) {
    const FMythicFactionId Holder = Cell.DominantFaction;
    if (!Holder.IsValid()) {
        return 0.0f;
    }

    const float HeldAgainstCapital = (CapitalFaction.IsValid() && AreHostile(Holder, CapitalFaction)) ? Cell.Influence : 0.0f;
    const float Strength = FMath::Max(HeldAgainstCapital, StrongestHostileNeighbour(Cell, Neighbours, AreHostile).Get(0.0f));
    return FMath::Clamp(Strength, 0.0f, 1.0f);
}

EMythicDangerTier FMythicDanger::ComputeDangerTier(float Distance, float HostileStrength, bool bSafeZone,
                                                   const FMythicDangerTierParams& Params) {
    if (bSafeZone) {
        return EMythicDangerTier::Safe;
    }

    int32 Tier = 0;
    if (Distance >= Params.ExtremeTierDistance) {
        Tier = static_cast<int32>(EMythicDangerTier::Extreme);
    }
    else if (Distance >= Params.HighTierDistance) {
        Tier = static_cast<int32>(EMythicDangerTier::High);
    }
    else if (Distance >= Params.ModerateTierDistance) {
        Tier = static_cast<int32>(EMythicDangerTier::Moderate);
    }
    else if (Distance >= Params.LowTierDistance) {
        Tier = static_cast<int32>(EMythicDangerTier::Low);
    }

    const float ClampedStrength = FMath::Clamp(HostileStrength, 0.0f, 1.0f);
    Tier += FMath::RoundToInt(ClampedStrength * FMath::Max(0.0f, Params.StrengthTierBoost));

    const int32 MaxTier = static_cast<int32>(EMythicDangerTier::COUNT) - 1;
    Tier = FMath::Clamp(Tier, 0, MaxTier);
    return static_cast<EMythicDangerTier>(Tier);
}
