// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRandomSpawnDefinitionIndexTest,
                                 "Mythic.AI.RandomSpawn.DefinitionIndex",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicRandomSpawnDefinitionIndexTest::RunTest(const FString &Parameters) {
    const auto& Catalog = MythicNpcSpawner::GetRoles();
    const auto* Kind = MythicNpcSpawner::GetKinds().RoleKind;
    if (!TestTrue(TEXT("A scheduled kind supplies assignments"), Kind && !Kind->Assignments.IsEmpty())) return false;
    for (const auto& Row : Kind->Assignments) {
        const auto* Job = Catalog.FindAssignment(Row.Assignment);
        if (!TestTrue(TEXT("A request preserves the authored identity"), Job && Job->Assignment == Row.Assignment
            && Job->Tier == (Row.Tier.IsValid() ? Row.Tier : Kind->Body.Tier)
            && Job->Bestiary == (Row.bPracticeTarget || Row.Bestiary.IsValid() ? Row.Bestiary : Kind->Body.Bestiary)
            && Job->SightRadius == (Row.LoseSightRadius > 0.f ? Row.SightRadius : Kind->Body.Sight)
            && Job->Role == Row.Role && Job->Faction == Row.Faction && Job->Name.EqualTo(Row.Name))) return false;
        const auto Group = Row.Assignment.RequestDirectParent();
        const auto Candidates = Catalog.FindCandidates(Group);
        TestTrue(TEXT("The parent can draw this assignment"), Candidates.ContainsByPredicate([&](int32 Index) {
            return Catalog.Assignments[Index].Assignment == Row.Assignment;
        }));
        TestNull(TEXT("A group cannot impersonate an individual assignment"), Catalog.FindAssignment(Group));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSpawnerConfigChainTest,
                                 "Mythic.AI.RandomSpawn.SpawnerConfigChain",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicSpawnerConfigChainTest::RunTest(const FString &Parameters) {
    const auto &Director = UMythicDirectorSettings::Get();

    const auto& Roles = MythicNpcSpawner::GetRoles();

    struct FSlot {
        const TCHAR *Name;
        bool bEnabled;
        FGameplayTag Tag;
    };
    const TArray<FSlot> Slots = {
        {TEXT("BountyHunters.HunterAssignment"), Director.bEnableBountyHunters, Director.BountyHunters.HunterAssignment},
        {TEXT("Avengers.AvengerAssignment"), Director.bEnableAvengers, Director.Avengers.AvengerAssignment},
        {TEXT("CampEvents.AmbushAssignment"), Director.bEnableCampEvents, Director.CampEvents.AmbushAssignment},
        {TEXT("CampEvents.MerchantAssignment"), Director.bEnableCampEvents, Director.CampEvents.MerchantAssignment},
        {TEXT("FarmRaids.RaidAssignment"), Director.bEnableFarmRaids, Director.FarmRaids.RaidAssignment},
    };

    int32 Live = 0;
    for (const FSlot &Slot : Slots) {
        if (Slot.bEnabled) {
            TestTrue(FString::Printf(TEXT("%s: enabled spawner has a content tag"), Slot.Name), Slot.Tag.IsValid());
        }
        if (Slot.Tag.IsValid()) {
            const int32 Count = Roles.FindCandidates(Slot.Tag).Num();
            TestTrue(FString::Printf(TEXT("%s: tag %s reaches at least one authored definition"), Slot.Name, *Slot.Tag.ToString()),
                     Count > 0);
            ++Live;
        }
    }
    AddInfo(FString::Printf(TEXT("%d of %d spawner slots carry a content tag"), Live, Slots.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAttitudeCompositionTest,
                                 "Mythic.AI.Factions.AttitudeComposition",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicAttitudeCompositionTest::RunTest(const FString &Parameters) {
    // The banding contract behind GetTeamAttitudeTowards: relation baseline plus per-NPC delta, banded at
    // the shared +-50 thresholds. Baselines with no delta must reproduce the old relation switch exactly.
    constexpr float Hostile = -50.0f;
    constexpr float Friendly = 50.0f;

    TestEqual(TEXT("Allied baseline bands Friendly"), UMythicFactionDatabase::BandStanding(75.0f, Hostile, Friendly), ETeamAttitude::Friendly);
    TestEqual(TEXT("Friendly baseline bands Friendly"), UMythicFactionDatabase::BandStanding(60.0f, Hostile, Friendly), ETeamAttitude::Friendly);
    TestEqual(TEXT("Neutral baseline bands Neutral"), UMythicFactionDatabase::BandStanding(0.0f, Hostile, Friendly), ETeamAttitude::Neutral);
    TestEqual(TEXT("Unfriendly baseline bands Hostile"), UMythicFactionDatabase::BandStanding(-60.0f, Hostile, Friendly), ETeamAttitude::Hostile);
    TestEqual(TEXT("Hostile baseline bands Hostile"), UMythicFactionDatabase::BandStanding(-75.0f, Hostile, Friendly), ETeamAttitude::Hostile);

    // The delta bends a neutral relation into a stance without flipping bands it should not reach.
    TestEqual(TEXT("Neutral relation + raider's -80 delta bands Hostile"),
              UMythicFactionDatabase::BandStanding(FMath::Clamp(0.0f + -80.0f, -100.0f, 100.0f), Hostile, Friendly), ETeamAttitude::Hostile);
    TestEqual(TEXT("Neutral relation + hunter's +40 delta stays Neutral"),
              UMythicFactionDatabase::BandStanding(FMath::Clamp(0.0f + 40.0f, -100.0f, 100.0f), Hostile, Friendly), ETeamAttitude::Neutral);
    TestEqual(TEXT("Friendly relation + -20 delta drops into Neutral"),
              UMythicFactionDatabase::BandStanding(FMath::Clamp(60.0f + -20.0f, -100.0f, 100.0f), Hostile, Friendly), ETeamAttitude::Neutral);
    TestEqual(TEXT("Hostile relation + -80 delta clamps inside the scale"),
              UMythicFactionDatabase::BandStanding(FMath::Clamp(-75.0f + -80.0f, -100.0f, 100.0f), Hostile, Friendly), ETeamAttitude::Hostile);

    return true;
}

#endif
