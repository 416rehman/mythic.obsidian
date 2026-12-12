#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Creatures/MythicCreatureAIController.h"
#include "Mass/Processors/CreatureSpawnerProcessor.h"
#include "Settings/MythicDeveloperSettings.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/LivingWorldSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCreatureEcologyAuthoringTest, "Mythic.LivingWorld.CreatureEcology.AuthoredInteractions",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCreatureEcologyAuthoringTest::RunTest(const FString &) {
    const auto *Developer = GetDefault<UMythicDeveloperSettings>();
    const auto *Settings = Developer->LivingWorldSettings.LoadSynchronous();
    const UDataTable *SpeciesTable = Settings ? Settings->CreatureSpeciesTable.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("The project config resolves its authored animal species"), SpeciesTable)
        || !TestTrue(TEXT("The species table uses the creature species row"), SpeciesTable->GetRowStruct() == FMythicCreatureSpeciesRow::StaticStruct())) {
        return false;
    }
    TArray<const FMythicCreatureSpeciesRow *> Species;
    TMap<FGameplayTag, uint8> Ids;
    SpeciesTable->ForeachRow<FMythicCreatureSpeciesRow>(TEXT("Creature ecology test"),
        [&Species, &Ids](const FName &, const FMythicCreatureSpeciesRow &Row) {
            Species.Add(&Row);
            Ids.Add(Row.SpeciesTag, Row.SpeciesId);
        });
    const auto SpeciesId = [&Ids](const TCHAR *Tag) {
        return Ids.FindRef(FGameplayTag::RequestGameplayTag(FName(Tag)));
    };
    const uint8 Wolf = SpeciesId(TEXT("Creature.Species.Wolf"));
    const uint8 Bear = SpeciesId(TEXT("Creature.Species.Bear"));
    const uint8 Deer = SpeciesId(TEXT("Creature.Species.Deer"));
    const uint8 Cow = SpeciesId(TEXT("Creature.Species.Cow"));
    const uint8 Fox = SpeciesId(TEXT("Creature.Species.Fox"));
    const uint8 Chicken = SpeciesId(TEXT("Creature.Species.Chicken"));
    const uint8 PlainsBoar = SpeciesId(TEXT("Creature.Species.Boar.Plains"));
    const uint8 WetlandBoar = SpeciesId(TEXT("Creature.Species.Boar.Wetland"));
    if (!TestTrue(TEXT("The tested species all have nonzero IDs"), Wolf && Bear && Deer && Cow && Fox && Chicken && PlainsBoar && WetlandBoar)) {
        return false;
    }

    FMythicCreatureAggressionMatrix Matrix;
    Matrix.Build(Settings->CreatureAggressionMatrix.LoadSynchronous(), Species, Developer->CreatureInteractionRules);
    constexpr uint8 Human = FMythicCreatureAggressionMatrix::HumanoidTarget;
    TestTrue(TEXT("A wolf sees a deer as prey and the deer sees a threat"), Matrix.Get(Wolf, Deer).Predation > .8f
        && Matrix.Get(Deer, Wolf).Threat > .8f && Matrix.Get(Deer, Wolf).Predation == 0.0f);
    TestTrue(TEXT("Wolves and bears compete with unequal risk"), Matrix.Get(Wolf, Bear).Competition > 0.0f
        && Matrix.Get(Bear, Wolf).Competition > 0.0f && Matrix.Get(Wolf, Bear).Threat > Matrix.Get(Bear, Wolf).Threat);
    TestTrue(TEXT("Predation spans wild and livestock species"), Matrix.Get(Wolf, Cow).Predation > 0.0f
        && Matrix.Get(Fox, Chicken).Predation > 0.0f && Matrix.Get(Chicken, Fox).Threat > .8f);
    TestTrue(TEXT("Humans are risky to wild animals and neutral to cattle"), Matrix.Get(Deer, Human).Threat > 0.0f
        && Matrix.Get(Cow, Human).Threat == 0.0f && Matrix.Get(Wolf, Human).Competition > 0.0f);
    TestTrue(TEXT("Parent tags cover both boar habitat variants"), Matrix.Get(Wolf, PlainsBoar).Predation > 0.0f
        && Matrix.Get(Wolf, PlainsBoar).Predation == Matrix.Get(Wolf, WetlandBoar).Predation);
    TestTrue(TEXT("Hunter indexing uses authored predation"), Matrix.Hunts(Wolf) && Matrix.Hunts(Bear) && !Matrix.Hunts(Deer) && !Matrix.Hunts(Cow));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildlifeDiversityTest, "Mythic.LivingWorld.CreatureEcology.WildlifeDiversity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWildlifeDiversityTest::RunTest(const FString &) {
    FMythicCreatureSpeciesRow Prey;
    Prey.SpeciesId = 1;
    Prey.SpawnWeight = 3.0f;
    FMythicCreatureSpeciesRow Predator;
    Predator.SpeciesId = 2;
    Predator.SpawnWeight = 0.5f;
    FMythicCreatureSpeciesRow Disabled;
    Disabled.SpeciesId = 3;
    Disabled.SpawnWeight = 0.0f;
    const FMythicCreatureSpeciesRow *Eligible[] = {&Prey, &Predator, &Disabled};
    const FMythicWildSpeciesCount EstablishedHerd[] = {{1, 4}};
    const FMythicWildSpeciesCount EstablishedPredator[] = {{2, 1}};

    FRandomStream First(9231);
    FRandomStream Replay(9231);
    TSet<uint8> SpeciesOnOpenGround;
    for (int32 Index = 0; Index < 64; ++Index) {
        const auto *Picked = UMythicCreatureSpawnerProcessor::PickWildSpecies(Eligible, {}, 0.0f, First);
        if (!TestTrue(TEXT("A seeded sequence reproduces the same species without selecting disabled rows"),
                Picked && Picked != &Disabled && Picked == UMythicCreatureSpawnerProcessor::PickWildSpecies(Eligible, {}, 0.0f, Replay))) {
            return false;
        }
        SpeciesOnOpenGround.Add(Picked->SpeciesId);
    }
    TestEqual(TEXT("Both weighted species are possible in an empty cell"), SpeciesOnOpenGround.Num(), 2);
    TestTrue(TEXT("A single-species herd can receive a predator on refill"),
        UMythicCreatureSpawnerProcessor::PickWildSpecies(Eligible, EstablishedHerd, 0.0f, First) == &Predator);
    TestTrue(TEXT("A cell with just a predator can receive prey on refill"),
        UMythicCreatureSpawnerProcessor::PickWildSpecies(Eligible, EstablishedPredator, 0.0f, First) == &Prey);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEncounterAssessmentTest, "Mythic.LivingWorld.Encounter.Assessment",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEncounterAssessmentTest::RunTest(const FString &) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const FMythicEncounterAssessment Even = MythicEncounter::Assess(.6f, 0.0f, 1.0f, 1.0f, Tuning);
    const FMythicEncounterAssessment Supported = MythicEncounter::Assess(.6f, 0.0f, 2.0f, 1.0f, Tuning);
    const FMythicEncounterAssessment Outnumbered = MythicEncounter::Assess(.6f, 0.0f, 1.0f, 2.0f, Tuning);
    TestTrue(TEXT("Relative strength reverses the advantage and risk for the same perceived threat"),
        Supported.Advantage > Even.Advantage && Even.Advantage > Outnumbered.Advantage
        && Supported.Risk < Even.Risk && Even.Risk < Outnumbered.Risk);
    TestTrue(TEXT("Pressure raises risk without changing the opposing side's strength"),
        MythicEncounter::Assess(.6f, .5f, 1.0f, 1.0f, Tuning).Risk > Even.Risk);
    TestEqual(TEXT("Equal calm actors have no risk"), MythicEncounter::Assess(0.0f, 0.0f, 1.0f, 1.0f, Tuning).Risk, 0.0f);
    TestEqual(TEXT("A fight with no known strength has no side advantage"),
        MythicEncounter::Assess(.6f, 0.0f, 0.0f, 0.0f, Tuning).Advantage, 0.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCreatureEncounterChoicesTest, "Mythic.LivingWorld.Encounter.CreatureChoices",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCreatureEncounterChoicesTest::RunTest(const FString &) {
    using Mode = EMythicEncounterMode;
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    FMythicEncounterUtilityInput Rival;
    Rival.bSeen = true;
    Rival.bCanEngage = true;
    Rival.Threat = .60f;
    Rival.Competition = .68f;
    Rival.Aggression = .86f;
    Rival.Proximity = .20f;
    Rival.Risk = MythicEncounter::Assess(Rival.Threat, 0.0f, 1.0f, 1.0f, Tuning).Risk;
    TestTrue(TEXT("Distant rivals with no stake can keep going"),
        ChooseMythicEncounterUtility(Rival, Tuning).Mode == Mode::Idle);

    Rival.Proximity = .90f;
    Rival.bHomeIntrusion = true;
    const auto Supported = MythicEncounter::Assess(Rival.Threat, 0.0f, 2.0f, 0.5f, Tuning);
    Rival.Risk = Supported.Risk;
    Rival.Advantage = Supported.Advantage;
    TestTrue(TEXT("A capable animal can contest a threatened den with enough support"),
        ChooseMythicEncounterUtility(Rival, Tuning).Mode == Mode::Contest);

    const auto Outmatched = MythicEncounter::Assess(Rival.Threat, 0.0f, 0.5f, 2.0f, Tuning);
    Rival.Risk = Outmatched.Risk;
    Rival.Advantage = Outmatched.Advantage;
    Rival.Readiness = .40f;
    TestTrue(TEXT("The same animal can abandon the same den when outmatched"),
        ChooseMythicEncounterUtility(Rival, Tuning).Mode == Mode::Flee);

    FMythicEncounterUtilityInput Prey;
    Prey.bCanEngage = true;
    Prey.bSeen = true;
    Prey.Predation = .85f;
    Prey.Proximity = .58f;
    Prey.Hunger = .83f;
    TestTrue(TEXT("Hunger can drive pursuit of suitable prey"), ChooseMythicEncounterUtility(Prey, Tuning).Mode == Mode::Hunt);
    Prey.Hunger = .10f;
    TestTrue(TEXT("A fed NPC can leave the same prey alone"), ChooseMythicEncounterUtility(Prey, Tuning).Mode == Mode::Idle);
    Prey.Hunger = .83f;
    Prey.bSeen = false;
    Prey.bReported = true;
    TestTrue(TEXT("A report alone cannot start a strike or hunt"), ChooseMythicEncounterUtility(Prey, Tuning).Mode != Mode::Hunt);
    return true;
}

#endif
