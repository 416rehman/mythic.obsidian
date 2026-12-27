#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GAS/Abilities/MythicDamageAction.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Misc/ScopeExit.h"
#include "GAS/MythicEventComponent.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Stats/MythicTags_Stats.h"
#include "GAS/Effects/MythicEffect.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponDamageSourceProvenanceTest,
    "Mythic.Combat.WeaponDamage.SourceProvenance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponDamageSourceProvenanceTest::RunTest(
    const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    AActor *Owner = World->SpawnActor<AActor>();
    UMythicCombatComponent *ASC = FMythicTestBody::Give(*Owner);

    FMythicMassDamageSource Source;
    Source.Capture(*ASC, FGameplayTagContainer(GAS_ABILITY_TYPE_SKILL));
    TestTrue(TEXT("a contact reads the tags of its attack"),
             Source.Tags.HasTagExact(GAS_ABILITY_TYPE_SKILL) && !Source.Tags.HasTagExact(GAS_DEBUFF_WEAKENED));
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_DEBUFF_WEAKENED));
    Source.Refresh(*ASC);
    TestTrue(TEXT("a change before the hit reaches the next contact"),
             Source.Tags.HasTagExact(GAS_DEBUFF_WEAKENED));
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_DEBUFF_WEAKENED));
    Source.Refresh(*ASC);
    TestTrue(TEXT("the attack keeps its own tags when the attacker's change"),
             Source.Tags.HasTagExact(GAS_ABILITY_TYPE_SKILL) && !Source.Tags.HasTagExact(GAS_DEBUFF_WEAKENED));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponDamageDirectTargetDispatchTest,
    "Mythic.Combat.WeaponDamage.DirectTargetDispatch",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponDamageDirectTargetDispatchTest::RunTest(
    const FString & /*Parameters*/) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    auto SpawnCombatActor = [&](const float DamagePerHit, const float MaxHealth) {
        AActor *Actor = World->SpawnActor<AActor>();
        UMythicCombatComponent *ASC = FMythicTestBody::Give(*Actor);
        ASC->SetStatBase(STAT_MAX_HEALTH, MaxHealth);
        UMythicCombatComponent::SeedHealth(*ASC, MaxHealth);
        ASC->SetStatBase(STAT_DAMAGE_PER_HIT, DamagePerHit);
        ASC->SetStatBase(STAT_OUTGOING_DAMAGE_MULTIPLIER, 1.0f);
        ASC->SetStatBase(STAT_INCOMING_DAMAGE_MULTIPLIER, 1.0f);
        return TPair<AActor *, UMythicCombatComponent *>(Actor, ASC);
    };

    const auto [Attacker, AttackerASC] = SpawnCombatActor(40.0f, 100.0f);
    const auto [VictimA, VictimAASC] = SpawnCombatActor(0.0f, 200.0f);
    const auto [VictimB, VictimBASC] = SpawnCombatActor(0.0f, 200.0f);

    int32 DeliveredCount = 0;
    float DeliveredMagnitudeSum = 0.0f;
    UMythicEventComponent::On(*AttackerASC, GAS_EVENT_DMG_DELIVERED).AddLambda(
        [&](const FMythicEventData *Payload) {
            if (Payload) {
                ++DeliveredCount;
                DeliveredMagnitudeSum += Payload->EventMagnitude;
            }
        });

    int32 ReceivedACount = 0;
    int32 ReceivedAItem = INDEX_NONE;
    float ReceivedAMagnitude = 0.0f;
    UMythicEventComponent::On(*VictimAASC, GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&](const FMythicEventData *Payload) {
            if (Payload) {
                ++ReceivedACount;
                ReceivedAMagnitude = Payload->EventMagnitude;
                if (const FHitResult *Hit = Payload->ContextHandle.GetHitResult()) {
                    ReceivedAItem = Hit->Item;
                }
            }
        });

    int32 ReceivedBCount = 0;
    int32 ReceivedBItem = INDEX_NONE;
    float ReceivedBMagnitude = 0.0f;
    UMythicEventComponent::On(*VictimBASC, GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&](const FMythicEventData *Payload) {
            if (Payload) {
                ++ReceivedBCount;
                ReceivedBMagnitude = Payload->EventMagnitude;
                if (const FHitResult *Hit = Payload->ContextHandle.GetHitResult()) {
                    ReceivedBItem = Hit->Item;
                }
            }
        });

    FHitResult HitA(VictimA, nullptr, FVector(10.0, 0.0, 0.0), FVector::BackwardVector);
    HitA.Item = 7;
    FHitResult HitB(VictimB, nullptr, FVector(20.0, 0.0, 0.0), FVector::BackwardVector);
    HitB.Item = 11;

    FMythicDamageAction{*Attacker, *AttackerASC, FGameplayTagContainer::EmptyContainer}.Apply(
        MythicMassHit::MakeWeaponContext(*AttackerASC), {HitA, HitB}, {});

    const float DealtA = 200.0f - VictimAASC->GetHealth();
    const float DealtB = 200.0f - VictimBASC->GetHealth();
    TestTrue(TEXT("first target takes positive damage"), DealtA > 0.0f);
    TestTrue(TEXT("second target takes positive damage"), DealtB > 0.0f);
    TestEqual(TEXT("both targets deliver one DMG_DELIVERED event each"), DeliveredCount, 2);
    TestEqual(TEXT("target A receives one DMG_RECEIVED event"), ReceivedACount, 1);
    TestEqual(TEXT("target B receives one DMG_RECEIVED event"), ReceivedBCount, 1);
    TestEqual(TEXT("target A DMG_RECEIVED keeps its per-target HitResult Item"), ReceivedAItem, 7);
    TestEqual(TEXT("target B DMG_RECEIVED keeps its per-target HitResult Item"), ReceivedBItem, 11);
    TestTrue(TEXT("DMG_RECEIVED magnitude matches health lost on A"),
             FMath::IsNearlyEqual(ReceivedAMagnitude, DealtA, 0.01f));
    TestTrue(TEXT("DMG_RECEIVED magnitude matches health lost on B"),
             FMath::IsNearlyEqual(ReceivedBMagnitude, DealtB, 0.01f));
    TestTrue(TEXT("DMG_DELIVERED magnitudes match shared hit payload sum"),
             FMath::IsNearlyEqual(DeliveredMagnitudeSum, ReceivedAMagnitude + ReceivedBMagnitude, 0.01f));
    return true;
}
