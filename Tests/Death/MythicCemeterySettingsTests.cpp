#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Death/MythicCemeteryRules.h"
#include "World/Death/MythicCemeterySubsystem.h"
#include "World/Death/MythicEpitaph.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCemeteryAuthoredSettingsTest,
    "Mythic.Death.CemeterySettings",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCemeteryAuthoredSettingsTest::RunTest(const FString &) {
    const UMythicWorldSimulationSettings *SimSettings = GetDefault<UMythicWorldSimulationSettings>();
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    if (!TestNotNull(TEXT("world simulation settings available"), SimSettings)
        || !TestNotNull(TEXT("clock settings available"), ClockSettings)) {
        return false;
    }

    const FMythicCemeteryConfig &Authored = SimSettings->Cemetery;
    TestEqual(TEXT("authored NotabilityGate"), Authored.NotabilityGate, 3.0f);
    TestEqual(TEXT("authored GraveSpacing"), Authored.GraveSpacing, 150.0f);
    TestEqual(TEXT("authored GravesPerRow"), Authored.GravesPerRow, 5);
    TestEqual(TEXT("authored MaxGravesPerCemetery"), Authored.MaxGravesPerCemetery, 64);
    TestEqual(TEXT("authored CemeteryAnchorOffset"), Authored.CemeteryAnchorOffset, FVector(2000.0, 2000.0, 0.0));
    TestTrue(TEXT("authored NotableRoleTags include Noble, Merchant, Socialite"),
             Authored.NotableRoleTags.HasTagExact(MythicTestIdentity::NobleRole())
             && Authored.NotableRoleTags.HasTagExact(MythicTestIdentity::MerchantRole())
             && Authored.NotableRoleTags.HasTagExact(MythicTestIdentity::SocialiteRole()));

    TestEqual(TEXT("authored EpitaphTemplates count"), SimSettings->EpitaphTemplates.Num(), 5);
    for (int32 Index = 0; Index < SimSettings->EpitaphTemplates.Num(); ++Index) {
        TestFalse(TEXT("authored epitaph BodyFormat is non-empty"),
                  SimSettings->EpitaphTemplates[Index].BodyFormat.IsEmpty());
    }

    if (!TestNotNull(TEXT("engine exists"), GEngine)) {
        return false;
    }
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld *World = Game->GetWorld();
    UMythicCemeterySubsystem *Cemetery = World ? World->GetSubsystem<UMythicCemeterySubsystem>() : nullptr;
    if (!TestNotNull(TEXT("cemetery subsystem initializes on standalone authority world"), Cemetery)) {
        return false;
    }

    TestEqual(TEXT("cemetery subsystem copies authored NotabilityGate"),
              Cemetery->GetConfig().NotabilityGate, Authored.NotabilityGate);
    TestEqual(TEXT("cemetery subsystem copies authored EpitaphTemplates"),
              Cemetery->GetEpitaphTemplates().Num(), SimSettings->EpitaphTemplates.Num());

    FMythicCemeteryDeathRecord Record;
    Record.DisplayName = FText::FromString(TEXT("Aldric"));
    Record.RoleTag = MythicTestIdentity::NobleRole();
    Record.Faction = MythicTestIdentity::GuardRole();

    const double DayLength = ClockSettings->DayLengthSeconds;
    TestTrue(TEXT("clock DayLengthSeconds is positive"), DayLength > 0.0);

    Record.DeathTime = FMath::Max(0.0, DayLength - 1.0);
    const FString Day1Epitaph = Cemetery->ComposeEpitaph(Record).ToString();
    TestTrue(TEXT("death before first day turnover inscribes day 1"), Day1Epitaph.Contains(TEXT("day 1")));
    TestFalse(TEXT("composed epitaph leaves no unfilled braces"), Day1Epitaph.Contains(TEXT("{")));

    Record.DeathTime = DayLength;
    const FString Day2Epitaph = Cemetery->ComposeEpitaph(Record).ToString();
    TestTrue(TEXT("death at clock DayLengthSeconds inscribes day 2"), Day2Epitaph.Contains(TEXT("day 2")));

    return true;
}

#endif
