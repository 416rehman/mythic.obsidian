
#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicEventComponent.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicShieldOnHitTest,
    "Mythic.Combat.ShieldOnHit",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicShieldOnHitTest::RunTest(const FString &Parameters) {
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

    AActor *Source = World->SpawnActor<AActor>();
    UMythicCombatComponent *SourceASC = FMythicTestBody::Give<UMythicAttributeSet_Offense>(*Source);
    SourceASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetPowerAttribute(), 1.0f);
    SourceASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 10.0f);

    AActor *Target = World->SpawnActor<AActor>();
    UMythicCombatComponent *TargetASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Target);
    TargetASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.0f);
    UMythicAttributeSet_Life::SeedHealth(*TargetASC, 100.0f);
    // Far more shield than the hit can possibly be, so nothing reaches health.
    TargetASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(), 100000.0f);
    UMythicAttributeSet_Defense::SeedShield(*TargetASC, 100000.0f);

    int32 ReceivedCount = 0;
    float ReceivedMagnitude = 0.0f;
    UMythicEventComponent::On(*TargetASC, GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&ReceivedCount, &ReceivedMagnitude](const FGameplayEventData *Payload) {
            ++ReceivedCount;
            ReceivedMagnitude = Payload ? Payload->EventMagnitude : 0.0f;
        });

    TestTrue(TEXT("the hit is accepted"), MythicMassHit::ActorHitsActor(*SourceASC, *Target));

    const float ShieldLeft = TargetASC->GetSet<UMythicAttributeSet_Defense>()->GetShield();
    const float HealthLeft = TargetASC->GetSet<UMythicAttributeSet_Life>()->GetHealth();
    const float Absorbed = 100000.0f - ShieldLeft;

    TestTrue(TEXT("the shield absorbed the hit"), Absorbed > 0.0f);
    TestEqual(TEXT("no health was lost"), HealthLeft, 100.0f);

    // Every on-hit effect of the attacker's build starts from this event, even when a shield took the whole hit.
    TestEqual(TEXT("a fully absorbed hit still reports damage received"), ReceivedCount, 1);
    TestEqual(TEXT("the reported magnitude is the damage the hit dealt, not the health it took"),
              ReceivedMagnitude, Absorbed, 0.01f);

    return true;
}
