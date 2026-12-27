
#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicEventComponent.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Stats/MythicTags_Stats.h"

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
    UMythicCombatComponent *SourceASC = FMythicTestBody::Give(*Source);
    SourceASC->SetStatBase(STAT_POWER, 1.0f);
    SourceASC->SetStatBase(STAT_DAMAGE_PER_HIT, 10.0f);

    AActor *Target = World->SpawnActor<AActor>();
    UMythicCombatComponent *TargetASC = FMythicTestBody::Give(*Target);
    TargetASC->SetStatBase(STAT_MAX_HEALTH, 100.0f);
    UMythicCombatComponent::SeedHealth(*TargetASC, 100.0f);
    // Far more shield than the hit can possibly be, so nothing reaches health.
    TargetASC->SetStatBase(STAT_MAX_SHIELD, 100000.0f);
    UMythicCombatComponent::SeedShield(*TargetASC, 100000.0f);

    int32 ReceivedCount = 0;
    float ReceivedMagnitude = 0.0f;
    UMythicEventComponent::On(*TargetASC, GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&ReceivedCount, &ReceivedMagnitude](const FMythicEventData *Payload) {
            ++ReceivedCount;
            ReceivedMagnitude = Payload ? Payload->EventMagnitude : 0.0f;
        });

    TestTrue(TEXT("the hit is accepted"), MythicMassHit::ActorHitsActor(*SourceASC, *Target));

    const float ShieldLeft = TargetASC->GetShield();
    const float HealthLeft = TargetASC->GetHealth();
    const float Absorbed = 100000.0f - ShieldLeft;

    TestTrue(TEXT("the shield absorbed the hit"), Absorbed > 0.0f);
    TestEqual(TEXT("no health was lost"), HealthLeft, 100.0f);

    // Every on-hit effect of the attacker's build starts from this event, even when a shield took the whole hit.
    TestEqual(TEXT("a fully absorbed hit still reports damage received"), ReceivedCount, 1);
    TestEqual(TEXT("the reported magnitude is the damage the hit dealt, not the health it took"),
              ReceivedMagnitude, Absorbed, 0.01f);

    return true;
}
