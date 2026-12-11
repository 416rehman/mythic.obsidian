#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/MythicGameplayEffectContext.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNaturalStrikeOriginTest, "Mythic.Combat.NaturalStrike.OriginReplication",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNaturalStrikeOriginTest::RunTest(const FString &) {
    FMythicGameplayEffectContext Source;
    Source.DamageOrigin = EMythicDamageOrigin::NaturalAttack;

    FBitWriter Writer(1024, true);
    bool bSaved = false;
    Source.NetSerialize(Writer, nullptr, bSaved);
    TestTrue(TEXT("Natural strike context serializes"), bSaved && !Writer.IsError());

    FMythicGameplayEffectContext Loaded;
    Loaded.DamageOrigin = EMythicDamageOrigin::DirectWeapon;
    FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
    bool bLoaded = false;
    Loaded.NetSerialize(Reader, nullptr, bLoaded);
    TestTrue(TEXT("Natural strike context deserializes"), bLoaded && !Reader.IsError());
    TestTrue(TEXT("Natural strike has its own damage origin"), Loaded.DamageOrigin == EMythicDamageOrigin::NaturalAttack);
    return true;
}
#endif
