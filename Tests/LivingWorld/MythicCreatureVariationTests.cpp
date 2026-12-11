#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCreatureVariationTest, "Mythic.LivingWorld.CreatureEcology.IndividualVariation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCreatureVariationTest::RunTest(const FString &) {
    FMythicCreatureVariationProfile Profile;
    Profile.bEnabled = true;
    Profile.Coats.AddDefaulted();
    const FMythicCreatureIndividual First = Profile.Roll(42);
    const FMythicCreatureIndividual Recreated = Profile.Roll(42);
    TestTrue(TEXT("Recreating a body with the same seed preserves the individual"),
        Recreated.Age == First.Age && Recreated.BodyScale == First.BodyScale
        && Recreated.Temperament == First.Temperament && Recreated.CoatIndex == First.CoatIndex);

    TSet<EMythicCreatureAge> Ages;
    TSet<uint8> Coats;
    float Smallest = 1.0f;
    float Largest = 1.0f;
    for (uint32 Seed = 1; Seed <= 256; ++Seed) {
        const FMythicCreatureIndividual Individual = Profile.Roll(Seed);
        Ages.Add(Individual.Age);
        Coats.Add(Individual.CoatIndex);
        Smallest = FMath::Min(Smallest, Individual.BodyScale);
        Largest = FMath::Max(Largest, Individual.BodyScale);
    }
    TestEqual(TEXT("All life stages can appear"), Ages.Num(), 3);
    TestEqual(TEXT("Base and authored coats can appear"), Coats.Num(), 2);
    TestTrue(TEXT("Size variation includes smaller young and larger adults"), Smallest < .89f && Largest > 1.02f);
    TestEqual(TEXT("The unset seed uses the unvaried size"), Profile.Roll(0).BodyScale, 1.0f);
    return true;
}

#endif
