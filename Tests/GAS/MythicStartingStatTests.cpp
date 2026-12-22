#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/MythicAttributeProvenance.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#include "Tests/GAS/MythicStartingStatTestTypes.h"
#include "Tests/GAS/MythicStatTestSupport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerStatRecordTest, "Mythic.GAS.PlayerStats.RecordOwnsBase",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** The shipped player effects run twice, through the engine and through the record. Both must give the same character. */
bool FMythicPlayerStatRecordTest::RunTest(const FString &) {
    using namespace MythicStatTest;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().SearchAllAssets(true);
    const auto Xp = UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute();
    const auto *Combat = UProficiencyDefinition::FindByProgressAttribute(Xp);
    const auto *Mode = MythicSessionFixture::GameModeDefaults();
    const UClass *StateClass = Mode ? Mode->PlayerStateClass.Get() : nullptr;
    if (!TestNotNull(TEXT("the game mode names a player state"), StateClass) || !TestNotNull(TEXT("combat has a level track"), Combat)) return false;
    const auto Effects = ReadEffectClasses(StateClass->GetDefaultObject(), TEXT("DefaultGameplayEffects"));

    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { Game->Shutdown(); };
    auto &World = *Game->GetWorld();
    auto &Engine = *MakeAbilitySystemLike(World, *StateClass);
    auto &Player = *MakeAbilitySystemLike(World, *StateClass);
    if (!TestFalse(TEXT("the player has default effects"), Effects.IsEmpty())
        || !ApplyDefaultEffects(*this, TEXT("The engine's player"), Engine, Effects)) return false;
    Player.SetStartingStats(Effects);
    TestTrue(TEXT("the engine holds no effect for it"), Player.GetActiveEffects(FGameplayEffectQuery()).IsEmpty());
    const auto *Record = Player.GetStatRecord();
    if (!TestNotNull(TEXT("the player has a record"), Record)) return false;

    TArray<FGameplayAttribute> Attributes;
    Player.GetAllAttributes(Attributes);
    const auto Compare = [&](const FString &When) {
        for (const auto &Attribute : Attributes) {
            const float Expected = Engine.GetNumericAttribute(Attribute);
            const float Actual = Player.GetNumericAttribute(Attribute);
            float Rule = 0.f;
            if (!FMath::IsNearlyEqual(Actual, Expected, UE_KINDA_SMALL_NUMBER * FMath::Max(1.f, FMath::Abs(Expected)))) {
                AddError(FString::Printf(TEXT("%s: %s is %g, the engine gives %g"), *When, *Attribute.GetName(), Actual, Expected));
            }
            if (Attribute == UMythicAttributeSet_Life::GetMaxHealthAttribute()) {
                TestTrue(When + TEXT(": a hit reads the number the player sees"), Record->Read(Attribute, {}, {}, Rule) && Rule == Actual);
            }
        }
    };
    for (const int32 Level : {1, 2, Combat->MaxLevel / 2, Combat->MaxLevel}) {
        const float Needed = UProficiencyDefinition::CalcCumulativeXPForLevel(Level, Combat);
        for (auto *System : {&Engine, &Player}) {
            System->SetNumericAttributeBase(Xp, 0.f);
            System->SetNumericAttributeBase(Xp, Needed);
        }
        Compare(FString::Printf(TEXT("Level %d"), Level));
    }

    const auto Strength = UMythicAttributeSet_Defense::GetStrengthAttribute();
    const auto Health = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const auto *Base = Record->FindBase(Strength);
    const float Start = Base->Start;
    const float Before[] = {Player.GetNumericAttribute(Strength), Player.GetNumericAttribute(Health)};
    const FMythicPermanentStat Reward{FGuid(1, 0, 0, 0), Strength, EGameplayModOp::AddFinal, Start, EMythicPermanentStatLayer::Progression};
    const FMythicPermanentStat Roll{FGuid(2, 0, 0, 0), Strength, EGameplayModOp::MultiplyAdditive, 1.5f};
    FString Error;
    if (!TestTrue(TEXT("a reward and a worn roll join the record"), Player.SetPermanentStats({Roll, Reward}, Error))) return false;
    TestTrue(TEXT("the reward comes before the gear"), Base->Start == Start && Base->BeforeGear == Start * 2.f && Base->WithGear == Start * 3.f);
    TestEqual(TEXT("the attribute shows the base from the record"), Player.GetNumericAttributeBase(Strength), Base->WithGear);
    TestEqual(TEXT("level growth stays on top"), Player.GetNumericAttribute(Strength), Before[0] + Start * 2.f, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("Max Health follows the added Strength"), Player.GetNumericAttribute(Health) > Before[1]);

    AddExpectedMessagePlain(TEXT("Strength stays at"), ELogVerbosity::Warning);
    Player.SetNumericAttributeBase(Strength, 0.f);
    TestEqual(TEXT("nothing else can write a stat that gear controls"), Player.GetNumericAttributeBase(Strength), Base->WithGear);

    FMythicAttributeBreakdown Breakdown;
    if (!TestTrue(TEXT("the stat explains itself"), Player.ReadAttribute(Strength, Breakdown))) return false;
    TestTrue(TEXT("the breakdown shows the start, the reward and the gear"), Breakdown.BaseOrigin == EMythicAttributeBaseOrigin::Character
        && Breakdown.Start == Start && Breakdown.BeforeGear == Base->BeforeGear && Breakdown.Base == Base->WithGear);
    TestTrue(TEXT("the breakdown names level growth"), Breakdown.Terms.Num() == 1 && Breakdown.Terms[0].bCounts
        && Effects.Contains(Breakdown.Terms[0].Definition->GetClass()) && Breakdown.Stored == Player.GetNumericAttribute(Strength));

    auto Duplicate = Roll;
    Duplicate.SourceGuid = Reward.SourceGuid;
    TestFalse(TEXT("one source cannot count twice"), Player.SetPermanentStats({Reward, Duplicate}, Error));
    TestTrue(TEXT("the error names the stat"), Error.Contains(Strength.GetName()));
    TestEqual(TEXT("a refused change keeps the old gear"), Base->WithGear, Start * 3.f);
    TestTrue(TEXT("the gear comes off"), Player.SetPermanentStats({}, Error));
    Compare(TEXT("Without gear"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStartingStatErrorTest, "Mythic.GAS.PlayerStats.AuthoringErrors",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStartingStatErrorTest::RunTest(const FString &) {
    auto &Rows = GetMutableDefault<UMythicCombatSettings>()->StatContributions.Contributions;
    TGuardValue<TArray<FMythicStatContribution>> Restore(Rows, Rows);
    const auto Strength = UMythicAttributeSet_Defense::GetStrengthAttribute();
    Rows.AddDefaulted_GetRef().SourceStat = Strength;
    Rows.Last().TargetAttribute = Strength;

    struct FCase {
        TSubclassOf<UGameplayEffect> Effect;
        const TCHAR *Expected;
    };
    const FCase Cases[] = {
        {nullptr, TEXT("is empty")},
        {UMythicRuneTestHealMetaEffect::StaticClass(), TEXT("modifier 0 (Healing): Set its operation to Override")},
        {UMythicTestStrengthLoop::StaticClass(), TEXT("modifier 0 (Strength): This stat ends up depending on itself")},
    };
    for (const auto &Case : Cases) {
        FMythicStartingStats Start;
        TArray<FGameplayAttribute> Keys;
        TArray<FText> Errors;
        Start.Read({Case.Effect}, Keys, Errors);
        TestTrue(Case.Expected, Errors.Num() == 1 && Errors[0].ToString().Contains(Case.Expected));
        TestTrue(TEXT("a broken entry changes nothing"), Start.Bases.IsEmpty() && Start.Derived.IsEmpty());
    }
    return true;
}

#endif
