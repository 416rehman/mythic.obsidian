#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/ConfigCacheIni.h"
#include "Settings/MythicDirectorSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "World/Camping/MythicCampsiteSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/GameDirector/MythicPacingDirectorSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAvengerSubsystem.h"
#include "World/LivingWorld/Bounty/MythicBountySubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDirectorSettingsTest, "Mythic.Settings.OneSectionPerOwner.Director",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDirectorSettingsTest::RunTest(const FString &) {
    const auto &Director = UMythicDirectorSettings::Get();
    UClass *Owner = Director.GetClass();
    const FString Section = Owner->GetPathName();
    TestTrue(TEXT("Director is a Game settings section"), Owner->ClassConfigName == NAME_Game
        && Owner->HasAnyClassFlags(CLASS_DefaultConfig) && Director.GetCategoryName() == NAME_Game);
#if WITH_EDITOR
    TestEqual(TEXT("the editor identifies the Director"), Director.GetSectionText().ToString(), FString(TEXT("Mythic Director")));
#endif
    TestNull(TEXT("UMythicDeveloperSettings is retired"),
        FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/Mythic.MythicDeveloperSettings"))));
    TArray<UClass *> Sections;
    GetDerivedClasses(UDeveloperSettings::StaticClass(), Sections, true);
    for (TFieldIterator<FProperty> It(Owner); It; ++It) {
        if (It->GetOwnerStruct() != Owner) continue;
        const FString Key = It->GetName();
        FString Data;
        TestTrue(*FString::Printf(TEXT("%s is authored on the Director"), *Key),
            It->HasAllPropertyFlags(CPF_Config | CPF_Edit) && GConfig->GetString(*Section, *Key, Data, GGameIni)
            && !Data.IsEmpty());
        for (const UClass *Other : Sections) {
            if (Other == Owner || Other->GetOutermost() != Owner->GetOutermost() || !Other->HasAnyClassFlags(CLASS_Native)
                || Other->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
            FString Extra;
            TestFalse(*FString::Printf(TEXT("%s also owns %s"), *Other->GetName(), *Key),
                Other->FindPropertyByName(It->GetFName()) || GConfig->GetString(*Other->GetPathName(), *Key, Extra, GGameIni));
        }
    }

    const auto *Sample = Director.PacingCadence();
    const auto &Bounty = Director.BountyHunters;
    if (!TestTrue(TEXT("pacing has positive intervals and a real recovery band"),
        Sample && Sample->IntervalSeconds > 0. && Director.PacingWindowSeconds >= Sample->IntervalSeconds
        && Director.Pacing.LowIntensityThreshold < Director.Pacing.HighIntensityThreshold
        && Director.Pacing.LowHealthPct < Director.Pacing.RecoveredHealthPct)) return false;
    if (Director.bEnableBountyHunters) {
        TestTrue(TEXT("bounty hunters have an authored type and threat tiers"),
            Bounty.HunterAssignment.IsValid() && !Bounty.TierThresholds.IsEmpty());
        for (int32 Index = 0; Index < Bounty.TierThresholds.Num(); ++Index) {
            TestEqual(TEXT("each pursuit threshold opens the right tier"),
                MythicBounty::ResolveBountyTier(Bounty.TierThresholds[Index], Bounty.TierThresholds), Index);
        }
    }
    TestTrue(TEXT("a farm at the warning threshold gets the authored raid size"), !Director.bEnableFarmRaids
        || (Director.FarmRaids.RaidAssignment.IsValid() && Director.FarmRaids.FarmRaidThreshold > 0.f
        && FMythicRegionalPressureRules::RaidPackCount(Director.FarmRaids.FarmRaidThreshold,
            Director.FarmRaids.FarmRaidThreshold, Director.FarmRaids.RaidBaseCount, Director.FarmRaids.RaidMaxCount)
            == Director.FarmRaids.RaidBaseCount));
    TestTrue(TEXT("enabled hunts have targets"), !Director.bEnableApexHunts || !Director.ApexHunts.Targets.IsEmpty());
    TestTrue(TEXT("camp safety still suppresses ambushes"),
        MythicCampsite::ComputeAmbushChance(0, Director.CampEvents) == 0.f);

    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    UWorld *World = Game->GetWorld();
    auto *Pacing = World->GetSubsystem<UMythicPacingDirectorSubsystem>();
    auto *Camps = World->GetSubsystem<UMythicCampsiteSubsystem>();
    TestTrue(TEXT("the authority reads the same pacing policy as the rule kernel"),
        Pacing && &Pacing->GetConfig() == &Director.Pacing);
    TestTrue(TEXT("the event that interrupts sleep uses the loaded camp policy"),
        Camps && &Camps->GetEventConfig() == &Director.CampEvents);
    TestEqual(TEXT("hunter creation follows the shipped switch"),
        World->GetSubsystem<UMythicBountySubsystem>() != nullptr, Director.bEnableBountyHunters);
    TestEqual(TEXT("avenger creation follows the shipped switch"),
        World->GetSubsystem<UMythicAvengerSubsystem>() != nullptr, Director.bEnableAvengers);
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (Pacing && TestNotNull(TEXT("the pacing cadence has a Clock"), Clock)) {
        const float Before = Pacing->GetState().TimeInPhase;
        const double Start = Clock->GetWorldTime();
        Clock->SetPaused(true);
        World->Tick(LEVELTICK_All, static_cast<float>(Sample->IntervalSeconds));
        TestEqual(TEXT("a pause holds pacing"), Pacing->GetState().TimeInPhase, Before);
        Clock->SetPaused(false);
        Clock->SetTimespan(GetDefault<UMythicClockSettings>()->GetTimespan(Start + Sample->IntervalSeconds));
        World->Tick(LEVELTICK_All, 0.f);
        const float Elapsed = static_cast<float>(Clock->GetWorldTime() - Start);
        TestTrue(TEXT("pacing consumes the resumed world interval once"),
            FMath::IsNearlyEqual(Pacing->GetState().TimeInPhase, Before + Elapsed));
    }
    DestroyOwnedAbilityTestWorld(Game.Get());
    return true;
}

#endif
