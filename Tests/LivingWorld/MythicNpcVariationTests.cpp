#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcVariationTest, "Mythic.LivingWorld.NpcEcology.IndividualVariation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcVariationTest::RunTest(const FString &) {
    const auto& Kinds = MythicNpcSpawner::GetKinds().Definitions;
    const auto* Source = Kinds.FindByPredicate([](const auto& Kind) {
        const auto& Variation = Kind->Presentation.Variation;
        return Variation.bEnabled && !Variation.Coats.IsEmpty();
    });
    if (!TestNotNull(TEXT("A shipped kind with alternate coats"), Source)) return false;
    auto Profile = Source->Get()->Presentation.Variation;
    TestTrue(TEXT("Authored bands and weights are valid"), Profile.IsValid());
    Profile.Coats.SetNum(1);
    Profile.BaseCoatWeight = Profile.Coats[0].Weight = 1.f;
    Profile.YoungFraction = Profile.OlderFraction = .25f;
    Profile.YoungScale = FVector2D(.35, .35);
    Profile.OlderScale = FVector2D(1.6, 1.6);
    Profile.Temperament = FVector2D(2., 2.);
    TestTrue(TEXT("Each kind sets its own size and drive"), Profile.IsValid());
    const FMythicNpcIndividual First = Profile.Roll(42);
    const FMythicNpcIndividual Recreated = Profile.Roll(42);
    TestTrue(TEXT("Recreating a body with the same seed preserves the individual"),
        Recreated.Age == First.Age && Recreated.BodyScale == First.BodyScale
        && Recreated.Temperament == First.Temperament && Recreated.CoatIndex == First.CoatIndex);

    TSet<EMythicNpcAge> Ages;
    TSet<uint8> Coats;
    float Smallest = 1.0f;
    float Largest = 1.0f;
    for (uint32 Seed = 1; Seed <= 256; ++Seed) {
        const FMythicNpcIndividual Individual = Profile.Roll(Seed);
        Ages.Add(Individual.Age);
        Coats.Add(Individual.CoatIndex);
        Smallest = FMath::Min(Smallest, Individual.BodyScale);
        Largest = FMath::Max(Largest, Individual.BodyScale);
    }
    TestEqual(TEXT("All life stages can appear"), Ages.Num(), 3);
    TestEqual(TEXT("Base and authored coats can appear"), Coats.Num(), 2);
    TestEqual(TEXT("Size can be below half the nominal rig"), Smallest, .35f);
    TestEqual(TEXT("Size can exceed the adult rig"), Largest, 1.6f);
    TestEqual(TEXT("Drive follows the kind range"), First.Temperament, 2.f);
    TestEqual(TEXT("The unset seed uses the unvaried size"), Profile.Roll(0).BodyScale, 1.0f);
    auto Invalid = Profile;
    Invalid.YoungFraction = 1.f;
    TestFalse(TEXT("Age fractions cannot overlap"), Invalid.IsValid());
    Invalid = Profile;
    Invalid.AdultScale = FVector2D(2., 1.);
    TestFalse(TEXT("The upper size must cover the lower size"), Invalid.IsValid());
    Invalid = Profile;
    Invalid.Temperament.X = -1.;
    TestFalse(TEXT("Fight drive cannot be negative"), Invalid.IsValid());
    Invalid = Profile;
    Invalid.Coats[0].Weight = Invalid.BaseCoatWeight = 0.f;
    TestFalse(TEXT("At least one coat must be selectable"), Invalid.IsValid());
    Invalid = Profile;
    Invalid.Coats.SetNum(TNumericLimits<decltype(First.CoatIndex)>::Max() + 1);
    TestFalse(TEXT("Every authored coat must fit in a replicated index"), Invalid.IsValid());
    return true;
}

#endif
