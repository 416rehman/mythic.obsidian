#include "Misc/AutomationTest.h"

#include "Knowledge/MythicCodexTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Settings/MythicDirectorSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBestiaryKeyTest,
                                 "Mythic.Knowledge.BestiaryKey",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBestiaryKeyTest::RunTest(const FString &) {
    const auto& Roles = MythicNpcSpawner::GetRoles();
    const auto& Director = UMythicDirectorSettings::Get();
    for (const auto Key : {Director.CampEvents.AmbushAssignment, Director.FarmRaids.RaidAssignment}) {
        const auto* Job = Roles.FindAssignment(Key);
        if (!TestNotNull(TEXT("Bandit dispatch resolves its assignment"), Job)) return false;
        FGameplayTagContainer Tags;
        Tags.AddTag(Job->Assignment);
        Tags.AddTag(Job->Bestiary);
        TestEqual(TEXT("Each bandit assignment credits its authored page"),
            FMythicBestiaryRules::MakeBestiaryKeyFromOwnedTags(Tags), FGameplayTag::RequestGameplayTag(TEXT("Codex.Bestiary.Npc.Bandit")));
    }
    return true;
}

#endif
