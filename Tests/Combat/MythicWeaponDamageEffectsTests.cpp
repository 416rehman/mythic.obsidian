#include "Misc/AutomationTest.h"

#include <limits>

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDamageCalculation.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Misc/ScopeExit.h"

namespace {
bool TestExactExecution(FAutomationTestBase &Test, const UGameplayEffect *Effect,
                        const UClass *ExpectedExecutionClass,
                        const TCHAR *EffectLabel) {
    if (!Test.TestNotNull(
            *FString::Printf(TEXT("%s CDO resolves"), EffectLabel), Effect)) {
        return false;
    }

    Test.TestTrue(
        *FString::Printf(TEXT("%s is instant"), EffectLabel),
        Effect->DurationPolicy == EGameplayEffectDurationType::Instant);
    Test.TestEqual(
        *FString::Printf(TEXT("%s has no drift-prone modifiers"), EffectLabel),
        Effect->Modifiers.Num(), 0);
    if (!Test.TestEqual(
            *FString::Printf(TEXT("%s has exactly one execution"), EffectLabel),
            Effect->Executions.Num(), 1)) {
        return false;
    }

    Test.TestTrue(
        *FString::Printf(TEXT("%s owns the exact native execution"), EffectLabel),
        Effect->Executions[0].CalculationClass.Get() == ExpectedExecutionClass);
    Test.TestTrue(
        *FString::Printf(TEXT("%s execution has no mutable scoped modifiers"), EffectLabel),
        Effect->Executions[0].CalculationModifiers.IsEmpty());
    Test.TestTrue(
        *FString::Printf(TEXT("%s execution has no hidden passed-in tags"), EffectLabel),
        Effect->Executions[0].PassedInTags.IsEmpty());
    Test.TestTrue(
        *FString::Printf(TEXT("%s execution has no conditional child effects"), EffectLabel),
        Effect->Executions[0].ConditionalGameplayEffects.IsEmpty());
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponDamageEffectsContractTest,
    "Mythic.Combat.WeaponDamage.NativeEffects",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponDamageEffectsContractTest::RunTest(const FString &Parameters) {
    const UMythicGE_WeaponDamageCalculation *Calculation =
        GetDefault<UMythicGE_WeaponDamageCalculation>();
    const UMythicGE_WeaponDamageApplication *Application =
        GetDefault<UMythicGE_WeaponDamageApplication>();

    const bool bCalculationValid = TestExactExecution(
        *this, Calculation, UMythicDamageCalculation::StaticClass(),
        TEXT("weapon damage calculation"));
    const bool bApplicationValid = TestExactExecution(
        *this, Application, UMythicDamageApplication::StaticClass(),
        TEXT("weapon damage application"));

    if (bCalculationValid) {
        TestTrue(TEXT("calculation stage never emits target hit feedback"),
                 Calculation->GameplayCues.IsEmpty());
    }
    if (bApplicationValid) {
        if (TestEqual(TEXT("application stage has exactly one Gameplay Cue"),
                      Application->GameplayCues.Num(), 1)) {
            TestTrue(TEXT("application stage emits the native Damage.Hit cue"),
                     Application->GameplayCues[0].GameplayCueTags.HasTagExact(
                         TAG_GameplayCue_Damage_Hit));
            TestEqual(TEXT("application cue contains no unrelated feedback tags"),
                      Application->GameplayCues[0].GameplayCueTags.Num(), 1);
        }
    }

    TestTrue(TEXT("the canonical Damage.Hit tag is registered natively"),
             TAG_GameplayCue_Damage_Hit.GetTag().IsValid());

    const FMythicDamageContainer Container =
        MythicWeaponDamage::MakeDamageContainer();
    TestTrue(TEXT("container exposes the exact native calculation class"),
             Container.DamageCalculationEffect.Get()
                 == UMythicGE_WeaponDamageCalculation::StaticClass());
    TestTrue(TEXT("container exposes the exact native application class"),
             Container.DamageApplicationEffect.Get()
                 == UMythicGE_WeaponDamageApplication::StaticClass());
    TestTrue(TEXT("calculation accessor cannot select an authored asset"),
             MythicWeaponDamage::GetCalculationEffectClass().Get()
                 == UMythicGE_WeaponDamageCalculation::StaticClass());
    TestTrue(TEXT("application accessor cannot select an authored asset"),
             MythicWeaponDamage::GetApplicationEffectClass().Get()
                  == UMythicGE_WeaponDamageApplication::StaticClass());

    FGameplayEffectCustomExecutionOutput AbortedOutput;
    TestFalse(TEXT("a fresh execution output permits automatic effect cues"),
              AbortedOutput.AreGameplayCuesHandledManually());
    UMythicDamageApplication::MarkDamageExecutionAborted(AbortedOutput);
    TestTrue(TEXT("an aborted damage execution suppresses automatic Damage.Hit"),
             AbortedOutput.AreGameplayCuesHandledManually());

    FGameplayEffectCustomExecutionOutput ZeroMultiplierOutput;
    const float ZeroMultiplierDamage = 25.0f * 0.0f * 1.0f;
    TestTrue(TEXT("a zero damage multiplier enters the null-damage cue branch"),
             UMythicDamageApplication::HandleResolvedDamageCuePolicy(
                 ZeroMultiplierDamage, ZeroMultiplierOutput));
    TestTrue(TEXT("multiplier immunity suppresses automatic Damage.Hit"),
             ZeroMultiplierOutput.AreGameplayCuesHandledManually());

    FGameplayEffectCustomExecutionOutput PositiveDamageOutput;
    TestFalse(TEXT("positive resolved damage keeps the automatic Damage.Hit cue"),
              UMythicDamageApplication::HandleResolvedDamageCuePolicy(
                  25.0f, PositiveDamageOutput));
    TestFalse(TEXT("positive damage does not mark cues handled manually"),
              PositiveDamageOutput.AreGameplayCuesHandledManually());

    FGameplayEffectCustomExecutionOutput InvalidDamageOutput;
    TestTrue(TEXT("non-finite resolved damage also fails the cue branch closed"),
             UMythicDamageApplication::HandleResolvedDamageCuePolicy(
                 std::numeric_limits<float>::quiet_NaN(), InvalidDamageOutput));
    TestTrue(TEXT("invalid combat math cannot emit automatic Damage.Hit"),
             InvalidDamageOutput.AreGameplayCuesHandledManually());
    return true;
}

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
    UMythicAbilitySystemComponent *ASC =
        NewObject<UMythicAbilitySystemComponent>(Owner);
    ASC->RegisterComponent();
    ASC->InitAbilityActorInfo(Owner, Owner);

    UAttackFragment *ExactSource = NewObject<UAttackFragment>(Owner);
    const FGameplayAbilitySpecHandle Handle = ASC->GiveAbility(
        FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1,
                             INDEX_NONE, ExactSource));
    if (!TestTrue(TEXT("provenance test ability is granted"),
                  Handle.IsValid())) {
        return false;
    }
    if (!TestTrue(TEXT("provenance test ability activates"),
                  ASC->TryActivateAbility(Handle))) {
        return false;
    }
    FGameplayAbilitySpec *Granted = ASC->FindAbilitySpecFromHandle(Handle);
    UMythicGameplayAbility *Ability = Granted
        ? Cast<UMythicGameplayAbility>(Granted->GetPrimaryInstance())
        : nullptr;
    if (!TestNotNull(TEXT("provenance test ability is instanced"), Ability)) {
        return false;
    }

    const FMythicDamageContainerSpec Spec = Ability->MakeDamageContainerSpec(
        MythicWeaponDamage::MakeDamageContainer());
    TestTrue(TEXT("damage context is valid"), Spec.EffectContextHandle.IsValid());
    TestTrue(TEXT("damage context records the exact local ability instance"),
             Spec.EffectContextHandle.GetAbilityInstance_NotReplicated()
                 == Ability);
    TestTrue(TEXT("damage context records the stable ability CDO"),
             Spec.EffectContextHandle.GetAbility()
                 == Ability->GetClass()->GetDefaultObject<UGameplayAbility>());
    TestTrue(TEXT("damage context records the exact granting fragment"),
             Spec.EffectContextHandle.GetSourceObject() == ExactSource);
    TestTrue(TEXT("damage context records the owning actor as instigator"),
             Spec.EffectContextHandle.GetInstigator() == Owner);
    TestTrue(TEXT("damage context records the avatar as effect causer"),
             Spec.EffectContextHandle.GetEffectCauser() == Owner);

    if (TestTrue(TEXT("calculation spec was created"),
                 Spec.DamageCalculationEffectSpec.IsValid())) {
        TestTrue(TEXT("calculation spec preserves the granting fragment"),
                 Spec.DamageCalculationEffectSpec.Data->GetContext()
                         .GetSourceObject()
                     == ExactSource);
    }
    if (TestTrue(TEXT("application spec was created"),
                 Spec.DamageApplicationEffectSpec.IsValid())) {
        TestTrue(TEXT("application spec preserves the granting fragment"),
                 Spec.DamageApplicationEffectSpec.Data->GetContext()
                         .GetSourceObject()
                     == ExactSource);
    }

    struct FDirect : UMythicGameplayAbility {
        static FMythicDamageContainerSpec ForMass(UMythicGameplayAbility &Active) {
            return (Active.*(&FDirect::PrepareDamage))(MythicWeaponDamage::MakeDamageContainer(), INDEX_NONE, EDamageDispatch::MassOnly);
        }
    };
    const auto Mass = FDirect::ForMass(*Ability);
    TestTrue(TEXT("Mass contact keeps the exact weapon without constructing a target effect"),
        !Mass.DamageApplicationEffectSpec.IsValid() && Mass.MassApplication == GetDefault<UMythicGE_WeaponDamageApplication>()
        && Mass.EffectContextHandle.GetSourceObject() == ExactSource);
    if (Spec.DamageApplicationEffectSpec.IsValid()) {
        auto &Application = *Spec.DamageApplicationEffectSpec.Data;
        FMythicMassDamageSource Source;
        TestTrue(TEXT("Mass uses the same source and attack tags as a stored effect"),
            Source.Capture(Mass.MassApplication, Mass.EffectContextHandle, Application.GetDynamicAssetTags())
            && *Source.Tags.GetAggregatedTags() == *Application.CapturedSourceTags.GetAggregatedTags());
        ASC->AddLooseGameplayTag(GAS_DEBUFF_WEAKENED);
        Source.Refresh(Mass.EffectContextHandle);
        Application.RecaptureSourceActorTags();
        TestTrue(TEXT("A pre-hit change reaches the next contact"),
            Source.Tags.GetAggregatedTags()->HasTagExact(GAS_DEBUFF_WEAKENED)
            && *Source.Tags.GetAggregatedTags() == *Application.CapturedSourceTags.GetAggregatedTags());
        ASC->RemoveLooseGameplayTag(GAS_DEBUFF_WEAKENED);
    }

    ASC->ClearAbility(Handle);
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
        UMythicAbilitySystemComponent *ASC = NewObject<UMythicAbilitySystemComponent>(Actor);
        Actor->AddInstanceComponent(ASC);
        ASC->RegisterComponent();
        ASC->InitAbilityActorInfo(Actor, Actor);
        ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Life>(Actor));
        ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Defense>(Actor));
        ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Offense>(Actor));
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), MaxHealth);
        UMythicAttributeSet_Life::SeedHealth(*ASC, MaxHealth);
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), DamagePerHit);
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(), 1.0f);
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.0f);
        return TPair<AActor *, UMythicAbilitySystemComponent *>(Actor, ASC);
    };

    const auto [Attacker, AttackerASC] = SpawnCombatActor(40.0f, 100.0f);
    const auto [VictimA, VictimAASC] = SpawnCombatActor(0.0f, 200.0f);
    const auto [VictimB, VictimBASC] = SpawnCombatActor(0.0f, 200.0f);

    const FGameplayAbilitySpecHandle Handle = AttackerASC->GiveAbility(
        FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, nullptr));
    if (!TestTrue(TEXT("dispatch ability granted"), Handle.IsValid())
        || !TestTrue(TEXT("dispatch ability activated"), AttackerASC->TryActivateAbility(Handle))) {
        return false;
    }
    FGameplayAbilitySpec *Granted = AttackerASC->FindAbilitySpecFromHandle(Handle);
    UMythicGameplayAbility *Ability = Granted ? Cast<UMythicGameplayAbility>(Granted->GetPrimaryInstance()) : nullptr;
    if (!TestNotNull(TEXT("dispatch ability instance resolves"), Ability)) {
        return false;
    }

    int32 DeliveredCount = 0;
    float DeliveredMagnitudeSum = 0.0f;
    AttackerASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).AddLambda(
        [&](const FGameplayEventData *Payload) {
            if (Payload) {
                ++DeliveredCount;
                DeliveredMagnitudeSum += Payload->EventMagnitude;
            }
        });

    int32 ReceivedACount = 0;
    int32 ReceivedAItem = INDEX_NONE;
    float ReceivedAMagnitude = 0.0f;
    VictimAASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&](const FGameplayEventData *Payload) {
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
    VictimBASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&](const FGameplayEventData *Payload) {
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

    struct FMythicGameplayAbilityDispatchAccessor final : public UMythicGameplayAbility {
        using UMythicGameplayAbility::ApplyDamageContainerNative;
    };
    (Ability->*(&FMythicGameplayAbilityDispatchAccessor::ApplyDamageContainerNative))(
        MythicWeaponDamage::MakeDamageContainer(),
        TArray<FHitResult>{HitA, HitB},
        TArray<AActor *>(),
        -1,
        false, {});

    const float DealtA = 200.0f - VictimAASC->GetSet<UMythicAttributeSet_Life>()->GetHealth();
    const float DealtB = 200.0f - VictimBASC->GetSet<UMythicAttributeSet_Life>()->GetHealth();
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

    AttackerASC->ClearAbility(Handle);
    return true;
}
