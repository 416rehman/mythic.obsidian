#include "Misc/AutomationTest.h"

#include "AI/Creatures/MythicCreatureAIController.h"
#include "AI/NPCs/MythicAIController.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Damage.h"
#include "Perception/AISense_Sight.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace MythicEncounterTestsLocal {
    const float TemperamentRange[] = {0.82f, 0.9f, 1.0f, 1.1f, 1.18f};

    FMythicCombatPressureSnapshot FighterSnapshot(float DamagePerHit, float AttacksPerSecond, float MaximumHealth) {
        FMythicCombatPressureSnapshot Snapshot;
        Snapshot.bCombatCapable = true;
        Snapshot.ExpectedDamagePerHit = DamagePerHit;
        Snapshot.AttacksPerSecond = AttacksPerSecond;
        Snapshot.MaximumHealth = MaximumHealth;
        return Snapshot;
    }

    // Bear stats from a live editor sample; the player is a fresh 650-health character.
    FMythicCombatPressureSnapshot BearSnapshot() {
        FMythicCombatPressureSnapshot Snapshot = FighterSnapshot(143.0f, 1.0f, 6835.0f);
        Snapshot.CriticalHitChance = 0.05f;
        Snapshot.CriticalDamageMultiplier = 1.5f;
        return Snapshot;
    }

    FMythicCombatPressureSnapshot FreshPlayerSnapshot() {
        return FighterSnapshot(60.0f, 1.07f, 650.0f);
    }

    // A normal-tier NPC, built far weaker than a fresh player.
    FMythicCombatPressureSnapshot NormalNPCSnapshot() {
        return FighterSnapshot(25.0f, 1.0f, 400.0f);
    }

    FMythicEncounterCondition FighterCondition(const FMythicCombatPressureSnapshot &Snapshot, float HealthFraction, float Strain,
                                               float CapabilityExponent, const FMythicEncounterTuning &Tuning) {
        FMythicEncounterVitals Vitals;
        Vitals.HealthFraction = HealthFraction;
        Vitals.Strain = Strain;
        Vitals.EffectivePressure = FMythicCombatPresentationProjectionRules::ComputeEffectivePressure(Snapshot);
        return MythicEncounter::MakeCondition(Vitals, CapabilityExponent, Tuning);
    }

    struct FStruckFighters {
        FMythicEncounterCondition Victim;
        FMythicEncounterCondition Attacker;
    };

    // Both sides as an NPC reads them after one blow from a fresh player.
    FStruckFighters StruckByFreshPlayer(const FMythicCombatPressureSnapshot &Victim, const FMythicEncounterTuning &Tuning) {
        const FMythicCombatPressureSnapshot Player = FreshPlayerSnapshot();
        const float HealthShare = Player.ExpectedDamagePerHit / Victim.MaximumHealth;
        const float Exponent = Tuning.Utility.CapabilityExponent;
        return {FighterCondition(Victim, 1.0f - HealthShare, MythicEncounter::VictimStrain(HealthShare, Tuning), Exponent, Tuning),
                FighterCondition(Player, 1.0f, MythicEncounter::AttackerStrain(HealthShare, false, Tuning), Exponent, Tuning)};
    }

    // An NPC able to fight back, struck by the target it is weighing.
    FMythicEncounterUtilityInput StruckInput(const FMythicEncounterCondition &Own, float OpposingStrength, float Proximity,
                                              float Temperament, bool bSeen, const FMythicEncounterTuning &Tuning,
                                              float Pressure = 0.0f) {
        const float Threat = Tuning.Utility.StruckThreat;
        const FMythicEncounterAssessment Assessment = MythicEncounter::Assess(Threat, Pressure, Own.Strength, OpposingStrength, Tuning);
        FMythicEncounterUtilityInput Input;
        Input.Threat = Threat;
        Input.Proximity = Proximity;
        Input.Temperament = Temperament;
        Input.Readiness = Own.Readiness;
        Input.Risk = Assessment.Risk;
        Input.Advantage = Assessment.Advantage;
        Input.bHitUs = true;
        Input.bCanEngage = true;
        Input.bSeen = bSeen;
        return Input;
    }

    void CountAuthoredRows(const UStruct &Struct, const void *Container, const FString &Path, TArray<FString> &Unauthored, int32 &Rows) {
        for (TFieldIterator<FProperty> It(&Struct); It; ++It) {
            const FString Name = Path + TEXT(".") + It->GetName();
            if (const FStructProperty *Nested = CastField<FStructProperty>(*It)) {
                CountAuthoredRows(*Nested->Struct, Nested->ContainerPtrToValuePtr<void>(Container), Name, Unauthored, Rows);
            } else if (const FFloatProperty *Float = CastField<FFloatProperty>(*It)) {
                ++Rows;
                const float Value = Float->GetPropertyValue_InContainer(Container);
                if (Value == 0.0f || !FMath::IsFinite(Value)) {
                    Unauthored.Add(Name);
                }
            }
        }
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHealthyBearDefendsTest,
                                 "Mythic.AI.Encounter.HealthyBearDefendsAgainstWeakerAttacker",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Odds weigh health pool and damage, and a scratch barely strains, so a far stronger bear stands its ground at any temperament. */
bool FMythicHealthyBearDefendsTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const auto [Own, Attacker] = MythicEncounterTestsLocal::StruckByFreshPlayer(MythicEncounterTestsLocal::BearSnapshot(), Tuning);
    TestTrue(TEXT("the bear reads as the stronger fighter"), Own.Strength > 2.0f * Attacker.Strength);

    const EMythicEncounterMode PreviousModes[] = {
        EMythicEncounterMode::Idle, EMythicEncounterMode::Watch,
        EMythicEncounterMode::Avoid, EMythicEncounterMode::Flee};
    for (const float Temperament : MythicEncounterTestsLocal::TemperamentRange) {
        for (const EMythicEncounterMode Previous : PreviousModes) {
            for (const float Proximity : {0.6f, 0.9f, 1.0f}) {
                for (const float Pressure : {0.0f, 0.5f, 1.0f}) {
                    for (const float Competition : {0.0f, 0.6f, 1.0f}) {
                        for (const bool bHomeIntrusion : {false, true}) {
                            FMythicEncounterUtilityInput Input = MythicEncounterTestsLocal::StruckInput(
                                Own, Attacker.Strength, Proximity, Temperament, true, Tuning, Pressure);
                            Input.Competition = Competition;
                            Input.Approach = 1.0f;
                            Input.PreviousMode = Previous;
                            Input.bHomeIntrusion = bHomeIntrusion;
                            const EMythicEncounterMode Mode = ChooseMythicEncounterUtility(Input, Tuning).Mode;
                            TestEqual(FString::Printf(TEXT("temperament %.2f, was %s, proximity %.1f, pressure %.1f, competition %.1f, "
                                                           "%s: bear defends (chose %s)"),
                                                      Temperament, *UEnum::GetValueAsString(Previous), Proximity, Pressure, Competition,
                                                      bHomeIntrusion ? TEXT("at home") : TEXT("away"), *UEnum::GetValueAsString(Mode)),
                                      static_cast<int32>(Mode), static_cast<int32>(EMythicEncounterMode::Defend));
                        }
                    }
                }
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEvenOddsDefendsTest,
                                 "Mythic.AI.Encounter.StruckAtEvenOddsDefends",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** A healthy NPC struck by an equal never runs, and from an ordinary temperament up it fights back. */
bool FMythicEvenOddsDefendsTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const auto [Own, Attacker] = MythicEncounterTestsLocal::StruckByFreshPlayer(MythicEncounterTestsLocal::FreshPlayerSnapshot(), Tuning);

    const EMythicEncounterMode PreviousModes[] = {
        EMythicEncounterMode::Idle, EMythicEncounterMode::Watch, EMythicEncounterMode::Defend};
    for (const float Temperament : MythicEncounterTestsLocal::TemperamentRange) {
        for (const EMythicEncounterMode Previous : PreviousModes) {
            for (const float Proximity : {0.6f, 0.9f, 1.0f}) {
                for (const float Approach : {0.0f, 0.5f, 1.0f}) {
                    for (const float Pressure : {0.0f, 0.5f}) {
                        FMythicEncounterUtilityInput Input = MythicEncounterTestsLocal::StruckInput(
                            Own, Attacker.Strength, Proximity, Temperament, true, Tuning, Pressure);
                        Input.Approach = Approach;
                        Input.PreviousMode = Previous;
                        const EMythicEncounterMode Mode = ChooseMythicEncounterUtility(Input, Tuning).Mode;
                        const FString Case = FString::Printf(TEXT("temperament %.2f, was %s, proximity %.1f, approach %.1f, pressure %.1f"),
                                                             Temperament, *UEnum::GetValueAsString(Previous), Proximity, Approach,
                                                             Pressure);
                        TestTrue(FString::Printf(TEXT("%s: an NPC struck by an equal does not run (chose %s)"), *Case,
                                                 *UEnum::GetValueAsString(Mode)),
                                 Mode != EMythicEncounterMode::Flee && Mode != EMythicEncounterMode::Avoid);
                        if (Temperament >= 1.0f) {
                            TestEqual(FString::Printf(TEXT("%s: an NPC struck by an equal fights back (chose %s)"), *Case,
                                                      *UEnum::GetValueAsString(Mode)),
                                      static_cast<int32>(Mode), static_cast<int32>(EMythicEncounterMode::Defend));
                        }
                    }
                }
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWoundedWeakNPCFleesTest,
                                 "Mythic.AI.Encounter.WoundedWeakNPCFlees",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWoundedWeakNPCFleesTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const float Exponent = Tuning.Utility.CapabilityExponent;
    const FMythicEncounterCondition Own = MythicEncounterTestsLocal::FighterCondition(
        MythicEncounterTestsLocal::FighterSnapshot(25.0f, 1.0f, 900.0f), 0.2f, MythicEncounter::VictimStrain(0.4f, Tuning), Exponent,
        Tuning);
    const FMythicEncounterCondition Attacker = MythicEncounterTestsLocal::FighterCondition(
        MythicEncounterTestsLocal::FighterSnapshot(80.0f, 1.4f, 1400.0f), 1.0f, MythicEncounter::AttackerStrain(0.1f, false, Tuning),
        Exponent, Tuning);

    for (const float Temperament : MythicEncounterTestsLocal::TemperamentRange) {
        for (const EMythicEncounterMode Previous : {EMythicEncounterMode::Idle, EMythicEncounterMode::Defend}) {
            for (const float Proximity : {0.6f, 0.9f, 1.0f}) {
                FMythicEncounterUtilityInput Input = MythicEncounterTestsLocal::StruckInput(
                    Own, Attacker.Strength, Proximity, Temperament, true, Tuning);
                Input.PreviousMode = Previous;
                const EMythicEncounterMode Mode = ChooseMythicEncounterUtility(Input, Tuning).Mode;
                TestEqual(FString::Printf(TEXT("temperament %.2f, was %s, proximity %.1f: wounded NPC flees (chose %s)"),
                                          Temperament, *UEnum::GetValueAsString(Previous), Proximity, *UEnum::GetValueAsString(Mode)),
                          static_cast<int32>(Mode), static_cast<int32>(EMythicEncounterMode::Flee));
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStruckFromBehindTest,
                                 "Mythic.AI.Encounter.StruckFromBehindDefends",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Sight cannot place an attacker behind the NPC; the remembered blow can, and only a placed attacker can be fought. */
bool FMythicStruckFromBehindTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const auto [Own, Attacker] = MythicEncounterTestsLocal::StruckByFreshPlayer(MythicEncounterTestsLocal::BearSnapshot(), Tuning);

    UAISense_Sight *SightSense = GetMutableDefault<UAISense_Sight>();
    UAISense_Damage *DamageSense = GetMutableDefault<UAISense_Damage>();
    SightSense->UpdateSenseID();
    const FAISenseID Damage = DamageSense->UpdateSenseID();

    FActorPerceptionInfo Info;
    if (!TestTrue(TEXT("perception info has a slot for the damage sense"), Info.LastSensedStimuli.IsValidIndex(Damage))) {
        return false;
    }
    TestFalse(TEXT("an attacker neither seen nor felt is not placed"), AMythicAIController::IsSightedOrStruck(Info));

    for (const float Temperament : MythicEncounterTestsLocal::TemperamentRange) {
        const FMythicEncounterUtilityInput Unplaced = MythicEncounterTestsLocal::StruckInput(
            Own, MythicEncounter::UnseenThreatStrength(Own, Tuning), 0.9f, Temperament, AMythicAIController::IsSightedOrStruck(Info),
            Tuning);
        const EMythicEncounterMode UnplacedMode = ChooseMythicEncounterUtility(Unplaced, Tuning).Mode;
        TestTrue(FString::Printf(TEXT("temperament %.2f: an unplaced attacker cannot be defended against (chose %s)"),
                                 Temperament, *UEnum::GetValueAsString(UnplacedMode)),
                 UnplacedMode != EMythicEncounterMode::Defend);
    }

    const FVector AttackerLocation(-300.0f, 0.0f, 0.0f);
    Info.LastSensedStimuli[Damage] = FAIStimulus(*DamageSense, MythicEncounterTestsLocal::FreshPlayerSnapshot().ExpectedDamagePerHit,
                                                 AttackerLocation, FVector::ZeroVector);
    if (!TestTrue(TEXT("a fresh damage stimulus places the attacker"), AMythicAIController::IsSightedOrStruck(Info))) {
        return false;
    }
    for (const float Temperament : MythicEncounterTestsLocal::TemperamentRange) {
        const FMythicEncounterUtilityInput Placed = MythicEncounterTestsLocal::StruckInput(
            Own, Attacker.Strength, 0.9f, Temperament, AMythicAIController::IsSightedOrStruck(Info), Tuning);
        const EMythicEncounterMode PlacedMode = ChooseMythicEncounterUtility(Placed, Tuning).Mode;
        TestEqual(FString::Printf(TEXT("temperament %.2f: a bear placed by the blow defends (chose %s)"),
                                  Temperament, *UEnum::GetValueAsString(PlacedMode)),
                  static_cast<int32>(PlacedMode), static_cast<int32>(EMythicEncounterMode::Defend));
    }

    Info.LastSensedStimuli[Damage].MarkExpired();
    TestFalse(TEXT("a forgotten blow no longer places the attacker"), AMythicAIController::IsSightedOrStruck(Info));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArmedNPCFightsUnlessBeatenTest,
                                 "Mythic.AI.Encounter.ArmedNPCFightsUnlessBeaten",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Ordinary NPCs are built far weaker than players and must still fight them; only a beaten, outnumbered one breaks off. */
bool FMythicArmedNPCFightsUnlessBeatenTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const FMythicArmedResponseTuning &Rules = Tuning.ArmedResponse;
    const FMythicCombatPressureSnapshot Player = MythicEncounterTestsLocal::FreshPlayerSnapshot();
    const FMythicCombatPressureSnapshot NPC = MythicEncounterTestsLocal::NormalNPCSnapshot();
    const float HealthShare = Player.ExpectedDamagePerHit / NPC.MaximumHealth;
    const auto Condition = [&Rules, &Tuning](const FMythicCombatPressureSnapshot &Snapshot, float HealthFraction, float Strain) {
        return MythicEncounterTestsLocal::FighterCondition(Snapshot, HealthFraction, Strain, Rules.CapabilityExponent, Tuning);
    };
    const FMythicEncounterCondition Attacker = Condition(Player, 1.0f, MythicEncounter::AttackerStrain(HealthShare, false, Tuning));
    const FMythicEncounterCondition SecondPlayer = Condition(Player, 1.0f, 0.0f);
    const FMythicEncounterCondition Fresh = Condition(NPC, 1.0f - HealthShare, MythicEncounter::VictimStrain(HealthShare, Tuning));
    const FMythicEncounterCondition Beaten = Condition(NPC, 0.2f, MythicEncounter::VictimStrain(0.4f, Tuning));
    TestTrue(TEXT("the player reads as the stronger fighter"), Attacker.Strength > Fresh.Strength);

    // Read the way the controller reads a fight with an attacker whose blow it still remembers.
    const auto AssessStruck = [&Rules, &Tuning](const FMythicEncounterCondition &Own, float OpposingStrength) {
        return MythicEncounter::Assess(Rules.StruckThreat, FMath::Max(1.0f - Own.Readiness, Own.Strain), Own.Strength,
                                       OpposingStrength, Tuning);
    };
    const FMythicEncounterAssessment Lone = AssessStruck(Fresh, Attacker.Strength);
    const FMythicEncounterAssessment Outnumbered =
        AssessStruck(Beaten, Attacker.Strength + SecondPlayer.Strength * Rules.HostileSupportAtContact);

    const EMythicArmedResponse PreviousResponses[] = {
        EMythicArmedResponse::None, EMythicArmedResponse::Commit,
        EMythicArmedResponse::Watch, EMythicArmedResponse::Retreat};
    for (const EMythicArmedResponse Previous : PreviousResponses) {
        const int32 PreviousIndex = static_cast<int32>(Previous);
        TestEqual(FString::Printf(TEXT("previous response %d: a healthy lone NPC struck by a fresh player fights (advantage %.2f, "
                                       "risk %.2f)"), PreviousIndex, Lone.Advantage, Lone.Risk),
                  static_cast<int32>(ChooseMythicArmedResponse(Lone, Fresh.Readiness, Previous, Tuning)),
                  static_cast<int32>(EMythicArmedResponse::Commit));
        TestEqual(FString::Printf(TEXT("previous response %d: a badly hurt, outnumbered NPC breaks off (advantage %.2f, risk %.2f)"),
                                  PreviousIndex, Outnumbered.Advantage, Outnumbered.Risk),
                  static_cast<int32>(ChooseMythicArmedResponse(Outnumbered, Beaten.Readiness, Previous, Tuning)),
                  static_cast<int32>(EMythicArmedResponse::Retreat));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEncounterStrainTest,
                                 "Mythic.AI.Encounter.StrainFollowsHealthLost",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEncounterStrainTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const float Scratch = MythicEncounter::VictimStrain(0.01f, Tuning);
    const float Mauling = MythicEncounter::VictimStrain(0.5f, Tuning);
    TestTrue(TEXT("a blow that takes 1% of health barely strains"), Scratch < 0.02f);
    TestTrue(TEXT("strain grows with the share of health lost"), Mauling > 20.0f * Scratch);
    TestEqual(TEXT("no health lost, no strain"), MythicEncounter::VictimStrain(0.0f, Tuning), 0.0f);
    TestEqual(TEXT("strain recovers fully over the recovery time"),
              MythicEncounter::DecayStrain(1.0f, Tuning.Strain.RecoverySeconds, Tuning), 0.0f, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("a kill strains the attacker more than a hit"),
             MythicEncounter::AttackerStrain(0.2f, true, Tuning) > MythicEncounter::AttackerStrain(0.2f, false, Tuning));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHerdThreatTest,
                                 "Mythic.AI.Encounter.HerdThreatFollowsHealthLost",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHerdThreatTest::RunTest(const FString &Parameters) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const float Graze = MythicEncounter::HerdThreatFromWound(0.01f, Tuning);
    TestTrue(TEXT("a graze that takes 1% of health barely alarms the herd"), Graze < 0.05f);
    TestTrue(TEXT("herd threat grows with the share of health lost"), MythicEncounter::HerdThreatFromWound(0.5f, Tuning) > 20.0f * Graze);
    TestEqual(TEXT("no health lost, no herd threat"), MythicEncounter::HerdThreatFromWound(0.0f, Tuning), 0.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEncounterTuningAuthoredTest,
                                 "Mythic.AI.Encounter.TuningIsAuthoredData",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Every encounter number is a settings row with an authored default; a row left at zero silently disables a rule. */
bool FMythicEncounterTuningAuthoredTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const FStructProperty *Property = FindFProperty<FStructProperty>(UMythicCombatSettings::StaticClass(),
                                                                     GET_MEMBER_NAME_CHECKED(UMythicCombatSettings, Encounter));
    if (!TestNotNull(TEXT("Encounter is a reflected settings struct"), Property)) {
        return false;
    }
    TestTrue(TEXT("Encounter is config-backed and designer-editable"), Property->HasAllPropertyFlags(CPF_Config | CPF_Edit));
    TestTrue(TEXT("AI reads the authored encounter settings"), &MythicEncounter::GetTuning() == &Settings->Encounter);

    TArray<FString> Unauthored;
    int32 Rows = 0;
    MythicEncounterTestsLocal::CountAuthoredRows(*Property->Struct, Property->ContainerPtrToValuePtr<void>(Settings), TEXT("Encounter"),
                                                 Unauthored, Rows);
    AddInfo(FString::Printf(TEXT("%d encounter rows, %d unauthored"), Rows, Unauthored.Num()));
    TestTrue(TEXT("encounter tuning has rows"), Rows > 0);
    for (const FString &Name : Unauthored) {
        AddError(FString::Printf(TEXT("%s has no authored default"), *Name));
    }
    return true;
}

#endif
