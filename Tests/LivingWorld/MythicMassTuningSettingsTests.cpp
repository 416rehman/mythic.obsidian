#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Mass/Processors/PressureProcessor.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMassTuningAuthoredSettingsTest,
    "Mythic.LivingWorld.MassTuning.AuthoredSettings",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassTuningAuthoredSettingsTest::RunTest(const FString&) {
    const UMythicPopulationSettings &Pop = UMythicPopulationSettings::Get();
    TestTrue(TEXT("Population admission and presentation settings are valid"), Pop.HasValidAdmission());
    TestTrue(TEXT("BodyRetentionMarginCells is authored non-negative"), Pop.BodyRetentionMarginCells > 0.0f);
    TestTrue(TEXT("Modular presentation tuning is valid"), Pop.ModularPresentation.IsValid());
    TestTrue(TEXT("Modular RefreshIntervalSeconds positive"), Pop.ModularPresentation.RefreshIntervalSeconds > 0.0f);
    TestTrue(TEXT("Modular TeleportDistanceCm positive"), Pop.ModularPresentation.TeleportDistanceCm > 0.0);
    TestTrue(TEXT("Modular MaxPlayRate >= 1"), Pop.ModularPresentation.MaxPlayRate >= 1.0f);
    TestTrue(TEXT("Species presentation tuning is valid"), Pop.SpeciesPresentation.IsValid());
    TestTrue(TEXT("Species ProviderRetrySeconds positive"), Pop.SpeciesPresentation.ProviderRetrySeconds > 0.0);

    const UMythicWorldSimulationSettings *WorldSim = GetDefault<UMythicWorldSimulationSettings>();
    if (!TestNotNull(TEXT("WorldSimulationSettings CDO"), WorldSim)) {
        return false;
    }
    const FMythicEconomyTuning &Economy = WorldSim->Economy;
    TestTrue(TEXT("Economy SupplyFloor authored"), Economy.SupplyFloor > 0.0f);
    TestTrue(TEXT("Economy ContractWealthMultiplier authored"), Economy.ContractWealthMultiplier > 0.0f);
    TestTrue(TEXT("Economy Raid shares authored"), Economy.RaidWealthShare > 0.0f && Economy.RaidMaterialsShare > 0.0f);
    TestTrue(TEXT("Economy Military weights authored"), Economy.MilitaryArmsWeight > 0.0f && Economy.MilitaryWealthWeight > 0.0f);
    TestTrue(TEXT("Economy TradeVolumeDecay in (0, 1]"), Economy.TradeVolumeDecay > 0.0f && Economy.TradeVolumeDecay <= 1.0f);
    TestTrue(TEXT("Economy AlliedTradePriceModifier < Friendly"),
        Economy.AlliedTradePriceModifier > 0.0f && Economy.AlliedTradePriceModifier < Economy.FriendlyTradePriceModifier);
    TestTrue(TEXT("Economy TradeTransferFraction in (0, 1]"), Economy.TradeTransferFraction > 0.0f && Economy.TradeTransferFraction <= 1.0f);

    const UMythicDecisionSettings *Decision = GetDefault<UMythicDecisionSettings>();
    if (!TestNotNull(TEXT("DecisionSettings CDO"), Decision)) {
        return false;
    }
    const FMythicPressureTuning &Pressure = Decision->Pressure;
    TestTrue(TEXT("Pressure DespairRecoveryFraction in (0, 1)"), Pressure.DespairRecoveryFraction > 0.0f && Pressure.DespairRecoveryFraction < 1.0f);
    TestTrue(TEXT("Pressure severity scales increase monotonically"),
        Pressure.DisapproveSeverityScale > 0.0f
        && Pressure.DisapproveSeverityScale < Pressure.CondemnSeverityScale
        && Pressure.CondemnSeverityScale <= Pressure.HostileSeverityScale);
    TestTrue(TEXT("Pressure venting and rally fields authored"),
        Pressure.CombatWrathScale > 0.0f && Pressure.DeathGriefScale > 0.0f
        && Pressure.MagicThreatScale > 0.0f && Pressure.EnvironmentThreatScale > 0.0f
        && Pressure.DefaultThreatScale > 0.0f && Pressure.GuardAssistShare > 0.0f
        && Pressure.FleeContagionShare > 0.0f && Pressure.PostVentRetainFraction > 0.0f
        && Pressure.MobWrathBoost > 0.0f && Pressure.MobThreatRetainFraction > 0.0f
        && Pressure.MaxDeferredBoostsPerFrame > 0);
    TestTrue(TEXT("ComputeDespairState applies authored hysteresis"),
        UMythicPressureProcessor::ComputeDespairState(80.0f, 100.0f, true)
        && !UMythicPressureProcessor::ComputeDespairState(80.0f, 100.0f, false));

    const FMythicEncounterUtilityTuning &Utility = MythicEncounter::GetTuning().Utility;
    TestTrue(TEXT("Encounter reaction and roam delays authored"),
        Utility.StruckReactionDelay > 0.0f && Utility.SightReactionDelay > Utility.StruckReactionDelay
        && Utility.InitialRoamDelayMin > 0.0f && Utility.InitialRoamDelayMax >= Utility.InitialRoamDelayMin);

    const UMythicDirectorSettings *Director = GetDefault<UMythicDirectorSettings>();
    if (!TestNotNull(TEXT("DirectorSettings CDO"), Director)) {
        return false;
    }
    TestTrue(TEXT("Spoor RegionCheckRadiusCm authored"), Director->Spoor.RegionCheckRadiusCm >= 100.0f);
    return true;
}

#endif
