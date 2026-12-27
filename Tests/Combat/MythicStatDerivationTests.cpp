#include "Misc/AutomationTest.h"

#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Executions/MythicMMC_StatContribution.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/Effects/MythicEffect.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicTags_Stats.h"

namespace {
/**
 * True when this effect works Target out from something else instead of setting a fixed number.
 */
bool DerivationHasComputedModifier(const UMythicEffect *Effect, const FMythicStat &Target) {
    if (!Effect) {
        return false;
    }
    for (const FMythicEffectModifier &Mod : Effect->Modifiers) {
        if (Mod.Stat != Target || Mod.Operation != EMassAbilityOperation::MultiplyAdditive) {
            continue;
        }
        float Unused = 0.0f;
        if (!Mod.Amount.ReadNumber(1.0f, Unused)) {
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
    for (const TSubclassOf<UMythicEffect> &EffectClass : Kind->Body.Effects) {
        const UMythicEffect *Effect = EffectClass ? EffectClass->GetDefaultObject<UMythicEffect>() : nullptr;
        bDerivesHealth |= DerivationHasComputedModifier(Effect, STAT_MAX_HEALTH);
        bDerivesArmor |= DerivationHasComputedModifier(Effect, STAT_ARMOR);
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

    auto WithStrength = [&Rows](const FMythicStat &Target, float Base, float Strength) {
        return FMythicStatContributionRules::ApplyToBase(
            Rows, Target, Base, [Strength](const FMythicStat &) -> float { return Strength; });
    };

    const FMythicStat Health = STAT_MAX_HEALTH;
    const FMythicStat Armor = STAT_ARMOR;

    TestTrue(TEXT("10 Strength resolves the authored 500 health baseline to 650"),
             FMath::IsNearlyEqual(
                 WithStrength(Health, 500.0f, 10.0f), 650.0f, 0.01f));
    TestTrue(TEXT("more Strength means more health"),
             WithStrength(Health, 500.0f, 50.0f) > WithStrength(Health, 500.0f, 10.0f));
    TestTrue(TEXT("10 Strength resolves the authored 10 armor baseline to 11.5"),
             FMath::IsNearlyEqual(
                 WithStrength(Armor, 10.0f, 10.0f), 11.5f, 0.001f));

    TestTrue(TEXT("the calculation returns the complete 1 + contribution factor"),
             FMath::IsNearlyEqual(
                 UMythicMMC_StatContribution::MakeMultiplicativeFactor(0.30f),
                 1.30f));
    TestEqual(TEXT("zero contribution is the neutral multiplier"),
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
