#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SplineComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicTestTown {
    /** Founds a town of eight by five cells with one home in each. Column is its west edge on the territory grid. Returns its id. */
    inline int32 Add(UMythicLivingWorldSubsystem &Living, const TCHAR *Tag, int32 Column, FMythicFactionId Governor, TArray<FMythicShopSlot> Shops = {}) {
        const auto &Grid = *Living.GetTerritoryGrid();
        const double Size = Grid.GetCellSize();
        const FVector Corner = Grid.CellToWorld({Column, 20}) - FVector(Size / 2., Size / 2., 0.);
        const FVector Side(8 * Size, 0., 0.);
        const FVector Front(0., 5 * Size, 0.);
        auto *Town = Living.GetWorld()->SpawnActorDeferred<AMythicSettlement>(AMythicSettlement::StaticClass(), FTransform::Identity);
        if (!Town) return INDEX_NONE;
        Town->GetBoundarySpline()->SetSplinePoints({Corner, Corner + Side, Corner + Side + Front, Corner + Front}, ESplineCoordinateSpace::World);
        for (int32 Point = 0; Point < 4; ++Point) Town->GetBoundarySpline()->SetSplinePointType(Point, ESplinePointType::Linear);
        Town->SettlementTag = FGameplayTag::RequestGameplayTag(Tag);
        Town->InitialFactionTag = Living.GetFactionDatabase()->FindTag(Governor);
        Town->AuthoredShops = MoveTemp(Shops);
        Town->ResidentsPerHectare = static_cast<float>(1e8 / FMath::Square(Size));
        Town->FinishSpawning(FTransform::Identity);
        if (!Town->HasActorBegunPlay()) Town->DispatchBeginPlay();
        TArray<int32> Ids;
        Living.GetSettlementRegistry()->GetAllSettlementIds(Ids);
        const auto *Id = Ids.FindByPredicate([&](int32 Candidate) { return Living.GetSettlementActorSafe(Candidate) == Town; });
        return Id ? *Id : INDEX_NONE;
    }
}

#endif
