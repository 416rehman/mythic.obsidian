
#include "Misc/AutomationTest.h"
#include "GameplayTagContainer.h"
#include "Itemization/Vendor/MythicEconomyPricing.h"
#include "Itemization/MythicTags_Inventory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEconomyScarcityMultiplierTest,
    "Mythic.Itemization.EconomyPricing.ScarcityMultiplier",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEconomyScarcityMultiplierTest::RunTest(const FString &Parameters) {
    using P = FMythicEconomyPricing;

    FMythicEconomyPricingParams Params;
    Params.Elasticity = .4f;
    Params.MinBand = .6f;
    Params.MaxBand = 2.f;
    Params.ReserveReference = 50.f;
    const auto Price = [&](float InStore) { return P::ComputeScarcityMultiplier(InStore, Params); };
    TestEqual(TEXT("healthy stores keep the usual price"), Price(50.f), 1.f);
    TestEqual(TEXT("empty stores add the elasticity"), Price(0.f), 1.4f);
    TestTrue(TEXT("a famine is dearer still"), Price(-50.f) > Price(0.f));
    TestTrue(TEXT("plenty is cheaper"), Price(80.f) < 1.f);
    TestEqual(TEXT("there is a highest price"), Price(-1000.f), Params.MaxBand);
    TestEqual(TEXT("there is a lowest price"), Price(1000.f), Params.MinBand);

    Params.Elasticity = 0.f;
    TestEqual(TEXT("without elasticity every town asks the same"), Price(-50.f), 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEconomySellPressureTest,
    "Mythic.Itemization.EconomyPricing.SellPressure",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEconomySellPressureTest::RunTest(const FString &Parameters) {
    using P = FMythicEconomyPricing;

    const float Base = 0.4f;
    const float Floor = 0.1f;
    const float PerUnit = 0.05f;

    TestEqual(TEXT("zero units -> unchanged"), P::ApplyLocalSellPressure(Base, 0.0f, PerUnit, Floor), Base);

    TestEqual(TEXT("feature off -> unchanged"), P::ApplyLocalSellPressure(Base, 500.0f, 0.0f, Floor), Base);

    const float P1 = P::ApplyLocalSellPressure(Base, 1.0f, PerUnit, Floor);
    const float P5 = P::ApplyLocalSellPressure(Base, 5.0f, PerUnit, Floor);
    const float P20 = P::ApplyLocalSellPressure(Base, 20.0f, PerUnit, Floor);
    TestTrue(TEXT("1 unit already below base"), P1 < Base);
    TestTrue(TEXT("monotonic: 5 units < 1 unit"), P5 < P1);
    TestTrue(TEXT("monotonic: 20 units < 5 units"), P20 < P5);

    const float Flood = P::ApplyLocalSellPressure(Base, 100000.0f, PerUnit, Floor);
    TestTrue(TEXT("flood never drops below floor"), Flood >= Floor);
    TestTrue(TEXT("flood approaches the floor"), Flood <= Floor + 0.001f);

    TestEqual(TEXT("base below floor -> unchanged"), P::ApplyLocalSellPressure(0.05f, 500.0f, PerUnit, Floor), 0.05f);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEconomyAxisForItemTest,
    "Mythic.Itemization.EconomyPricing.AxisForItem",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEconomyAxisForItemTest::RunTest(const FString &Parameters) {
    using P = FMythicEconomyPricing;
    using Axis = EMythicResourceType;

    TMap<FGameplayTag, Axis> Map;
    Map.Add(ITEMIZATION_TYPE_CONSUMABLE_FOOD.GetTag(), Axis::Food);
    Map.Add(ITEMIZATION_TYPE_MINING.GetTag(), Axis::Materials);
    Map.Add(ITEMIZATION_TYPE_EQUIPMENT_WEAPON.GetTag(), Axis::Arms);
    Map.Add(ITEMIZATION_TYPE_CURRENCY.GetTag(), Axis::Wealth);

    FGameplayTagContainer FoodTags;
    FoodTags.AddTag(ITEMIZATION_TYPE_CONSUMABLE_FOOD.GetTag());
    TestEqual(TEXT("food type tag -> Food"), P::ResourceForItem(FoodTags, Map).Get(Axis::COUNT), Axis::Food);

    FGameplayTagContainer OreTags;
    OreTags.AddTag(ITEMIZATION_TYPE_MINING_ORE.GetTag());
    TestEqual(TEXT("ore (child of Mining) -> Materials"), P::ResourceForItem(OreTags, Map).Get(Axis::COUNT), Axis::Materials);

    FGameplayTagContainer UnmappedTags;
    UnmappedTags.AddTag(ITEMIZATION_TYPE_LEARNING_TOME.GetTag());
    TestFalse(TEXT("unmapped type -> unset"), P::ResourceForItem(UnmappedTags, Map).IsSet());

    FGameplayTagContainer Empty;
    TestFalse(TEXT("empty container -> unset"), P::ResourceForItem(Empty, Map).IsSet());
    TMap<FGameplayTag, Axis> EmptyMap;
    TestFalse(TEXT("empty map -> unset"), P::ResourceForItem(FoodTags, EmptyMap).IsSet());

    return true;
}
