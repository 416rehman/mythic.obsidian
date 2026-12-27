
#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayTagsManager.h"
#include "Misc/ScopeExit.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicEventComponent.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Stats/MythicTags_Stats.h"

namespace {

struct FMythicHitFixture {
    UGameInstance *GameInstance = nullptr;
    UMythicCombatComponent *SourceASC = nullptr;
    UMythicCombatComponent *TargetASC = nullptr;
};

// Dodge and shield stay at zero: either would swallow a hit and skew the ratio.
bool BuildHitFixture(FAutomationTestBase &Test, FMythicHitFixture &Out) {
    if (!Test.TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    Out.GameInstance = NewObject<UGameInstance>(GEngine);
    Out.GameInstance->InitializeStandalone();
    UWorld *World = Out.GameInstance->GetWorld();
    if (!Test.TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    AActor *Source = World->SpawnActor<AActor>();
    Out.SourceASC = FMythicTestBody::Give(*Source);
    Out.SourceASC->SetStatBase(STAT_POWER, 1.0f);
    Out.SourceASC->SetStatBase(STAT_DAMAGE_PER_HIT, 10.0f);

    AActor *Target = World->SpawnActor<AActor>();
    Out.TargetASC = FMythicTestBody::Give(*Target);
    Out.TargetASC->SetStatBase(STAT_MAX_HEALTH, 1000.0f);
    UMythicCombatComponent::SeedHealth(*Out.TargetASC, 1000.0f);
    Out.TargetASC->SetStatBase(STAT_MAX_SHIELD, 0.0f);
    UMythicCombatComponent::SeedShield(*Out.TargetASC, 0.0f);
    Out.TargetASC->SetStatBase(STAT_DODGE_CHANCE, 0.0f);
    return true;
}

// Lands one hit and returns the damage the target reported on Dmg.Received.
float DealHit(FMythicHitFixture &Fixture, const FMythicEffectContextHandle &Context) {
    float Received = 0.0f;
    const FDelegateHandle Handle =
        UMythicEventComponent::On(*Fixture.TargetASC, GAS_EVENT_DMG_RECEIVED).AddLambda(
            [&Received](const FMythicEventData *Payload) {
                Received = Payload ? Payload->EventMagnitude : 0.0f;
            });
    MythicMassHit::ActorHitsActor(*Fixture.SourceASC, *Fixture.TargetASC->GetAvatarActor(), Context);
    UMythicEventComponent::On(*Fixture.TargetASC, GAS_EVENT_DMG_RECEIVED).Remove(Handle);
    return Received;
}

// The same bit archives replication uses, with no package map: the context under test carries no actors.

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneHitMultiplierExecutionTest,
    "Mythic.GAS.RuneHit.MultiplierScalesExecution",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneHitMultiplierExecutionTest::RunTest(const FString &Parameters) {
    FMythicHitFixture Fixture;
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!BuildHitFixture(*this, Fixture)) {
        return false;
    }

    // The weapon roll is uniform over [DamagePerHit, DamagePerHit x Max]. Pinning Max to 1 makes both hits roll
    // the same number, so the ratio between them is the multiplier and nothing else.
    TGuardValue<float> FlatRoll(GetMutableDefault<UMythicCombatSettings>()->WeaponDamageMaximumMultiplier, 1.0f);

    FMythicEffectContextHandle Plain = Fixture.SourceASC->MakeEffectContext();
    FMythicEffectContextHandle Empowered = Fixture.SourceASC->MakeEffectContext();
    if (!TestNotNull(TEXT("the hit carries a Mythic context"),
                     Plain.Get())) {
        return false;
    }
    TestEqual(TEXT("a fresh context is neutral"),
              UMythicEffectContextLibrary::GetBonusDamageMultiplier(Plain), 1.0f);

    // Through the Blueprint wrappers, handle by value: it shares the context, so the write has to land on the
    // object the strike reads.
    for (const auto &Handle : {Plain, Empowered}) {
        Handle.Get()->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    }
    UMythicEffectContextLibrary::SetBonusDamageMultiplier(Empowered, 6.0f);
    UMythicEffectContextLibrary::AddHitTag(Empowered, GAS_HIT_RUNE_FIRSTSTRIKE);
    TestEqual(TEXT("the by-value handle wrote through to the shared context"),
              UMythicEffectContextLibrary::GetBonusDamageMultiplier(Empowered), 6.0f);
    TestTrue(TEXT("the hit tag rides the same context"),
             Empowered.Get()->GetHitTags().HasTagExact(GAS_HIT_RUNE_FIRSTSTRIKE));

    const float HealthBefore = Fixture.TargetASC->GetHealth();
    const float Baseline = DealHit(Fixture, Plain);
    const float Boosted = DealHit(Fixture, Empowered);
    const float HealthAfter = Fixture.TargetASC->GetHealth();

    if (!TestTrue(TEXT("the baseline hit landed"), Baseline > 0.0f)) {
        return false;
    }
    TestEqual(TEXT("a x6 context deals six times the identical hit"), Boosted, Baseline * 6.0f, Baseline * 0.001f);
    TestEqual(TEXT("both hits reached health, not only the event"), HealthBefore - HealthAfter, Baseline + Boosted, 0.01f);

    AddInfo(FString::Printf(TEXT("baseline %.3f, empowered %.3f, ratio %.4f, health %.1f -> %.1f"),
                            Baseline, Boosted, Baseline > 0.0f ? Boosted / Baseline : 0.0f, HealthBefore, HealthAfter));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneHitContextDuplicateTest,
    "Mythic.GAS.RuneHit.DuplicatePreservesFields",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneHitContextDuplicateTest::RunTest(const FString &Parameters) {
    const auto Handle = FMythicEffectContextHandle::Make();
    auto *Original = Handle.Get();
    Original->SetBonusDamageMultiplier(6.0f);
    Original->AddHitTag(GAS_HIT_RUNE_FIRSTSTRIKE);

    // An area action duplicates the swing's context once per target. A rune that wrote into the shared
    // context on Dmg.Pre has to reach every copy.
    const FMythicEffectContextHandle CopyHandle = Handle.Duplicate();
    FMythicEffectContext *Copy = CopyHandle.Get();
    if (!TestNotNull(TEXT("the duplicate holds a context"), Copy)) {
        return false;
    }
    TestTrue(TEXT("the duplicate is a new object"), Copy != Original);
    TestEqual(TEXT("the multiplier was copied"), Copy->GetBonusDamageMultiplier(), 6.0f);
    TestTrue(TEXT("the hit tag was copied"), Copy->GetHitTags().HasTagExact(GAS_HIT_RUNE_FIRSTSTRIKE));

    // Per-target results are written after the split. They must stay with their copy.
    Copy->SetBonusDamageMultiplier(1.0f);
    Copy->AddHitTag(GAS_HIT_CRITICAL);
    TestEqual(TEXT("writing the copy leaves the original's multiplier alone"), Original->GetBonusDamageMultiplier(), 6.0f);
    TestFalse(TEXT("and its hit tags"), Original->GetHitTags().HasTagExact(GAS_HIT_CRITICAL));

    TestEqual(TEXT("an empty handle reads as neutral"),
              UMythicEffectContextLibrary::GetBonusDamageMultiplier(FMythicEffectContextHandle()), 1.0f);

    return true;
}
