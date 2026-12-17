#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

FVector FMythicIdentityFragment::GetSimulatedPosition(const UMythicTerritoryGrid& Grid, const FTransformFragment* Agent, bool* bExact) const {
    if (Agent) {
        if (bExact) *bExact = true;
        return Agent->GetTransform().GetLocation();
    }
    const bool bAtAnchor = bHasSpawnOverride && Grid.WorldToCell(SpawnOverridePos) == Cell;
    if (bExact) *bExact = bAtAnchor;
    return bAtAnchor ? SpawnOverridePos : Grid.CellToWorld(Cell);
}

FVector FMythicIdentityFragment::NextAdmissionPoint(const UMythicTerritoryGrid& Grid, float ScatterRadius, bool& bAtAnchor) {
    const FVector Center = GetSimulatedPosition(Grid, nullptr, &bAtAnchor);
    if (bAtAnchor) return Center;

    // A blocked or visible first choice must not strand this identity on every later visit.
    const uint32 Seed = ScatterStep ? HashCombineFast(GetNameSeed(), ScatterStep) : GetNameSeed();
    ++ScatterStep;
    return Center + MythicPlacement::ScatterOffset(Seed, FMath::Min(ScatterRadius, Grid.GetCellSize() * .5f));
}
