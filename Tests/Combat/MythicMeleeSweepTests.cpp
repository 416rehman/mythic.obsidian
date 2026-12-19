
#include "Misc/AutomationTest.h"

#include "GAS/Combat/MythicCombatQueryResolver.h"

#include <cmath>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMeleeSweepTest,
    "Mythic.Combat.MeleeSweep",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMeleeSweepTest::RunTest(const FString &Parameters) {
    const FVector Origin(0, 0, 0);

    auto MakeHit = [](float X) {
        FMythicCombatQueryHit Hit;
        Hit.ImpactPoint = FVector(X, 0, 0);
        return Hit;
    };

    // A sweep query returns hits in whatever order the scene gave them, so the cap must not keep an arbitrary few.
    {
        TArray<FMythicCombatQueryHit> Hits = {MakeHit(300.0f), MakeHit(50.0f), MakeHit(150.0f)};
        FMythicWeaponHitSample::OrderAndCapHits(Hits, Origin, 0);
        TestEqual(TEXT("no cap keeps every hit"), Hits.Num(), 3);
        TestEqual(TEXT("the nearest comes first"), Hits[0].ImpactPoint.X, 50.0);
        TestEqual(TEXT("then the next nearest"), Hits[1].ImpactPoint.X, 150.0);
        TestEqual(TEXT("then the furthest"), Hits[2].ImpactPoint.X, 300.0);
    }
    {
        TArray<FMythicCombatQueryHit> Hits = {MakeHit(300.0f), MakeHit(50.0f), MakeHit(150.0f)};
        FMythicWeaponHitSample::OrderAndCapHits(Hits, Origin, 2);
        TestEqual(TEXT("a cap trims the swing"), Hits.Num(), 2);
        TestEqual(TEXT("a capped swing keeps the nearest"), Hits[0].ImpactPoint.X, 50.0);
        TestEqual(TEXT("and the second nearest, not whatever the query returned first"), Hits[1].ImpactPoint.X, 150.0);
    }
    {
        TArray<FMythicCombatQueryHit> Hits = {MakeHit(10.0f)};
        FMythicWeaponHitSample::OrderAndCapHits(Hits, Origin, 5);
        TestEqual(TEXT("a cap above the count changes nothing"), Hits.Num(), 1);

        TArray<FMythicCombatQueryHit> Empty;
        FMythicWeaponHitSample::OrderAndCapHits(Empty, Origin, 3);
        TestEqual(TEXT("an empty swing stays empty"), Empty.Num(), 0);
    }
    {
        // Distance is measured from the sphere, not the world origin, or a cap keeps the wrong targets.
        const FVector Offset(1000, 0, 0);
        TArray<FMythicCombatQueryHit> Hits = {MakeHit(0.0f), MakeHit(950.0f)};
        FMythicWeaponHitSample::OrderAndCapHits(Hits, Offset, 1);
        TestEqual(TEXT("nearest is relative to the sweep origin"), Hits[0].ImpactPoint.X, 950.0);
    }

    {
        auto Left = MakeHit(-50.0f);
        auto Right = MakeHit(50.0f);
        const FGuid First(1, 0, 0, 0);
        Left.EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, First);
        Right.EntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, First);
        Left.Distance = 100.0f;
        auto Winner = [&](const auto &A, const auto &B) {
            TArray<FMythicCombatQueryHit> Hits{A, B};
            FMythicWeaponHitSample::OrderAndCapHits(Hits, Origin, 1);
            return Hits.Num() == 1 ? Hits[0].EntityId : FMythicEntityId();
        };
        TestTrue(TEXT("Equal GUIDs in different domains are distinct"), Winner(Right, Left) == Left.EntityId);
        Right.ImpactPoint.X = std::nextafter(Right.ImpactPoint.X, 0.0);
        TestTrue(TEXT("A closer contact wins even at a tiny separation"), Winner(Left, Right) == Right.EntityId);
    }
    return true;
}
