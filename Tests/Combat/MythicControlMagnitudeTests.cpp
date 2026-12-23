#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"

#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Tests/Combat/MythicTestBody.h"

namespace {
constexpr float StatusSeconds = 60.0f;

// The shipped status effect with a chosen strength. Each application comes from its own source, so they all stay.
bool ApplyControl(UMythicCombatComponent &Target, const UMythicStatusEffectDefinition &Status, TOptional<float> Magnitude) {
    auto Handle = Target.MakeEffectContext();
    Handle.AddSourceObject(NewObject<UGameplayEffect>());
    const FGameplayEffectSpecHandle Spec(new FGameplayEffectSpec(Status.EffectToApply.GetDefaultObject(), Handle));
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, StatusSeconds);
    Spec.Data->SetDuration(StatusSeconds, true);
    if (Magnitude) Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, *Magnitude);
    return FMythicVitalSchedule::ForStatus(Target, true)->ApplyStatus(Target, Spec, FTimespan::FromSeconds(StatusSeconds), {});
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicControlMagnitudeTest,
    "Mythic.Combat.ControlMagnitude",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicControlMagnitudeTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    ON_SCOPE_EXIT { GameInstance->Shutdown(); };

    using Reg = UMythicStatusRegistry;

    // A target with no ability system, and no control status, is untouched.
    TestEqual(TEXT("no ability system is unscaled"), Reg::GetControlReductionMultiplier(nullptr, GAS_DEBUFF_SLOWED, 0.5f), 1.0f);

    const auto MakeBody = [World]() -> UMythicCombatComponent & {
        AActor *Actor = World->SpawnActor<AActor>();
        auto *ASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Actor);
        FMythicTestBody::Join(*ASC);
        return *ASC;
    };
    const auto *Registry = GameInstance->GetSubsystem<UMythicStatusRegistry>();
    const auto Find = [&](const FGameplayTag &State) -> const UMythicStatusEffectDefinition * {
        for (const auto *Status : Registry->GetAllStatuses()) if (Status->GrantedStateTag == State) return Status;
        return nullptr;
    };
    const auto *Slow = Find(GAS_DEBUFF_SLOWED);
    const auto *Terrify = Find(GAS_DEBUFF_TERRIFIED);
    const auto *Weaken = Find(GAS_DEBUFF_WEAKENED);
    if (!TestTrue(TEXT("the shipped control statuses load"), Slow && Terrify && Weaken)) {
        return false;
    }

    auto &Target = MakeBody();
    TestEqual(TEXT("no active slow leaves movement unscaled"),
              Reg::GetControlReductionMultiplier(&Target, GAS_DEBUFF_SLOWED, 0.5f), 1.0f);

    TestTrue(TEXT("a slow lands"), ApplyControl(Target, *Slow, 0.5f));
    TestTrue(TEXT("a single 50% slow leaves half speed"),
             FMath::IsNearlyEqual(Reg::GetControlReductionMultiplier(&Target, GAS_DEBUFF_SLOWED, 0.0f), 0.5f, 0.01f));

    // A second stacks multiplicatively rather than summing to a full stop: 0.5 * 0.5 = 0.25.
    TestTrue(TEXT("a second source's slow lands"), ApplyControl(Target, *Slow, 0.5f));
    const float Stacked = Reg::GetControlReductionMultiplier(&Target, GAS_DEBUFF_SLOWED, 0.0f);
    TestTrue(*FString::Printf(TEXT("two 50%% slows stack multiplicatively to ~0.25, got %.3f"), Stacked),
             FMath::IsNearlyEqual(Stacked, 0.25f, 0.01f));
    TestTrue(TEXT("a stacked slow never reaches a full stop"), Stacked >= 0.05f);

    // Even an extreme stack floors above zero.
    for (int32 i = 0; i < 6; ++i) {
        TestTrue(TEXT("another deep slow lands"), ApplyControl(Target, *Slow, 0.9f));
    }
    TestTrue(TEXT("a deep slow stack still leaves a sliver of movement"),
             Reg::GetControlReductionMultiplier(&Target, GAS_DEBUFF_SLOWED, 0.0f) >= 0.05f);

    auto &Victim = MakeBody();
    TestTrue(TEXT("a terrify lands"), ApplyControl(Victim, *Terrify, 0.3f));
    TestTrue(TEXT("a 30% terrify raises incoming damage to 1.3x"),
             FMath::IsNearlyEqual(Reg::GetControlBonusMultiplier(&Victim, GAS_DEBUFF_TERRIFIED, 0.0f), 1.3f, 0.01f));

    auto &Weakened = MakeBody();
    TestTrue(TEXT("a weaken lands"), ApplyControl(Weakened, *Weaken, {}));
    TestTrue(TEXT("a weaken without a rolled strength uses the setting"),
             FMath::IsNearlyEqual(Reg::GetControlReductionMultiplier(&Weakened, GAS_DEBUFF_WEAKENED, 0.25f), 0.75f, 0.01f));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicControlPotencyTest,
    "Mythic.Combat.ControlPotency",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicControlPotencyTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    ON_SCOPE_EXIT { GameInstance->Shutdown(); };

    AActor *Applier = World->SpawnActor<AActor>();
    UMythicCombatComponent *ASC = FMythicTestBody::Give<UMythicAttributeSet_Offense>(*Applier);

    const FGameplayAttribute Potency = UMythicAttributeSet_Offense::GetControlPotencyAttribute();

    TestEqual(TEXT("no potency leaves the roll unscaled"),
              UMythicStatusRegistry::ResolveApplierBonus(Applier, Potency), 1.0f);

    ASC->SetNumericAttributeBase(Potency, 0.3f);
    const float Low = UMythicStatusRegistry::ResolveApplierBonus(Applier, Potency);
    TestTrue(TEXT("gear-granted potency strengthens the roll"), Low > 1.0f);

    ASC->SetNumericAttributeBase(Potency, 0.9f);
    const float High = UMythicStatusRegistry::ResolveApplierBonus(Applier, Potency);
    TestTrue(TEXT("more potency is more"), High > Low);

    // The authored curve bends it: the second tranche of potency is worth less than the first.
    TestTrue(TEXT("potency diminishes as it stacks"), (High - Low) < (Low - 1.0f) * 2.01f);

    return true;
}
