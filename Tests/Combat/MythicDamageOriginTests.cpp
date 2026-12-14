#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDamageOriginTest, "Mythic.Combat.Origins.RowsHonoured",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDamageOriginTest::RunTest(const FString &) {
    const auto &Rows = GetDefault<UMythicCombatSettings>()->DamageOrigins;
    const FGameplayTag Shipped[] = {GAS_HIT_DIRECTWEAPON, GAS_HIT_NATURALATTACK, GAS_HIT_SKILL, GAS_HIT_RUNE,
        GAS_HIT_TALENT, GAS_HIT_PERIODIC, GAS_HIT_FALL, GAS_HIT_ENVIRONMENT, GAS_HIT_ENVIRONMENT_KILLZ, GAS_HIT_SELF};
    for (const auto Tag : Shipped) {
        TestTrue(*Tag.ToString(), Rows.Contains(Tag));
    }
    for (const auto &[Tag, Row] : Rows) {
        const FMythicTargetDamageRules Target{Row};
        const FString Label = Tag.ToString();
        TestEqual(Label + TEXT(" invincibility"), Target.Blocks(true), Row.bInvincibility);
        TestFalse(Label + TEXT(" a vulnerable recipient is admitted"), Target.Blocks(false));
        TestEqual(Label + TEXT(" incoming and control effects"), Target.Scale(16.f, 0.5f, 0.5f), Row.bTargetModifiers ? 4.f : 16.f);
        TestEqual(Label + TEXT(" armour"), Target.Mitigate(16.f, 0.5f, 1.f), Row.bArmor ? 8.f : 16.f);
        TestEqual(Label + TEXT(" shield"), Target.Absorb(16.f, 4.f), Row.bShield ? 4.f : 0.f);
        TestEqual(Label + TEXT(" chip"), Target.Mitigate(0.5f, 0.f, 1.f), Row.bChip ? 1.f : 0.5f);
        TestEqual(Label + TEXT(" no chip from immunity"), Target.Mitigate(0.f, 0.f, 1.f), 0.f);
    }
    const auto *Tick = Rows.Find(GAS_HIT_PERIODIC);
    TestTrue(TEXT("periodic sources meet shield and buffs without another physical strike"),
        Tick && Tick->bShield && Tick->bInvincibility && Tick->bTargetModifiers && !Tick->bWearArmor
        && !Tick->bCountStrike && !Tick->bCanStagger && !Tick->bChip);
    return true;
}
#endif
