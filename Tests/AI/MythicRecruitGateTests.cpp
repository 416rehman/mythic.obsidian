#include "Misc/AutomationTest.h"

#include "AI/NPCs/MythicRecruitRules.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace {
    FGameplayTagContainer Tags(std::initializer_list<const TCHAR *> Names) {
        FGameplayTagContainer Container;
        for (const TCHAR *Name : Names) {
            const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(Name), false);
            if (Tag.IsValid()) {
                Container.AddTag(Tag);
            }
        }
        return Container;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRecruitGateTest,
                                 "Mythic.AI.RecruitGates",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRecruitGateTest::RunTest(const FString &Parameters) {
    using Rules = FMythicRecruitRules;

    const FGameplayTagContainer None;
    const FGameplayTagContainer Demanded = Tags({TEXT("Achievement.Slayer")});
    const FGameplayTagContainer Held = Tags({TEXT("Achievement.Slayer")});
    const FGameplayTagContainer Other = Tags({TEXT("Achievement.Cook")});

    if (TestFalse(TEXT("the demanded tag is registered, so this is a real case"), Demanded.IsEmpty())) {
        TestTrue(TEXT("holding the demanded tag passes"), Rules::MeetsTagGate(Held, Demanded));
        TestFalse(TEXT("holding a different tag does not"), Rules::MeetsTagGate(Other, Demanded));
        TestFalse(TEXT("holding nothing does not"), Rules::MeetsTagGate(None, Demanded));
    }
    TestTrue(TEXT("an NPC that demands nothing asks nothing"), Rules::MeetsTagGate(None, None));

    return true;
}

#endif
