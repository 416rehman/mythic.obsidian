
#include "Misc/AutomationTest.h"

#include "GAS/MythicEffectContext.h"
#include "GameplayTagsManager.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHitTagTest,
    "Mythic.Combat.HitTags",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHitTagTest::RunTest(const FString &Parameters) {
    // An unregistered tag still passes IsValid() in the editor, so ask the manager.
    TestTrue(TEXT("the critical hit tag is registered"),
             UGameplayTagsManager::Get().RequestGameplayTag(GAS_HIT_CRITICAL.GetTag().GetTagName(), false).IsValid());

    {
        const auto Handle = FMythicEffectContextHandle::Make();
        Handle.Get()->SetCriticalHit(true);

        FGameplayTagContainer Tags;
        UMythicCombatComponent::AppendHitTags(Handle, Tags);
        TestTrue(TEXT("a critical hit carries the crit tag"), Tags.HasTag(GAS_HIT_CRITICAL));
    }

    {
        const auto Handle = FMythicEffectContextHandle::Make();
        Handle.Get()->SetCriticalHit(false);

        FGameplayTagContainer Tags;
        UMythicCombatComponent::AppendHitTags(Handle, Tags);
        TestFalse(TEXT("an ordinary hit does not"), Tags.HasTag(GAS_HIT_CRITICAL));
    }

    {
        const auto Plain = FMythicEffectContextHandle::Make();
        FGameplayTagContainer Tags;
        UMythicCombatComponent::AppendHitTags(Plain, Tags);
        TestEqual(TEXT("a hit without a mark adds nothing"), Tags.Num(), 0);

        FGameplayTagContainer Empty;
        UMythicCombatComponent::AppendHitTags(FMythicEffectContextHandle(), Empty);
        TestEqual(TEXT("an empty context adds nothing"), Empty.Num(), 0);
    }

    return true;
}
