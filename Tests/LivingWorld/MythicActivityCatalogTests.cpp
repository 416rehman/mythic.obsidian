
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Settings/MythicClockSettings.h"
#include "Misc/AutomationTest.h"
#include "World/LivingWorld/Activities/ActivityTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "AI/NPCs/MythicAIController.h"

namespace {
    FMythicActivityContext MakeBaseContext() {
        FMythicActivityContext Ctx;
        Ctx.Role = FGameplayTag();
        Ctx.Biome = EMythicBiome::Plains;
        Ctx.bIsDay = true;
        Ctx.Phase = EMythicSchedulePhase::Work;
        Ctx.bHasNearbyMerchant = false;
        Ctx.NameHash = 0x12345678u;
        return Ctx;
    }
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicActivityCatalogWellFormedTest,
    "Mythic.LivingWorld.Activities.Catalog.WellFormed",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActivityCatalogWellFormedTest::RunTest(const FString &Parameters) {
    const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    const auto Catalog = MythicNpcSpawner::LoadRoles(Factions, MythicNpcSpawner::GetKinds().RoleKind, MythicNpcSpawner::EAudit::References);
    const auto& Activities = Catalog.Activities;

    TestTrue(TEXT("The shipped catalog has activities"), Activities.Num() > 0);

    for (const FMythicActivityDef &A : Activities) {
        TestTrue(TEXT("Activity has a valid tag"), A.ActivityTag.IsValid());
        TestTrue(TEXT("Activity weight is positive"), A.RelativeWeight > 0.0f);
    }

    FMythicActivityContext Hostile;
    Hostile.Role = MythicTestIdentity::BeggarRole();
    Hostile.Biome = EMythicBiome::Desert;
    Hostile.bIsDay = false;
    Hostile.Phase = EMythicSchedulePhase::Travel;
    Hostile.bHasNearbyMerchant = false;
    Hostile.NameHash = 99u;

    int32 EligibleCount = 0;
    for (const FMythicActivityDef &A : Activities) {
        if (MythicActivities::ActivityEligible(A, Hostile)) {
            ++EligibleCount;
        }
    }
    TestTrue(TEXT("At least one always-eligible activity survives a maximally restrictive context"), EligibleCount >= 1);

    const int32 Picked = MythicActivities::PickActivityIndex(Activities, Hostile);
    TestTrue(TEXT("PickActivityIndex succeeds even in a maximally restrictive context"), Activities.IsValidIndex(Picked));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicActivityEligibilityTest,
    "Mythic.LivingWorld.Activities.Eligible.Gates",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActivityEligibilityTest::RunTest(const FString &Parameters) {
    {
        FMythicActivityDef GuardOnly;
        GuardOnly.ActivityTag = MythicTestIdentity::PatrolActivity();
        GuardOnly.EligibleRoles.AddTag(MythicTestIdentity::GuardRole());

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.Role = MythicTestIdentity::GuardRole();
        TestTrue(TEXT("Guard role passes a guard-only activity"), MythicActivities::ActivityEligible(GuardOnly, Ctx));

        Ctx.Role = MythicTestIdentity::FarmerRole();
        TestFalse(TEXT("Farmer role fails a guard-only activity"), MythicActivities::ActivityEligible(GuardOnly, Ctx));

        FMythicActivityDef AnyRole;
        AnyRole.ActivityTag = MythicTestIdentity::WanderActivity();
        Ctx.Role = MythicTestIdentity::FarmerRole();
        TestTrue(TEXT("Empty EligibleRoles accepts any role"), MythicActivities::ActivityEligible(AnyRole, Ctx));
    }

    {
        FMythicActivityDef ForestOnly;
        ForestOnly.ActivityTag = MythicTestIdentity::WanderActivity();
        ForestOnly.EligibleBiomes.Add(EMythicBiome::Forest);

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.Biome = EMythicBiome::Forest;
        TestTrue(TEXT("Forest biome passes a forest-only activity"), MythicActivities::ActivityEligible(ForestOnly, Ctx));
        Ctx.Biome = EMythicBiome::Plains;
        TestFalse(TEXT("Plains biome fails a forest-only activity"), MythicActivities::ActivityEligible(ForestOnly, Ctx));
    }

    {
        FMythicActivityDef Fish;
        Fish.ActivityTag = MythicTestIdentity::FishActivity();
        Fish.bRequiresWaterAdjacent = 1;

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.Biome = EMythicBiome::Wetland;
        TestTrue(TEXT("Wetland satisfies water-adjacency"), MythicActivities::ActivityEligible(Fish, Ctx));
        Ctx.Biome = EMythicBiome::Plains;
        TestFalse(TEXT("Plains fails water-adjacency"), MythicActivities::ActivityEligible(Fish, Ctx));
    }

    {
        FMythicActivityDef DayOnly;
        DayOnly.ActivityTag = MythicTestIdentity::WorkActivity();
        DayOnly.TimeWindow = EMythicActivityTimeWindow::Day;

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.bIsDay = true;
        TestTrue(TEXT("Day passes a day-only activity"), MythicActivities::ActivityEligible(DayOnly, Ctx));
        Ctx.bIsDay = false;
        TestFalse(TEXT("Night fails a day-only activity"), MythicActivities::ActivityEligible(DayOnly, Ctx));

        FMythicActivityDef NightOnly;
        NightOnly.ActivityTag = MythicTestIdentity::RestActivity();
        NightOnly.TimeWindow = EMythicActivityTimeWindow::Night;
        Ctx.bIsDay = false;
        TestTrue(TEXT("Night passes a night-only activity"), MythicActivities::ActivityEligible(NightOnly, Ctx));
        Ctx.bIsDay = true;
        TestFalse(TEXT("Day fails a night-only activity"), MythicActivities::ActivityEligible(NightOnly, Ctx));
    }

    {
        FMythicActivityDef WorkPhase;
        WorkPhase.ActivityTag = MythicTestIdentity::WorkActivity();
        WorkPhase.RequiredPhase = EMythicActivitySchedulePhase::Work;

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.Phase = EMythicSchedulePhase::Work;
        TestTrue(TEXT("Work phase passes a Work-gated activity"), MythicActivities::ActivityEligible(WorkPhase, Ctx));
        Ctx.Phase = EMythicSchedulePhase::Rest;
        TestFalse(TEXT("Rest phase fails a Work-gated activity"), MythicActivities::ActivityEligible(WorkPhase, Ctx));
        Ctx.Phase = EMythicSchedulePhase::Travel;
        TestFalse(TEXT("Travel phase fails a Work-gated activity"), MythicActivities::ActivityEligible(WorkPhase, Ctx));

        FMythicActivityDef AnyPhase;
        AnyPhase.ActivityTag = MythicTestIdentity::WanderActivity();
        Ctx.Phase = EMythicSchedulePhase::Travel;
        TestTrue(TEXT("Any phase accepts Travel"), MythicActivities::ActivityEligible(AnyPhase, Ctx));
        Ctx.Phase = EMythicSchedulePhase::Idle;
        TestTrue(TEXT("Any phase accepts Idle"), MythicActivities::ActivityEligible(AnyPhase, Ctx));
    }

    {
        FMythicActivityDef Barter;
        Barter.ActivityTag = MythicTestIdentity::BarterActivity();
        Barter.bRequiresNearbyMerchant = 1;

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.bHasNearbyMerchant = true;
        TestTrue(TEXT("Nearby merchant passes a barter activity"), MythicActivities::ActivityEligible(Barter, Ctx));
        Ctx.bHasNearbyMerchant = false;
        TestFalse(TEXT("No merchant fails a barter activity"), MythicActivities::ActivityEligible(Barter, Ctx));
    }

    {
        FMythicActivityDef Disabled;
        Disabled.ActivityTag = MythicTestIdentity::WanderActivity();
        Disabled.RelativeWeight = 0.0f;
        TestFalse(TEXT("Zero-weight activity is ineligible"),
                  MythicActivities::ActivityEligible(Disabled, MakeBaseContext()));
    }
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicActivityPickTest,
    "Mythic.LivingWorld.Activities.Pick.EligibleDeterministic",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActivityPickTest::RunTest(const FString &Parameters) {
    const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    const auto Catalog = MythicNpcSpawner::LoadRoles(Factions, MythicNpcSpawner::GetKinds().RoleKind, MythicNpcSpawner::EAudit::References);
    const auto& Activities = Catalog.Activities;

    {
        FMythicActivityContext Ctx = MakeBaseContext();
        const int32 A = MythicActivities::PickActivityIndex(Activities, Ctx);
        const int32 B = MythicActivities::PickActivityIndex(Activities, Ctx);
        TestEqual(TEXT("PickActivityIndex is deterministic for a fixed context"), A, B);
    }

    {
        FMythicActivityContext Ctx;
        Ctx.Role = MythicTestIdentity::FisherRole();
        Ctx.Biome = EMythicBiome::Wetland;
        Ctx.bIsDay = true;
        Ctx.Phase = EMythicSchedulePhase::Work;
        Ctx.bHasNearbyMerchant = false;

        bool bSawFish = false;
        bool bSawWander = false;
        for (uint32 i = 0; i < 256; ++i) {
            Ctx.NameHash = (i + 1) * 2654435761u;
            const int32 Idx = MythicActivities::PickActivityIndex(Activities, Ctx);
            TestTrue(TEXT("Picked index is valid"), Activities.IsValidIndex(Idx));
            if (Activities.IsValidIndex(Idx)) {
                TestTrue(TEXT("Picked activity is eligible"),
                         MythicActivities::ActivityEligible(Activities[Idx], Ctx));
                bSawFish |= (Activities[Idx].ActivityTag == MythicTestIdentity::FishActivity());
                bSawWander |= (Activities[Idx].ActivityTag == MythicTestIdentity::WanderActivity());
            }
        }
        TestTrue(TEXT("Weighted pick reaches Fish over the seed sweep"), bSawFish);
        TestTrue(TEXT("Weighted pick reaches the Wander fallback over the seed sweep"), bSawWander);
    }

    {
        TArray<FMythicActivityDef> Empty;
        const int32 Idx = MythicActivities::PickActivityIndex(Empty, MakeBaseContext());
        TestEqual(TEXT("Empty activity array yields INDEX_NONE"), Idx, (int32)INDEX_NONE);
    }

    {
        TArray<FMythicActivityDef> OneGated;
        FMythicActivityDef GuardOnly;
        GuardOnly.ActivityTag = MythicTestIdentity::PatrolActivity();
        GuardOnly.EligibleRoles.AddTag(MythicTestIdentity::GuardRole());
        OneGated.Add(GuardOnly);

        FMythicActivityContext Ctx = MakeBaseContext();
        Ctx.Role = MythicTestIdentity::FarmerRole();
        const int32 Idx = MythicActivities::PickActivityIndex(OneGated, Ctx);
        TestEqual(TEXT("No-eligible-activity context yields INDEX_NONE"), Idx, (int32)INDEX_NONE);
    }
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDayPhaseBoundariesTest,
    "Mythic.Environment.Clock.DayPhaseBoundaries",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDayPhaseBoundariesTest::RunTest(const FString &Parameters) {
    const auto *Clock = GetDefault<UMythicClockSettings>();
    TestEqual(TEXT("06:30 is morning"), Clock->GetDayPhase(6.5f), Morning);
    TestEqual(TEXT("Midnight is night"), Clock->GetDayPhase(0.0f), Night);
    TestFalse(TEXT("5:59 is night"), Clock->GetDayPhase(5.99f) != Night);
    TestTrue(TEXT("6:00 is day (inclusive start)"), Clock->GetDayPhase(6.0f) != Night);
    TestTrue(TEXT("Noon is day"), Clock->GetDayPhase(12.0f) != Night);
    TestTrue(TEXT("19:59 is day"), Clock->GetDayPhase(19.99f) != Night);
    TestFalse(TEXT("20:00 is night (exclusive end)"), Clock->GetDayPhase(20.0f) != Night);
    TestFalse(TEXT("23:00 is night"), Clock->GetDayPhase(23.0f) != Night);
    return true;
}
