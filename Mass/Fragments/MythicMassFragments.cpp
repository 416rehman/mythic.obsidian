#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

FVector FMythicIdentityFragment::GetSimulatedPosition(const UMythicTerritoryGrid& Grid, const FTransformFragment* Agent, bool* bExact) const {
    if (Agent) {
        if (bExact) *bExact = true;
        return Agent->GetTransform().GetLocation();
    }
    const bool bAtAnchor = bHasSpawnOverride && Grid.WorldToCell(SpawnOverridePos) == Cell;
    if (bExact) *bExact = bAtAnchor;
    return bAtAnchor ? SpawnOverridePos : Grid.CellToWorld(Cell);
}
