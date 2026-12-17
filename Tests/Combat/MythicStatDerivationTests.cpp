#include "Misc/AutomationTest.h"

#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Executions/MythicMMC_StatContribution.h"
#include "GAS/MythicStatContribution.h"
#include "GameplayEffect.h"
#include "Settings/MythicCombatSettings.h"

namespace {
/**
 * True when this effect derives Target from something else rather than setting it to a fixed number.
 *
 * A custom calculation cannot resolve to a static magnitude, so GetStaticMagnitudeIfPossible failing is
 * precisely what distinguishes "computed from a stat" from "authored constant".
 */
bool DerivationHasComputedModifier(const UGameplayEffect *Effect, const FGameplayAttribute &Target) {
    if (!Effect) {
        return false;
    }
    for (const FGameplayModifierInfo &Mod : Effect->Modifiers) {
        if (Mod.Attribute != Target || Mod.ModifierOp != EGameplayModOp::MultiplyAdditive) {
            continue;
        }
        float Unused = 0.0f;
        if (!Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.0f, Unused)) {
            return true;
        }
    }
    return false;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStrengthDerivesStatsTest,
    "Mythic.Combat.StrengthDerivesStats",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStrengthDerivesStatsTest::RunTest(const FString &Parameters) {
    const auto* Kind = MythicNpcSpawner::GetKinds().RoleKind;
    if (!TestNotNull(TEXT("The shared role kind loads"), Kind)) return false;

    bool bDerivesHealth = false;
    bool bDerivesArmor = false;
    for (const TSubclassOf<UGameplayEffect> &EffectClass : Kind->Body.Effects) {
        const UGameplayEffect *Effect = EffectClass ? EffectClass->GetDefaultObject<UGameplayEffect>() : nullptr;
        bDerivesHealth |= DerivationHasComputedModifier(Effect, UMythicAttributeSet_Life::GetMaxHealthAttribute());
        bDerivesArmor |= DerivationHasComputedModifier(Effect, UMythicAttributeSet_Defense::GetArmorAttribute());
    }

    TestTrue(TEXT("something actually derives MaxHealth, not just an authored row that could"), bDerivesHealth);
    TestTrue(TEXT("something actually derives Armor"), bDerivesArmor);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDerivedValuesMoveTest,
    "Mythic.Combat.DerivedValuesMove",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDerivedValuesMoveTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Settings || Settings->StatContributions.Contributions.Num() == 0) {
        AddError(TEXT("the primary stat model is not authored"));
        return false;
    }
    const TArray<FMythicStatContribution> &Rows = Settings->StatContributions.Contributions;

    auto WithStrength = [&Rows](const FGameplayAttribute &Target, float Base, float Strength) {
        return FMythicStatContributionRules::ApplyToBase(
            Rows, Target, Base, [Strength](const FGameplayAttribute &) -> float { return Strength; });
    };

    const FGameplayAttribute Health = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const FGameplayAttribute Armor = UMythicAttributeSet_Defense::GetArmorAttribute();

    TestTrue(TEXT("10 Strength resolves the authored 500 health baseline to 650"),
             FMath::IsNearlyEqual(
                 WithStrength(Health, 500.0f, 10.0f), 650.0f, 0.01f));
    TestTrue(TEXT("more Strength means more health"),
             WithStrength(Health, 500.0f, 50.0f) > WithStrength(Health, 500.0f, 10.0f));
    TestTrue(TEXT("10 Strength resolves the authored 10 armor baseline to 11.5"),
             FMath::IsNearlyEqual(
                 WithStrength(Armor, 10.0f, 10.0f), 11.5f, 0.001f));

    TestTrue(TEXT("MMC sends GAS the complete 1 + contribution factor"),
             FMath::IsNearlyEqual(
                 UMythicMMC_StatContribution::MakeMultiplicativeFactor(0.30f),
                 1.30f));
    TestEqual(TEXT("zero contribution is the neutral GAS multiplier"),
              UMythicMMC_StatContribution::MakeMultiplicativeFactor(0.0f),
              1.0f);

    // MaxHealth is deliberately uncapped (CeilingBonus 0) because health must keep pace with level forever,
    // while Armor bends. Assert the two really are configured differently, or the "independent scaling"
    // requirement has quietly collapsed into one shared curve.
    const float HealthGain = WithStrength(Health, 100.0f, 400.0f) / 100.0f;
    const float ArmorGain = WithStrength(Armor, 100.0f, 400.0f) / 100.0f;
    TestNotEqual(TEXT("health and armor scale off Strength differently"), HealthGain, ArmorGain);
    TestTrue(TEXT("armor is the one that bends"), ArmorGain < HealthGain);

    return true;
}
