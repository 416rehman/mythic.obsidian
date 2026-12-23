
#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/MythicCombatComponent.h"
#include "Tests/Combat/MythicTestBody.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicReviveLatchTest,
    "Mythic.Combat.ReviveLatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReviveLatchTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };

    AActor *Target = World->SpawnActor<AActor>();
    auto *ASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Target);
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();

    ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.0f);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 100.0f);

    FMythicTestBody::Hurt(*ASC, 30.0f);
    TestEqual(TEXT("a normal hit takes health"), Life->GetHealth(), 70.0f);

    // Drop to zero: the latch is what stops a corpse from being hit again.
    FMythicTestBody::Hurt(*ASC, 200.0f);
    TestEqual(TEXT("lethal damage empties health"), Life->GetHealth(), 0.0f);

    UMythicAttributeSet_Life::SeedHealth(*ASC, 50.0f);

    FMythicTestBody::Hurt(*ASC, 20.0f);
    TestEqual(TEXT("a revived target can be damaged again"),
              Life->GetHealth(), 30.0f);

    // Restoring to zero must NOT clear the latch: that would make a corpse damageable.
    FMythicTestBody::Hurt(*ASC, 500.0f);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 0.0f);
    TestFalse(TEXT("a target still at zero stays latched"), FMythicTestBody::Hurt(*ASC, 10.0f));

    return true;
}
