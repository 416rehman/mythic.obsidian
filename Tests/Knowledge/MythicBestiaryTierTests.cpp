
#include "Misc/AutomationTest.h"
#include "Knowledge/MythicCodexTypes.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicBestiaryTierTest,
    "Mythic.Knowledge.Bestiary",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBestiaryTierTest::RunTest(const FString &Parameters) {
    using Rules = FMythicBestiaryRules;
    using ECodexTier = EMythicCodexTier;

    {
        TestEqual(TEXT("never seen, no kills -> Unknown"), Rules::TierForKills(0, false, 1, 10), ECodexTier::Unknown);
        TestEqual(TEXT("encountered, no kills -> Sighted"), Rules::TierForKills(0, true, 1, 10), ECodexTier::Sighted);
        TestEqual(TEXT("first kill -> Basic (T1 edge)"), Rules::TierForKills(1, true, 1, 10), ECodexTier::Basic);
        TestEqual(TEXT("kills just under T2 -> still Basic"), Rules::TierForKills(9, true, 1, 10), ECodexTier::Basic);
        TestEqual(TEXT("kills at T2 -> Full (T2 edge)"), Rules::TierForKills(10, true, 1, 10), ECodexTier::Full);
        TestEqual(TEXT("kills beyond T2 -> Full"), Rules::TierForKills(500, true, 1, 10), ECodexTier::Full);
        TestEqual(TEXT("kills >= T1 without encounter flag -> Basic"), Rules::TierForKills(1, false, 1, 10), ECodexTier::Basic);
    }

    {
        TestEqual(TEXT("T1=3: 2 kills (encountered) -> Sighted"), Rules::TierForKills(2, true, 3, 5), ECodexTier::Sighted);
        TestEqual(TEXT("T1=3: 2 kills (flag unset) -> Sighted (kills imply sighting)"), Rules::TierForKills(2, false, 3, 5), ECodexTier::Sighted);
        TestEqual(TEXT("T1=3: 3 kills -> Basic"), Rules::TierForKills(3, true, 3, 5), ECodexTier::Basic);
        TestEqual(TEXT("T1=3,T2=5: 4 kills -> Basic"), Rules::TierForKills(4, true, 3, 5), ECodexTier::Basic);
        TestEqual(TEXT("T2=5: 5 kills -> Full"), Rules::TierForKills(5, true, 3, 5), ECodexTier::Full);
    }

    {
        TestEqual(TEXT("T1=0 clamps to 1: 0 kills stays Sighted"), Rules::TierForKills(0, true, 0, 10), ECodexTier::Sighted);
        TestEqual(TEXT("T1=0 clamps to 1: 1 kill is Basic"), Rules::TierForKills(1, true, 0, 10), ECodexTier::Basic);
        TestEqual(TEXT("T2<T1 clamps to T1: kills at T1 -> Full"), Rules::TierForKills(5, true, 5, 2), ECodexTier::Full);
        TestEqual(TEXT("T2<T1 clamps to T1: kills below T1 (encountered) -> Sighted"), Rules::TierForKills(4, true, 5, 2), ECodexTier::Sighted);
    }

    {
        TestFalse(TEXT("Unknown hides resistances"), Rules::RevealsResistances(ECodexTier::Unknown));
        TestFalse(TEXT("Sighted hides resistances"), Rules::RevealsResistances(ECodexTier::Sighted));
        TestFalse(TEXT("Basic hides resistances"), Rules::RevealsResistances(ECodexTier::Basic));
        TestTrue(TEXT("Full reveals resistances"), Rules::RevealsResistances(ECodexTier::Full));
    }

    FGameplayTagContainer Owned;
    Owned.AddTag(TAG_NPC_HUNTABLE);
    TestFalse(TEXT("A hunting trait cannot stand in for a page"), Rules::MakeBestiaryKeyFromOwnedTags(Owned).IsValid());
    Owned.AddTag(CODEX_BESTIARY_ROOT);
    TestFalse(TEXT("The root has no page"), Rules::MakeBestiaryKeyFromOwnedTags(Owned).IsValid());
    const auto Page = FGameplayTag::RequestGameplayTag(TEXT("Codex.Bestiary.Npc.Wolf"));
    Owned.AddTag(Page);
    TestEqual(TEXT("The explicit page wins"), Rules::MakeBestiaryKeyFromOwnedTags(Owned), Page);

    return true;
}
