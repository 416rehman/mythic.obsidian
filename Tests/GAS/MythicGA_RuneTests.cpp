#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayEffect.h"
#include "Misc/ScopeExit.h"
#include "ScalableFloat.h"
#include "TimerManager.h"

#include "GAS/Abilities/MythicGA_Rune.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/Abilities/MythicAbilityCost_Health.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Tests/GAS/MythicFallDamageTestTypes.h"
#include "Tests/GAS/MythicPaymentStudy.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Progression/MythicTags_MetaProgression.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "Progression/Runes/MythicTags_Rune.h"
#include "Rewards/LootReward.h"
#include "Rewards/LootScaling.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicTestEffects.h"
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/GAS/MythicModifierTrial.h"
#include "System/MythicAssetManager.h"
#include "GAS/Abilities/MythicSkillActions.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "MassAbilityLoadout.h"
#include "MassAbilitySet.h"
#include "MassAbilityStep.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Mounts/MythicTags_Mounts.h"
#include "NativeGameplayTags.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "AI/Party/PartySubsystem.h"
#include "Input/MythicControlsSettings.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#endif

namespace {

struct FMythicRuneAbilityTestFixture {
    UGameInstance *GameInstance = nullptr;
    UWorld *World = nullptr;
};

bool BuildRuneAbilityTestWorld(FAutomationTestBase &Test, FMythicRuneAbilityTestFixture &Out) {
    if (!Test.TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    Out.GameInstance = NewObject<UGameInstance>(GEngine);
    Out.GameInstance->InitializeStandalone();
    Out.World = Out.GameInstance->GetWorld();
    return Test.TestNotNull(TEXT("standalone world exists"), Out.World);
}

float RuneAbilityTestHealthOf(const UAbilitySystemComponent *ASC) {
    return ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth();
}

float RuneAbilityTestShield(const UAbilitySystemComponent *ASC) {
    return ASC->GetSet<UMythicAttributeSet_Defense>()->GetShield();
}

float RuneAbilityTestMaxShield(const UAbilitySystemComponent *ASC) {
    return ASC->GetNumericAttribute(UMythicAttributeSet_Defense::GetMaxShieldAttribute());
}

UMythicGA_Rune *EquipTestRune(UMythicAbilitySystemComponent *System, TSubclassOf<UMythicGA_Rune> Class,
                             UMythicRuneDefinition *Definition = nullptr) {
    if (!System || !Class) return nullptr;
    if (!Definition) {
        Definition = NewObject<UMythicRuneDefinition>(System);
        Definition->Ability = Class;
    }
    auto *Rune = NewObject<UMythicGA_Rune>(System, Class, NAME_None, RF_Transient);
    Rune->Attach(*System, *Definition);
    return Rune->IsWorn() ? Rune : nullptr;
}

bool IsRuneAbilityTestSpecActive(const UAbilitySystemComponent *ASC, const FGameplayAbilitySpecHandle Handle) {
    const FGameplayAbilitySpec *Spec = ASC->FindAbilitySpecFromHandle(Handle);
    return Spec && Spec->IsActive();
}

bool IsRuneAbilityTestEventBound(const UAbilitySystemComponent *ASC, const FGameplayTag Event) {
    const FGameplayEventMulticastDelegate *Delegate = ASC->GenericGameplayEventCallbacks.Find(Event);
    return Delegate && Delegate->IsBound();
}

void ApplyRuneAbilityTestDamage(UAbilitySystemComponent *ASC, float Amount) {
    UGameplayEffect *Effect = NewObject<UGameplayEffect>(GetTransientPackage(), FName(TEXT("RuneTest_Damage")));
    Effect->DurationPolicy = EGameplayEffectDurationType::Instant;

    FGameplayModifierInfo Mod;
    Mod.Attribute = UMythicAttributeSet_Life::GetDamageAttribute();
    Mod.ModifierOp = EGameplayModOp::Additive;
    Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(Amount));
    Effect->Modifiers.Add(Mod);

    ASC->ApplyGameplayEffectToSelf(Effect, 1.0f, ASC->MakeEffectContext());
}

// One automation test runs inside a single engine frame. World time only moves through UWorld::Tick, and the world
// settings clamp each step to MaxUndilatedFrameTime. Time-only ticks skip gameplay, so advance its clocks here.
void AdvanceRuneAbilityTestWorld(UWorld *World, float Seconds) {
    constexpr float StepSeconds = 0.2f;
    const int32 Frames = FMath::CeilToInt32(Seconds / StepSeconds);
    for (int32 Frame = 0; Frame < Frames; Frame++) {
        ++GFrameCounter;
        World->Tick(LEVELTICK_TimeOnly, StepSeconds);
        World->GetSubsystem<UMythicClockSubsystem>()->SkillActions()->Advance(*World);
        World->GetTimerManager().Tick(StepSeconds);
    }
}

void LandRuneAbilityTestPawn(AMythicDamageTestPlayer *Pawn, float ImpactSpeed) {
    Pawn->GetCharacterMovement()->Velocity = FVector(0.0, 0.0, -ImpactSpeed);
    Pawn->Landed(FHitResult());
}

// The loot roll names a crediting controller, and the rune answers whether that credit is its own. A pawn with no
// controller could never tell the two apart, so the fixture puts a real one behind it before the rune is granted.
AMythicPlayerController *SpawnRuneAbilityTestController(UWorld *World, AMythicDamageTestPlayer *Pawn) {
    AMythicPlayerController *PC = World->SpawnActor<AMythicPlayerController>();
    if (PC && Pawn) {
        Pawn->Controller = PC;
        Pawn->AbilitySystem->InitAbilityActorInfo(Pawn, Pawn);
    }
    return PC;
}

void ApplyRuneAbilityTestGuardEffect(UAbilitySystemComponent *ASC, TSubclassOf<UGameplayEffect> EffectClass, float Amount, float Seconds) {
    const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(EffectClass, 1.0f, ASC->MakeEffectContext());
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Amount);
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, Seconds);
    ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
}

}

UMythicRuneTestSeamAbility *UMythicRuneTestSeamAbility::Equip(UMythicAbilitySystemComponent *System) {
    return Cast<UMythicRuneTestSeamAbility>(EquipTestRune(System, StaticClass()));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRunePreventDeathTest,
    "Mythic.GAS.Rune.PreventDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunePreventDeathTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Saved = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    AMythicDamageTestPlayer *Control = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the rune-wearing pawn spawned"), Saved) || !TestNotNull(TEXT("the control pawn spawned"), Control)) {
        return false;
    }
    if (!TestEqual(TEXT("both pawns start at full health"), RuneAbilityTestHealthOf(Saved->AbilitySystem) + RuneAbilityTestHealthOf(Control->AbilitySystem), 200.0f)) {
        return false;
    }

    UMythicRuneTestCheatDeathAbility *Rune = Cast<UMythicRuneTestCheatDeathAbility>(
        EquipTestRune(Saved->AbilitySystem, UMythicRuneTestCheatDeathAbility::StaticClass()));
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }

    // Outside the lethal blow there is no death to prevent; the verb must say so and touch nothing.
    TestFalse(TEXT("PreventDeath outside OnRunePreDeath is refused"), Rune->PreventDeath(0.5f));
    TestEqual(TEXT("and leaves health alone"), RuneAbilityTestHealthOf(Saved->AbilitySystem), 100.0f);
    TestFalse(TEXT("and leaves no handled tag behind"), Saved->AbilitySystem->HasMatchingGameplayTag(GAS_PIPELINE_DEATH_HANDLED));

    ApplyRuneAbilityTestDamage(Saved->AbilitySystem, 500.0f);
    ApplyRuneAbilityTestDamage(Control->AbilitySystem, 500.0f);

    TestEqual(TEXT("the rune heard the lethal blow once"), Rune->PreDeathCount, 1);
    TestTrue(TEXT("PreventDeath inside OnRunePreDeath succeeded"), Rune->bLastPreventResult);
    TestEqual(TEXT("the owner stands at a quarter health"), RuneAbilityTestHealthOf(Saved->AbilitySystem), 25.0f);
    TestFalse(TEXT("GAS.State.Dead was never set on the saved owner"), Saved->AbilitySystem->HasMatchingGameplayTag(GAS_STATE_DEAD));
    TestFalse(TEXT("the pipeline consumed the handled tag"), Saved->AbilitySystem->HasMatchingGameplayTag(GAS_PIPELINE_DEATH_HANDLED));
    TestFalse(TEXT("the saved owner's life set is not latched dead"), Saved->LifeAttributes->IsDead());

    // The denominator: the same blow on the same pawn without the rune is a death.
    TestEqual(TEXT("the control pawn is at zero health"), RuneAbilityTestHealthOf(Control->AbilitySystem), 0.0f);
    TestTrue(TEXT("the control pawn carries GAS.State.Dead"), Control->AbilitySystem->HasMatchingGameplayTag(GAS_STATE_DEAD));

    // A saved owner is a live one: the next hit must still count.
    ApplyRuneAbilityTestDamage(Saved->AbilitySystem, 10.0f);
    TestEqual(TEXT("a later hit still takes health"), RuneAbilityTestHealthOf(Saved->AbilitySystem), 15.0f);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneFallDamageImmunityTest,
    "Mythic.GAS.Rune.FallDamageImmunity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneFallDamageImmunityTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Immune = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    AMythicDamageTestPlayer *Control = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the immune pawn spawned"), Immune) || !TestNotNull(TEXT("the control pawn spawned"), Control)) {
        return false;
    }
    const auto &Curve = GetDefault<UMythicCombatSettings>()->FallCurve;
    if (Curve.IsEmpty() || !InitializeLandingWorld(Fixture.World)) return false;
    const float LethalImpact = Curve.Last().Speed;

    UMythicRuneTestSeamAbility *Rune = UMythicRuneTestSeamAbility::Equip(Immune->AbilitySystem);
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }
    TestTrue(TEXT("the rune listens to the avatar's resolved landing"), Immune->OnFallDamageResolved.IsBound());

    Rune->SetRuneStateTag(GAS_IMMUNE_FALLDAMAGE, true);
    if (!TestTrue(TEXT("the immunity tag is on the owner"), Immune->AbilitySystem->HasMatchingGameplayTag(GAS_IMMUNE_FALLDAMAGE))) {
        return false;
    }

    LandRuneAbilityTestPawn(Immune, LethalImpact);
    LandRuneAbilityTestPawn(Control, LethalImpact);

    TestEqual(TEXT("the immune pawn lost no health"), RuneAbilityTestHealthOf(Immune->AbilitySystem), 100.0f);
    TestTrue(TEXT("the identical pawn without the tag was hurt"), RuneAbilityTestHealthOf(Control->AbilitySystem) < 100.0f);
    TestEqual(TEXT("the rune heard the landing once"), Rune->LandedCount, 1);
    TestTrue(TEXT("and was told the damage was prevented"), Rune->bLastPrevented);
    TestTrue(TEXT("and what the landing was worth"), Rune->LastFallDamage > 0.0f);
    TestTrue(TEXT("and how hard it hit"), FMath::IsNearlyEqual(Rune->LastImpactSpeed, LethalImpact, 1.0f));

    // Releasing the tag hands the rule back.
    Rune->SetRuneStateTag(GAS_IMMUNE_FALLDAMAGE, false);
    LandRuneAbilityTestPawn(Immune, LethalImpact);
    TestTrue(TEXT("with the tag released the same landing hurts"), RuneAbilityTestHealthOf(Immune->AbilitySystem) < 100.0f);
    TestEqual(TEXT("the rune heard the second landing"), Rune->LandedCount, 2);
    TestFalse(TEXT("and was told this one landed"), Rune->bLastPrevented);
    TestTrue(TEXT("the health lost is the damage the rune was told"),
             FMath::IsNearlyEqual(100.0f - RuneAbilityTestHealthOf(Immune->AbilitySystem), Rune->LastFallDamage, 0.01f));

    // A rune leaving its socket must not leave its rule behind.
    Rune->SetRuneStateTag(GAS_IMMUNE_FALLDAMAGE, true);
    Rune->Detach();
    TestFalse(TEXT("unequipping releases every tag the rune held"), Immune->AbilitySystem->HasMatchingGameplayTag(GAS_IMMUNE_FALLDAMAGE));
    TestFalse(TEXT("and stops listening to the landing"), Immune->OnFallDamageResolved.IsBound());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneSurvivesCancelAllTest,
    "Mythic.GAS.Rune.SurvivesCancelAll",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneSurvivesCancelAllTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AActor *Actor = Fixture.World->SpawnActor<AActor>();
    UMythicAbilitySystemComponent *ASC = NewObject<UMythicAbilitySystemComponent>(Actor);
    ASC->RegisterComponent();
    ASC->InitAbilityActorInfo(Actor, Actor);
    ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Offense>(Actor));
    if (!TestTrue(TEXT("the ability system answers as authority"), ASC->IsOwnerActorAuthoritative())) {
        return false;
    }

    // The control keeps the engine's default cancelability. It has to fall, or the sweep never ran and the rune
    // surviving proves nothing.
    const FGameplayAbilitySpecHandle ControlHandle = ASC->GiveAbility(FGameplayAbilitySpec(UMythicTestPassiveAbility::StaticClass(), 1, INDEX_NONE, Actor));
    UMythicGA_Rune *Rune = EquipTestRune(ASC, UMythicRuneTestAbility::StaticClass());
    if (!TestTrue(TEXT("the control and the rune are present"), ControlHandle.IsValid() && Rune != nullptr)) {
        return false;
    }
    ASC->TryActivateAbility(ControlHandle);

    if (!TestTrue(TEXT("the control passive is active before the cancel"), IsRuneAbilityTestSpecActive(ASC, ControlHandle))) {
        return false;
    }
    TestEqual(TEXT("Only the control adds a GAS ability"), ASC->GetActivatableAbilities().Num(), 1);
    if (!TestTrue(TEXT("the rune's death seam is bound before the cancel"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_DEATH_PRE))) {
        return false;
    }
    for (const FGameplayTag Tag : {GAS_EVENT_DMG_PRE.GetTag(), GAS_EVENT_DMG_DELIVERED.GetTag(), GAS_EVENT_DMG_RECEIVED.GetTag(),
            GAS_EVENT_ITEM_ACQUIRED.GetTag(), GAS_EVENT_ITEM_USED.GetTag(), GAS_EVENT_CURRENCY_SPENT.GetTag(), GAS_EVENT_MOVED.GetTag()}) {
        TestFalse(FString::Printf(TEXT("A rune with no handler skips %s"), *Tag.ToString()), IsRuneAbilityTestEventBound(ASC, Tag));
    }
    TestTrue(TEXT("the rune listens to Harvest.Struck"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_HARVEST_STRUCK));
    TestTrue(TEXT("the rune listens to ability activations"), ASC->AbilityActivatedCallbacks.IsBound());
    TestTrue(TEXT("the rune listens to ability ends"), ASC->OnAbilityEnded.IsBound());

    // What EnterDownedState and StartDeath both do.
    ASC->CancelAllAbilities();

    TestFalse(TEXT("CancelAllAbilities ended the control passive, so the sweep really ran"), IsRuneAbilityTestSpecActive(ASC, ControlHandle));
    TestTrue(TEXT("the rune is still active after CancelAllAbilities"), Rune->IsWorn());
    TestTrue(TEXT("its death seam is still bound"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_DEATH_PRE));
    TestTrue(TEXT("and so is its kill seam"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_KILL));

    Rune->Detach();
    TestFalse(TEXT("the removed rune has stopped"), Rune->IsWorn());
    TestFalse(TEXT("and unbinds its death seam"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_DEATH_PRE));
    TestFalse(TEXT("and its kill seam"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_KILL));
    TestFalse(TEXT("and its harvest seam"), IsRuneAbilityTestEventBound(ASC, GAS_EVENT_HARVEST_STRUCK));
    TestFalse(TEXT("and its ability activation seam"), ASC->AbilityActivatedCallbacks.IsBound());
    TestFalse(TEXT("and its ability end seam"), ASC->OnAbilityEnded.IsBound());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneGuardTest,
    "Mythic.GAS.Rune.Guard",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneGuardTest::RunTest(const FString &Parameters) {
    const auto Exercise = [](FAutomationTestBase &Test, MythicEffectStudy::FCohort &Group,
                             const UMythicItemizationDataRegistrySubsystem &) {
        auto &Fixture = Group.Fixture;
        AMythicDamageTestPlayer *Guarded = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
        AMythicDamageTestPlayer *Reversed = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
        if (!Test.TestNotNull(TEXT("the guarded pawn spawned"), Guarded) || !Test.TestNotNull(TEXT("the reversed-order pawn spawned"), Reversed)) {
            return false;
        }
        for (AMythicDamageTestPlayer *Pawn : {Guarded, Reversed}) {
            Pawn->AbilitySystem->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(), 100.0f);
            UMythicAttributeSet_Defense::SeedShield(*Pawn->AbilitySystem, 50.0f);
        }
        UMythicAbilitySystemComponent *ASC = Guarded->AbilitySystem;
        if (!Test.TestEqual(TEXT("the guarded pawn starts with a 50 of 100 shield"), RuneAbilityTestShield(ASC), 50.0f)) {
            return false;
        }

        UMythicRuneTestSeamAbility *Rune = UMythicRuneTestSeamAbility::Equip(ASC);
        if (!Test.TestNotNull(TEXT("the rune is worn"), Rune)) {
            return false;
        }
        Test.TestFalse(TEXT("a fresh rune holds no guard"), Rune->IsRuneGuardActive());

        Rune->BeginRuneGuard(1000.0f, 1.0f);
        Test.TestTrue(TEXT("the guard is active"), Rune->IsRuneGuardActive());
        Test.TestEqual(TEXT("MaxShield rose by the guard"), RuneAbilityTestMaxShield(ASC), 1100.0f);
        Test.TestEqual(TEXT("Shield rose by the whole guard on top of what it had"), RuneAbilityTestShield(ASC), 1050.0f);

        UMythicAttributeSet_Defense::SeedShield(*Reversed->AbilitySystem, 1050.f);
        ApplyRuneAbilityTestGuardEffect(Reversed->AbilitySystem, UMythicRuneTestGuardMaxShieldEffect::StaticClass(), 1000.0f, 1.0f);
        Test.TestEqual(TEXT("A late capacity increase leaves the old limit in place"), RuneAbilityTestShield(Reversed->AbilitySystem), 100.f);

        UMythicAbilitySystemComponent *Attacker = Reversed->AbilitySystem;
        Attacker->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Offense>(Reversed));
        Attacker->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 200.0f);
        FGameplayEffectContextHandle HitContext = Attacker->MakeEffectContext();
        FMythicGameplayEffectContext::ExtractEffectContext(HitContext)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
        const FGameplayEffectSpecHandle Attack = Attacker->MakeOutgoingSpec(UMythicGE_WeaponDamageApplication::StaticClass(), 1.0f, HitContext);
        if (!Test.TestTrue(TEXT("the attacking pawn can create a weapon damage effect"), Attack.IsValid())) {
            return false;
        }
        Attacker->ApplyGameplayEffectSpecToTarget(*Attack.Data, ASC);
        Test.TestTrue(TEXT("the guard absorbed the hit"), RuneAbilityTestShield(ASC) < 1050.0f);

        Rune->EndRuneGuard();
        Test.TestFalse(TEXT("EndRuneGuard clears the guard"), Rune->IsRuneGuardActive());
        Test.TestEqual(TEXT("the rune heard the guard end once"), Rune->GuardEndedCount, 1);
        Test.TestEqual(TEXT("MaxShield is back to its own"), RuneAbilityTestMaxShield(ASC), 100.0f);
        Test.TestEqual(TEXT("Shield is back to what the owner had before the guard"), RuneAbilityTestShield(ASC), 50.0f);

        Rune->EndRuneGuard();
        Test.TestEqual(TEXT("ending a guard that is not there says nothing"), Rune->GuardEndedCount, 1);

        Rune->BeginRuneGuard(1000.0f, 1.0f);
        Test.TestTrue(TEXT("a second guard starts"), Rune->IsRuneGuardActive());
        AdvanceRuneAbilityTestWorld(Fixture.World, 0.4f);
        Test.TestTrue(TEXT("the guard holds inside its duration"), Rune->IsRuneGuardActive());
        AdvanceRuneAbilityTestWorld(Fixture.World, 1.0f);
        Test.TestFalse(TEXT("the guard ended when its duration ran out"), Rune->IsRuneGuardActive());
        Test.TestEqual(TEXT("the rune heard the expiry"), Rune->GuardEndedCount, 2);
        Test.TestEqual(TEXT("expiry handed MaxShield back"), RuneAbilityTestMaxShield(ASC), 100.0f);
        Test.TestEqual(TEXT("expiry handed the pre-guard Shield back"), RuneAbilityTestShield(ASC), 50.0f);

        Rune->BeginRuneGuard(1000.0f, 5.0f);
        Rune->Detach();
        Test.TestEqual(TEXT("unequip restores MaxShield"), RuneAbilityTestMaxShield(ASC), 100.0f);
        Test.TestEqual(TEXT("unequip restores the pre-guard Shield"), RuneAbilityTestShield(ASC), 50.0f);
        Test.TestEqual(TEXT("and raises no guard-ended event"), Rune->GuardEndedCount, 2);

        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, Exercise));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneSelfDamageAndHealTest,
    "Mythic.GAS.Rune.SelfDamageAndHeal",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneSelfDamageAndHealTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    const auto *Settings = GetDefault<UMythicCombatSettings>();
    if (!TestNotNull(TEXT("startup retained the shipped self effect"), Settings->RuneSelfDamageEffect.Get())
        || !TestNotNull(TEXT("startup retained the shipped healing effect"), Settings->RuneHealEffect.Get())) return false;

    AMythicDamageTestPlayer *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the pawn spawned"), Pawn)) {
        return false;
    }
    UMythicAbilitySystemComponent *ASC = Pawn->AbilitySystem;
    UMythicGA_Rune *Rune = EquipTestRune(ASC, UMythicRuneTestAbility::StaticClass());
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }

    int32 Received = 0;
    float ReceivedMagnitude = 0.0f;
    bool bReceivedHitTag = false;
    bool bReceivedOwnHit = false;
    bool bSelf = false;
    ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&Received, &ReceivedMagnitude, &bReceivedHitTag, &bReceivedOwnHit, &bSelf, Rune](const FGameplayEventData *Payload) {
            const auto *Context = Payload ? FMythicGameplayEffectContext::ExtractEffectContext(Payload->ContextHandle) : nullptr;
            bSelf = Context && Context->DamageOrigin == GAS_HIT_SELF;
            ++Received;
            ReceivedMagnitude = Payload ? Payload->EventMagnitude : 0.0f;
            bReceivedHitTag = Payload && Payload->InstigatorTags.HasTag(GAS_HIT_RUNE_DEBT);
            bReceivedOwnHit = Payload && Rune->IsOwnHit(Payload->ContextHandle);
        });

    Rune->DealRuneSelfDamage(30.0f, GAS_HIT_RUNE_DEBT);
    TestEqual(TEXT("the self-wound took health through the Damage meta"), RuneAbilityTestHealthOf(ASC), 70.0f);
    TestEqual(TEXT("Dmg.Received fired once"), Received, 1);
    TestEqual(TEXT("with the amount dealt"), ReceivedMagnitude, 30.0f);
    TestTrue(TEXT("with the hit tag on the payload"), bReceivedHitTag);
    TestTrue(TEXT("and the rune's own definition as the hit's source"), bReceivedOwnHit);
    TestTrue(TEXT("a debt hit tag keeps the Self origin"), bSelf);

    Rune->DealRuneSelfDamage(0.0f, GAS_HIT_RUNE_DEBT);
    Rune->DealRuneSelfDamage(-5.0f, GAS_HIT_RUNE_DEBT);
    TestEqual(TEXT("a zero or negative wound deals nothing"), RuneAbilityTestHealthOf(ASC), 70.0f);
    TestEqual(TEXT("and raises nothing"), Received, 1);

    Rune->HealRune(20.0f);
    TestEqual(TEXT("the heal restored health through the Healing meta"), RuneAbilityTestHealthOf(ASC), 90.0f);
    Rune->HealRune(-5.0f);
    TestEqual(TEXT("a negative heal does nothing"), RuneAbilityTestHealthOf(ASC), 90.0f);
    Rune->HealRune(50.0f);
    TestEqual(TEXT("healing stops at max health"), RuneAbilityTestHealthOf(ASC), 100.0f);

    // A hit from somewhere else is not the rune's own.
    TestFalse(TEXT("a plain context is not the rune's own hit"), Rune->IsOwnHit(ASC->MakeEffectContext()));
    TestFalse(TEXT("an empty context is not the rune's own hit"), Rune->IsOwnHit(FGameplayEffectContextHandle()));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHealthPaymentTest, "Mythic.Combat.Origins.HealthPayment",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHealthPaymentTest::RunTest(const FString &) {
    FMythicRuneAbilityTestFixture Fixture;
    if (!BuildRuneAbilityTestWorld(*this, Fixture)) return false;
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Fixture.GameInstance); };
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    auto *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.f);
    if (!Pawn) return false;
    auto *ASC = Pawn->AbilitySystem.Get();
    auto *Payment = NewObject<UMythicAbilityCost_Health>(ASC);
    const float Maximum = RuneAbilityTestHealthOf(ASC);
    const float Cost = Maximum * Settings->DefaultHealthCostFraction;
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(), Maximum);
    UMythicAttributeSet_Defense::SeedShield(*ASC, Maximum);
    ASC->AddLooseGameplayTag(GAS_BUFF_INVINCIBLE);

    MythicPaymentStudy::FBalance Balance;
    MythicPaymentStudy::FPayments Payments;
    const auto *Origin = Settings->DamageOrigins.Find(GAS_HIT_SELF);
    if (!Origin || !Payments.Compile() || !Payments.Initialize(Balance, Maximum, Maximum)) return false;
    const auto Spend = [&] {
        const FMythicTargetDamageRules Rules{*Origin};
        float Available = Balance.GetHealth();
        return Rules.SpendHealth(Cost, Available)
            && Payments.Pay(Balance, Rules.Settle(Cost, 0.f, Settings->MinChipDamage, Balance.GetShield()));
    };

    FMythicAbilityPayment Price{Pawn->GetCachedLife()};
    float Paid = 0.f;
    if (!TestTrue(TEXT("the current balance covers the price"), Payment->AddTo(Price) && Price.CanPay())) return false;
    const int32 Strikes = Pawn->GetCachedLife()->GetStrikeCount();
    int32 SelfEffects = 0;
    const auto Effect = ASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [&](UAbilitySystemComponent *, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
            if (Spec.Def && Spec.Def->GetClass() == Settings->RuneSelfDamageEffect.Get()) ++SelfEffects;
        });
    auto &Received = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED);
    int32 Charges = 0;
    const auto OnCharge = Received.AddLambda([&](const FGameplayEventData *Event) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        TestTrue(TEXT("the cost carries the self origin"), Event->InstigatorTags.HasTagExact(GAS_HIT_SELF)
            && Context && Context->ResolvedDamage.Origin == GAS_HIT_SELF);
        TestEqual(TEXT("listeners see the price"), Event->EventMagnitude, Cost);
        ++Charges;
    });
    ON_SCOPE_EXIT {
        ASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Effect);
        ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).Remove(OnCharge);
    };
    if (!TestTrue(TEXT("the authority pays the price"), Price.Pay(Paid))) return false;
    if (!TestTrue(TEXT("Pay from the same actorless balance"), Spend())) return false;
    TestEqual(TEXT("both pay the same health"), Balance.GetHealth(), RuneAbilityTestHealthOf(ASC));
    TestEqual(TEXT("both keep the same shield"), Balance.GetShield(), RuneAbilityTestShield(ASC));
    TestEqual(TEXT("the price does not apply a self-damage effect"), SelfEffects, 0);
    TestEqual(TEXT("one payment raises one damage event"), Charges, 1);
    TestEqual(TEXT("an invincible caster still pays once"), RuneAbilityTestHealthOf(ASC), Maximum - Cost);
    TestEqual(TEXT("shield cannot pay a health cost"), RuneAbilityTestShield(ASC), Maximum);
    TestEqual(TEXT("a payment does not count as a strike"), Pawn->GetCachedLife()->GetStrikeCount(), Strikes);
    UMythicAttributeSet_Life::SeedHealth(*ASC, Cost);
    if (!Payments.Initialize(Balance, Cost, Maximum)) return false;
    TestFalse(TEXT("Reject an unaffordable commitment"), Spend());
    TestEqual(TEXT("Rejection leaves the balance intact"), Balance.GetHealth(), Cost);
    TestFalse(TEXT("the last health cannot be spent"), Price.CanPay());
    TestFalse(TEXT("an old admission cannot pay twice"), Price.Pay(Paid));
    TestEqual(TEXT("a stale activation cannot kill its caster"), RuneAbilityTestHealthOf(ASC), Cost);

    UMythicAttributeSet_Life::SeedHealth(*ASC, Cost * 2.f);
    TestTrue(TEXT("one price is affordable with twice the cost"), Price.CanPay());
    if (!Payment->AddTo(Price)) return false;
    TestFalse(TEXT("both prices must leave the caster alive"), Price.CanPay());
    TestFalse(TEXT("a combined health price cannot partially commit"), Price.Pay(Paid));
    TestEqual(TEXT("rejected payments publish no damage"), Charges, 1);
    TestEqual(TEXT("neither part was debited"), RuneAbilityTestHealthOf(ASC), Cost * 2.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneKillRoutingTest,
    "Mythic.GAS.Rune.KillRouting",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneKillRoutingTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the pawn spawned"), Pawn)) {
        return false;
    }
    UMythicAbilitySystemComponent *ASC = Pawn->AbilitySystem;
    UMythicRuneTestSeamAbility *Rune = UMythicRuneTestSeamAbility::Equip(ASC);
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }

    FGameplayEventData Felled;
    Felled.EventTag = GAS_EVENT_HARVEST_STRUCK;
    Felled.EventMagnitude = 3.0f;
    Felled.InstigatorTags.AddTag(HARVEST_FELLED);
    FGameplayEventData Struck;
    Struck.EventTag = GAS_EVENT_HARVEST_STRUCK;
    Struck.EventMagnitude = 1.0f;
    FGameplayEventData Kill;
    Kill.EventTag = GAS_EVENT_KILL;

    ASC->HandleGameplayEvent(GAS_EVENT_HARVEST_STRUCK, &Felled);
    TestEqual(TEXT("a felled node is not a kill while the rule is not held"), Rune->KillCount, 0);

    ASC->AddLooseGameplayTag(RUNE_RULE_FELLEDISKILL);
    ASC->HandleGameplayEvent(GAS_EVENT_HARVEST_STRUCK, &Felled);
    TestEqual(TEXT("a felled node is a kill while Rune.Rule.FelledIsKill is held"), Rune->KillCount, 1);

    ASC->HandleGameplayEvent(GAS_EVENT_HARVEST_STRUCK, &Struck);
    TestEqual(TEXT("a strike that felled nothing is never a kill"), Rune->KillCount, 1);

    ASC->HandleGameplayEvent(GAS_EVENT_KILL, &Kill);
    TestEqual(TEXT("GAS.Event.Kill is always a kill"), Rune->KillCount, 2);

    ASC->RemoveLooseGameplayTag(RUNE_RULE_FELLEDISKILL);
    ASC->HandleGameplayEvent(GAS_EVENT_HARVEST_STRUCK, &Felled);
    TestEqual(TEXT("releasing the rule stops felled nodes counting"), Rune->KillCount, 2);

    ASC->HandleGameplayEvent(GAS_EVENT_KILL, &Kill);
    TestEqual(TEXT("and leaves real kills alone"), Rune->KillCount, 3);

    AddInfo(FString::Printf(TEXT("events sent: 6, kills routed: %d"), Rune->KillCount));
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
UE_DEFINE_GAMEPLAY_TAG_STATIC(RuneTest_KillCredit, "Rune.Automation.KillCredit");
UE_DEFINE_GAMEPLAY_TAG_STATIC(RuneTest_Work, "Rune.Automation.Work");
UE_DEFINE_GAMEPLAY_TAG_STATIC(RuneTest_Equipped, "Rune.Automation.Equipped");
UE_DEFINE_GAMEPLAY_TAG_STATIC(RuneTest_Ready, "Rune.Automation.Ready");
UE_DEFINE_GAMEPLAY_TAG_STATIC(RuneTest_Stamina, "Rune.Automation.Stamina");

UMythicRuneDefinition *FindRuneAbilityTestDefinition(FName Name) {
    TArray<FAssetData> Assets;
    UMythicAssetManager::DefinitionRegistry().GetAssetsByClass(
        UMythicRuneDefinition::StaticClass()->GetClassPathName(), Assets);
    const auto *Entry = Assets.FindByPredicate([Name](const FAssetData &Asset) { return Asset.AssetName == Name; });
    return Entry ? Cast<UMythicRuneDefinition>(Entry->GetAsset()) : nullptr;
}
static AMythicPlayerState *RuneWearer(UWorld &World, TConstArrayView<UMythicRuneDefinition *> Definitions) {
    auto *Player = World.SpawnActor<AMythicPlayerState>();
    if (!Player) return nullptr;
    InitializeAbilityTestPlayer(Player, false);
    auto *System = Player->GetMythicAbilitySystemComponent();
    for (const auto *Definition : Definitions) {
        if (!Definition) return nullptr;
        if (Definition->RequiredTag.IsValid()) System->AddLooseGameplayTag(Definition->RequiredTag);
    }
    return Player;
}

/** A whole player with a body on Mass, since that is where a rune's bonus is held. */
static AMythicCharacter_Player *SpawnRuneBonusTestPlayer(UWorld *World) {
    auto *Player = RuneWearer(*World, {});
    return Player ? InitializeAbilityTestAvatar<AMythicPlayerController>(Player) : nullptr;
}

static UMythicGA_Rune *WornRune(AMythicPlayerState &Player, const UMythicRuneDefinition &Definition) {
    const auto *Runes = Player.GetRuneComponent();
    return Runes->GetActiveRune(Runes->FindSlotOfRune(&Definition));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneAvatarTest, "Mythic.GAS.Rune.ChangePawn",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneAvatarTest::RunTest(const FString &) {
    FMythicRuneAbilityTestFixture Fixture;
    ON_SCOPE_EXIT { if (Fixture.GameInstance) DestroyOwnedAbilityTestWorld(Fixture.GameInstance); };
    if (!BuildRuneAbilityTestWorld(*this, Fixture)) return false;
    auto *Definition = NewObject<UMythicRuneDefinition>();
    Definition->Ability = UMythicRuneTestSeamAbility::StaticClass();
    auto *Player = RuneWearer(*Fixture.World, {Definition});
    if (!Player) return false;
    auto *Runes = Player->GetRuneComponent();
    Runes->ServerEquipRune(0, Definition);
    auto *Rune = Cast<UMythicRuneTestSeamAbility>(Runes->GetActiveRune(0));
    if (!TestNotNull(TEXT("A socket can start before the first pawn arrives"), Rune)) return false;
    auto *First = InitializeAbilityTestAvatar(Player);
    if (!First || !First->GetController()) return false;
    First->OnFallDamageResolved.Broadcast(0.f, 0.f, false);
    TestEqual(TEXT("The first landing reaches the waiting rune"), Rune->LandedCount, 1);

    auto *Next = Fixture.World->SpawnActor<AMythicCharacter_Player>();
    if (!Next) return false;
    First->GetController()->Possess(Next);
    First->OnFallDamageResolved.Broadcast(0.f, 0.f, false);
    TestEqual(TEXT("The original pawn no longer triggers the rune"), Rune->LandedCount, 1);
    Next->OnFallDamageResolved.Broadcast(0.f, 0.f, false);
    return TestTrue(TEXT("The new pawn reaches the same rune exactly once"),
        Rune == Runes->GetActiveRune(0) && Rune->LandedCount == 2);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneCooldownTest, "Mythic.GAS.Rune.Cooldown",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneCooldownTest::RunTest(const FString &) {
    FMythicRuneAbilityTestFixture Fixture;
    ON_SCOPE_EXIT { if (Fixture.GameInstance) DestroyOwnedAbilityTestWorld(Fixture.GameInstance); };
    if (!BuildRuneAbilityTestWorld(*this, Fixture)) return false;
    auto *World = Fixture.World;
    auto *Ember = FindRuneAbilityTestDefinition(TEXT("Rune_LastEmber"));
    auto *Other = FindRuneAbilityTestDefinition(TEXT("Rune_Threadneedle"));
    UMythicRuneDefinition *Definitions[] = {Ember, Other};
    auto *Player = RuneWearer(*World, Definitions);
    if (!TestNotNull(TEXT("Both shipped definitions are available"), Player)) return false;
    auto *Runes = Player->GetRuneComponent();
    auto *Skills = Player->GetSkillComponent();
    Runes->GrantSlot();
    Runes->ServerEquipRune(0, Ember);
    auto *First = WornRune(*Player, *Ember);
    if (!TestNotNull(TEXT("Last Ember is active"), First)) return false;
    TestFalse(TEXT("A fresh rune has no cooldown"), First->IsRuneOnCooldown());
    TestFalse(TEXT("An empty request is refused"), First->StartRuneCooldown(0.f));
    if (!TestTrue(TEXT("The five second cooldown starts"), First->StartRuneCooldown(5.f))) return false;
    const FSoftObjectPath Source(Ember);
    const auto Original = Skills->GetSourceCooldown(Source);
    TestEqual(TEXT("The initial duration is five seconds"), First->GetRuneCooldownRemaining(), 5.f, .01f);
    Runes->ServerMoveRune(0, 1);
    Runes->ServerUnequipRune(1);
    Runes->ServerEquipRune(0, Other);
    AdvanceRuneAbilityTestWorld(World, 2.f);
    auto *Replacement = WornRune(*Player, *Other);
    if (!TestNotNull(TEXT("The replacement is active"), Replacement)) return false;
    TestFalse(TEXT("The socket does not pass its cooldown to another rune"), Replacement->IsRuneOnCooldown());
    auto Saved = Skills->CaptureAbilityCooldowns();
    if (!TestTrue(TEXT("The unworn rune keeps the remaining time"), Saved.Num() == 1 && Saved[0].Source == Source
            && FMath::IsNearlyEqual(Saved[0].RemainingSeconds, 3.f, .05f))) return false;

    Runes->ServerEquipRune(1, Ember);
    auto *Again = WornRune(*Player, *Ember);
    if (!TestTrue(TEXT("A new instance inherits the original deadline"), Again && Again != First
            && Again->IsRuneOnCooldown() && Skills->GetSourceCooldown(Source).GetDeadline() == Original.GetDeadline())) return false;
    TestEqual(TEXT("The new socket shows the remaining time"), Runes->GetRuneHudRemainingSeconds(1), 3.f, .05f);
    const auto *Badge = Runes->GetRuneHudStates().FindByPredicate([](const auto &Row) { return Row.SlotIndex == 1; });
    TestTrue(TEXT("The sweep resumes partway through"), Badge && Badge->State == EMythicRuneHudState::Cooldown
        && FMath::IsNearlyEqual(Badge->ServerEndTimeSeconds - Badge->ServerStartTimeSeconds, 5., .01));

    auto *Loaded = RuneWearer(*World, Definitions);
    if (!Loaded) return false;
    TestTrue(TEXT("The other character starts ready"), Loaded->GetSkillComponent()->GetSourceCooldown(Source).GetDuration().IsZero());
    Saved[0].SavedAtUtc = FDateTime::UtcNow() - FTimespan::FromSeconds(1.);
    Loaded->GetSkillComponent()->RestoreAbilityCooldowns(Saved);
    Loaded->GetRuneComponent()->RestoreRunes({TSoftObjectPtr<UMythicRuneDefinition>(Ember)}, Runes->GetUnlockedSlots());
    auto *Resumed = WornRune(*Loaded, *Ember);
    if (!TestTrue(TEXT("Time offline counts once"), Resumed && FMath::IsNearlyEqual(Resumed->GetRuneCooldownRemaining(), 2.f, .25f))) return false;
    AdvanceRuneAbilityTestWorld(World, 2.2f);
    TestFalse(TEXT("The restored rune expires first"), Resumed->IsRuneOnCooldown());
    TestTrue(TEXT("The original character is still waiting"), Again->IsRuneOnCooldown());
    AdvanceRuneAbilityTestWorld(World, 1.f);
    TestFalse(TEXT("The original cooldown is over"), Again->IsRuneOnCooldown());
    TestTrue(TEXT("The rune was notified on its current socket"), Runes->GetRuneHudState(1) == EMythicRuneHudState::Ready);
    return TestTrue(TEXT("No expired timer is saved"), Skills->CaptureAbilityCooldowns().IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneCooldownReductionTest, "Mythic.GAS.Rune.CooldownReduction",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneCooldownReductionTest::RunTest(const FString &) {
    FMythicRuneAbilityTestFixture Fixture;
    ON_SCOPE_EXIT { if (Fixture.GameInstance) DestroyOwnedAbilityTestWorld(Fixture.GameInstance); };
    if (!BuildRuneAbilityTestWorld(*this, Fixture)) return false;
    auto *Definition = FindRuneAbilityTestDefinition(TEXT("Rune_LastEmber"));
    auto *Player = RuneWearer(*Fixture.World, {Definition});
    if (!Player) return false;
    auto *ASC = Player->GetMythicAbilitySystemComponent();
    Player->GetRuneComponent()->ServerEquipRune(0, Definition);
    auto *Rune = WornRune(*Player, *Definition);
    if (!TestNotNull(TEXT("Last Ember is active"), Rune)) return false;
    const auto Check = [&](float Reduction, float Expected) {
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetCooldownReductionAttribute(), Reduction);
        TestTrue(FString::Printf(TEXT("Reduction %g leaves %g seconds"), Reduction, Expected),
            Rune->StartRuneCooldown(100.f) && FMath::IsNearlyEqual(Rune->GetRuneCooldownRemaining(), Expected, .05f));
    };
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute(), .6f);
    Check(.3f, 70.f);
    Check(-1.f, 100.f);
    Check(.9f, 40.f);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute(), -1.f);
    Check(.3f, 100.f);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute(), .9f);
    Check(.95f, 10.f);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute(), 1.f);
    Check(1.f, 0.f);
    return TestTrue(TEXT("No hidden minimum remains"),
        !Rune->IsRuneOnCooldown() && Player->GetSkillComponent()->CaptureAbilityCooldowns().IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneGuardDebtTest, "Mythic.GAS.Rune.GuardDebt",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneGuardDebtTest::RunTest(const FString &) {
    const auto Exercise = [](FAutomationTestBase &Test, MythicEffectStudy::FCohort &Group,
                             const UMythicItemizationDataRegistrySubsystem &) {
        auto &Fixture = Group.Fixture;
        auto *Ember = FindRuneAbilityTestDefinition(TEXT("Rune_LastEmber"));
        auto *Player = RuneWearer(*Fixture.World, {Ember});
        if (!Player) return false;
        auto *Avatar = InitializeAbilityTestAvatar(Player);
        if (!Avatar || !InitializeLandingWorld(Fixture.World)) return false;
        auto *System = Player->GetMythicAbilitySystemComponent();
        System->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 1000.f);
        UMythicAttributeSet_Life::SeedHealth(*System, 100.f);
        System->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetMaxShieldAttribute(), 0.f);
        UMythicAttributeSet_Defense::SeedShield(*System, 0.f);
        auto *Runes = Player->GetRuneComponent();
        Runes->ServerEquipRune(0, Ember);
        auto *Rune = Runes->GetActiveRune(0);
        if (!Test.TestNotNull(TEXT("Last Ember is worn"), Rune)) return false;
        ApplyRuneAbilityTestDamage(System, 1.f);
        if (!Test.TestTrue(TEXT("A wound at low health lights Last Ember"), Rune->IsRuneGuardActive())) return false;

        const float Protected = RuneAbilityTestShield(System);
        const float Before = RuneAbilityTestHealthOf(System);
        Rune->DealRuneSelfDamage(2.f, {});
        Test.TestEqual(TEXT("A direct health cost is paid immediately"), RuneAbilityTestHealthOf(System), Before - 2.f);
        Test.TestEqual(TEXT("The guard did not pay the health cost"), RuneAbilityTestShield(System), Protected);

        const FGuid Other = System->GrantOwnedShield(Avatar, FGuid::NewGuid(), TEXT("Other"), 5.f, 1.f);
        if (!Test.TestTrue(TEXT("A second shield expires first"), Other.IsValid())) return false;
        UMythicDamageApplication::ApplyLanding(*Avatar, 1800.f);
        Test.TestEqual(TEXT("The shorter shield spent its five points"), System->GetOwnedShieldRemaining(Other), 0.f);
        const float Deferred = Protected - RuneAbilityTestShield(System);
        if (!Test.TestTrue(TEXT("The rune absorbed the rest of the fall"), Deferred > 0.f)) return false;
        Test.TestEqual(TEXT("The fall left health intact"), RuneAbilityTestHealthOf(System), Before - 2.f);

        Rune->EndRuneGuard();
        Test.TestEqual(TEXT("Only the amount this guard paid becomes debt"), RuneAbilityTestHealthOf(System), Before - 2.f - Deferred, .01f);
        Test.TestFalse(TEXT("Paying the debt cannot start a second guard"), Rune->IsRuneGuardActive());
        Test.TestEqual(TEXT("The character keeps no extra shield"), RuneAbilityTestShield(System), 0.f);
        return Test.TestTrue(TEXT("The rune enters cooldown after the payment"),
            Rune->IsRuneOnCooldown() && Runes->GetRuneHudState(0) == EMythicRuneHudState::Cooldown);
    };
    ADD_LATENT_AUTOMATION_COMMAND(MythicEffectStudy::FStatStudy(*this, Exercise));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneCommitmentTest, "Mythic.GAS.Rune.CommittedSocket",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneCommitmentTest::RunTest(const FString &) {
    FMythicRuneAbilityTestFixture Fixture;
    ON_SCOPE_EXIT { if (Fixture.GameInstance) DestroyOwnedAbilityTestWorld(Fixture.GameInstance); };
    if (!BuildRuneAbilityTestWorld(*this, Fixture)) return false;
    auto *Ember = FindRuneAbilityTestDefinition(TEXT("Rune_LastEmber"));
    auto *Wager = FindRuneAbilityTestDefinition(TEXT("Rune_BloodWager"));
    auto *Flight = FindRuneAbilityTestDefinition(TEXT("Rune_Featherfall"));
    auto *Other = FindRuneAbilityTestDefinition(TEXT("Rune_Threadneedle"));
    auto *Player = RuneWearer(*Fixture.World, {Ember, Wager, Flight, Other});
    if (!Player) return false;
    auto *Runes = Player->GetRuneComponent();
    Runes->GrantSlot();
    Runes->ServerEquipRune(1, Other);
    for (auto *Definition : {Ember, Wager}) {
        Runes->ServerEquipRune(0, Definition);
        auto *Active = WornRune(*Player, *Definition);
        if (!TestNotNull(TEXT("The rune is worn"), Active)) return false;
        Active->SetRuneHudState(EMythicRuneHudState::Active);
        int32 OtherSlot;
        TestTrue(TEXT("The picker explains why the slot is busy"),
            Runes->CanEquipRune(0, Flight, OtherSlot) == EMythicRuneRefusal::ActiveCommitment);
        Runes->ServerUnequipRune(0);
        Runes->ServerEquipRune(0, Flight);
        Runes->ServerMoveRune(1, 0);
        TestTrue(TEXT("Removing, replacing or moving over a commitment preserves both runes"),
            WornRune(*Player, *Definition) == Active && Runes->GetRuneInSlot(0) == Definition && Runes->GetRuneInSlot(1) == Other);
        Active->SetRuneHudState(EMythicRuneHudState::Hidden);
        Runes->ServerUnequipRune(0);
        TestNull(TEXT("Settling releases the socket"), Runes->GetRuneInSlot(0));
    }
    Runes->ServerEquipRune(0, Flight);
    TestTrue(TEXT("Featherfall is a continuous passive"), Runes->GetRuneHudState(0) == EMythicRuneHudState::Active);
    Runes->ServerUnequipRune(0);
    return TestNull(TEXT("A continuous passive can still be taken off"), Runes->GetRuneInSlot(0));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRunePassageTest, "Mythic.GAS.Rune.MassPassage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunePassageTest::RunTest(const FString &) {
    MythicEffectStudy::FCohort Group;
    if (!Group.Start()) return false;
    auto *World = Group.Fixture.World;
    auto *Definition = FindRuneAbilityTestDefinition(TEXT("Rune_Threadneedle"));
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    auto *Parties = World->GetSubsystem<UMythicPartySubsystem>();
    if (!Player || !Definition || !Parties) return false;
    InitializeAbilityTestPlayer(Player, false);
    auto *Avatar = InitializeAbilityTestAvatar(Player);
    auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
    auto *Runes = Player->GetRuneComponent();
    auto *ASC = Player->GetMythicAbilitySystemComponent();
    const auto *Utility = ASC->GetSet<UMythicAttributeSet_Utility>();
    if (!Life || !Runes || !Utility) return false;
    if (Definition->RequiredTag.IsValid()) ASC->AddLooseGameplayTag(Definition->RequiredTag);
    Runes->ServerEquipRune(0, Definition);
    if (!TestTrue(TEXT("Threadneedle is in the first socket"), Runes->GetRuneInSlot(0) == Definition)) return false;

    const auto &Settings = *GetDefault<UMythicControlsSettings>();
    const FVector Start = Avatar->GetActorLocation();
    const FVector End = Start + Avatar->GetActorForwardVector() * Settings.DashDistance;
    const auto Faction = MythicTestIdentity::CivicFaction(*Group.Living);
    if (!Faction.IsValid()) return false;
    const auto Guard = MythicTestIdentity::SpawnNpc(*Group.Living, MythicTestIdentity::GuardRole(), Faction, (Start + End) * .5);
    if (!Guard.IsSet()) return false;
    const auto Id = Group.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId();
    auto *Standing = Player->GetFactionStanding();
    Standing->SetStanding(Faction, Standing->GetHostileThreshold());
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetStaminaCostReductionAttribute(), .5f);
    const float Before = Life->GetCurrentStamina();
    const auto Dash = [&] {
        float Paid = 0.f;
        if (!Life->PayStamina(Settings.DashStaminaCost, Paid) || Paid <= 0.f) return 0.f;
        ASC->OnAbilityMovementStarted.Broadcast({nullptr, Start, Paid});
        ASC->OnAbilityMovementEnded.Broadcast(nullptr, End);
        return Paid;
    };
    const float Charged = Dash();
    if (!TestTrue(TEXT("The enemy earns one refund at the discounted price"),
            Charged > 0.f && Charged < Settings.DashStaminaCost && Life->GetCurrentStamina() == Before
            && Runes->GetRuneHudState(0) == EMythicRuneHudState::Active)) return false;
    if (!Parties->AddCompanion(Player->GetCanonicalPlayerKey(), Id)) return false;
    if (!TestTrue(TEXT("The same guard as a companion gives no refund"),
            Dash() == Charged && Life->GetCurrentStamina() == Before - Charged * 2.f
            && Runes->GetRuneHudState(0) == EMythicRuneHudState::Cooldown)) return false;
    ASC->OnAbilityMovementEnded.Broadcast(nullptr, End);
    TestEqual(TEXT("Repeating the end cannot charge again"), Life->GetCurrentStamina(), Before - Charged * 2.f);
    AddInfo(FString::Printf(TEXT("Threadneedle stamina=%g paid=%g refunded=%g missed=%g"),
        Before, Charged, Charged, Before - Life->GetCurrentStamina()));
    return TestNull(TEXT("The guard needed no ability actor"), Group.Living->FindHusk(Guard));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneStillTest, "Mythic.GAS.MassExperiment.RuneStill",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneStillTest::RunTest(const FString &) {
    using namespace UE::MassAbilities;
    MythicEffectStudy::FCohort Group;
    auto *World = Group.Fixture.World;
    if (!World) return false;
    const int32 Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(World->GetNetMode());
    if (!Group.Create(1, Held)) return false;
    auto *Pawn = SpawnRuneBonusTestPlayer(World);
    auto *Definition = FindRuneAbilityTestDefinition(TEXT("Rune_RootedStance"));
    if (!Pawn || !Pawn->GetCachedLife() || !Definition || !Definition->Ability) return false;
    auto *ASC = Pawn->GetPlayerState<AMythicPlayerState>()->GetMythicAbilitySystemComponent();
    auto *Life = Pawn->GetCachedLife();
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    const float Interval = Settings->MovementSampleIntervalSeconds;
    const auto Radius = UMythicAttributeSet_Offense::GetSkillRadiusBonusAttribute();
    const auto Discount = UMythicAttributeSet_Utility::GetStaminaCostReductionAttribute();
    const float BaseRadius = ASC->GetNumericAttribute(Radius);
    const float BaseDiscount = ASC->GetNumericAttribute(Discount);
    const auto Range = FGameplayTag::RequestGameplayTag(TEXT("Rune.Param.RootedStance.Radius"));
    const auto Cut = FGameplayTag::RequestGameplayTag(TEXT("Rune.Param.RootedStance.CostCut"));
    const float Bonus = Definition->GetParameterMidpoint(Range, 0.f);
    const float Saving = Definition->GetParameterMidpoint(Cut, 0.f);
    const float Delay = Definition->GetParameterMidpoint(
        FGameplayTag::RequestGameplayTag(TEXT("Rune.Param.RootedStance.PlantSeconds")), 0.f) - Interval;
    if (!TestTrue(TEXT("A short stop can end before the grace period or the rune deadline"),
            Interval > 0.f && Interval < Settings->StillGraceSeconds && Delay > Interval && Bonus > 0.f && Saving > 0.f)) return false;

    auto *Profile = NewObject<UMassAbilityProfile>();
    constexpr float Cost = 20.f;
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetMaxStaminaAttribute(), Cost);
    Profile->Parameters = {{Range, BaseRadius}, {Cut, BaseDiscount}, {RuneTest_Stamina, Cost}};
    auto *Rune = NewObject<UMassAbilitySet>();
    Rune->GrantedTags.AddTag(RuneTest_Equipped);
    auto *Wait = NewObject<UMassAbilityAction>();
    Wait->Action.Source = FGameplayTagQuery::MakeQuery_MatchNoTags(FGameplayTagContainer(TAG_GAS_State_Mounted));
    Wait->Action.Duration.Fixed = Delay;
    Wait->Action.Tasks = {{{}, {{}, Delay}, RuneTest_Ready},
        {GAS_STATE_MOVING, {}, GAS_STATE_MOVING, EMassAbilityResponse::Cancel},
        {TAG_GAS_State_Mounted, {}, TAG_GAS_State_Mounted, EMassAbilityResponse::Cancel}};
    Rune->Actions.Add(TEXT("Wait"), Wait);
    auto *Reward = NewObject<UMassAbilityEffect>();
    Reward->Effect.ApplicationTag = RuneTest_Ready;
    Reward->Effect.GrantedTags.AddTag(GAS_IMMUNE_HARDCC);
    Reward->Effect.Lifetime = EMassEffectLifetime::Infinite;
    Reward->Effect.Modifiers = {{Range, EMassAbilityOperation::AddBase, Bonus}, {Cut, EMassAbilityOperation::AddBase, Saving}};
    FGameplayTagQueryExpression Lost;
    Lost.AnyExprMatch()
        .AddExpr(FGameplayTagQueryExpression().NoTagsMatch().AddTag(RuneTest_Equipped))
        .AddExpr(FGameplayTagQueryExpression().AnyTagsMatch().AddTag(GAS_STATE_MOVING).AddTag(TAG_GAS_State_Mounted));
    Reward->Effect.RemoveWhen = FGameplayTagQuery::BuildQuery(Lost);
    Rune->Applications.Add(Reward);
    auto *Running = NewObject<UMassAbilitySet>();
    Running->GrantedTags.AddTag(GAS_STATE_MOVING);
    auto *Riding = NewObject<UMassAbilitySet>();
    Riding->GrantedTags.AddTag(TAG_GAS_State_Mounted);
    const FAbilitySetSource Slots[]{{FGuid(1, 0, 0, 0), Rune}, {FGuid(2, 0, 0, 0), Running}, {FGuid(3, 0, 0, 0), Riding}};
    FText Error;
    auto Kit = FAbilityLoadout::Compile(*Profile, Slots, Error);
    if (!Kit) {
        AddError(Error.ToString());
        return false;
    }
    FMassAbilityWorkspace Work;
    TArray<FModifierInput> Inputs;
    Inputs.SetNum(Kit->Program.NumInputs());
    FModifierValue Values[3];
    FMassAbilityRows Rows{Values, Inputs};
    const int32 Energy = Kit->Program.FindValue(RuneTest_Stamina);
    const auto &Reach = Values[Kit->Program.FindValue(Range)];
    const auto &Reduction = Values[Kit->Program.FindValue(Cut)];
    const auto Travel = FVector::ForwardVector * (Settings->MovingSpeedThresholdCmPerSec + 1.f);
    const FParticipant Player{1, uint32(Pawn->GetUniqueID())};
    auto &Actions = Kit->Actions;
    auto &Effects = Kit->Effects;
    const auto TickTimers = [&](float Seconds) {
        ++GFrameCounter;
        World->GetTimerManager().Tick(Seconds);
    };
    int32 Applications = 0;
    for (const auto Owner : {Player, MythicEffectStudy::Participant(Group, 0)}) {
        if (!Kit->Initialize(Rows, {}, Work)) return false;
        auto *Reference = EquipTestRune(ASC, Definition->Ability, Definition);
        if (!Reference) return false;
        const auto Give = [&](int32 I) { return Kit->Give(Owner, Slots[I].Id, Rows, Work); };
        const auto Take = [&](FGrantHandle Handle) { return Kit->Revoke(Handle, Owner, Rows, Work); };
        auto Source = Give(0);
        if (!Source.IsValid()) return false;
        FActionHandle Cast;
        uint64 Input = 0;
        const auto Stop = [&](EActionResult Expected = EActionResult::Accepted) {
            Life->SampleMovement({}, {}, false);
            return Actions.Request({Owner, Owner, Kit->Action(Source, TEXT("Wait")), ++Input}, Rows, {}, Cast) == Expected;
        };
        const auto Check = [&](float Advance, bool bActive) {
            TickTimers(Advance);
            const FTimespan Until = Actions.GetTime() + FTimespan::FromSeconds(Advance);
            FAbilityStep Step;
            FGameplayTag Signal;
            for (;;) {
                const auto Next = Step.Next(Until, Actions, Effects);
                if (Next == EAbilityStep::Done) break;
                if (Next == EAbilityStep::Effect) {
                    if (!Effects.Resolve(Step.Effect, Rows, {}, [](int32, float &) { return true; }, Signal)) return false;
                    continue;
                }
                if (Next != EAbilityStep::Action || Step.Action.Source != Owner) return false;
                if (Step.Action.Stage != EActionStage::Signal || Step.Action.bSignalOnly) continue;
                const auto Request = Effects.RequestFor(Step.Action, Owner, Input);
                if (Effects.Apply(Request, Values) != EEffectResult::Applied) return false;
                ++Applications;
            }
            const float NativeRadius = ASC->GetNumericAttribute(Radius);
            const float NativeDiscount = ASC->GetNumericAttribute(Discount);
            if (!Life->AdjustStamina(Cost)) return false;
            const FExecutedModifier Payment{Energy, EModifierOp::AddBase, -FMythicLifeRules::EffectiveStaminaCost(Cost, Reduction.Current)};
            if (!Life->TrySpendStamina(Cost) || !Kit->Program.SetBase(Rows, RuneTest_Stamina, Cost, Work)
                || !Kit->Program.Execute(Rows, MakeArrayView(&Payment, 1), 1, [](int32, float &Next) { return Next >= 0.f; }, Work)) return false;
            return TestTrue(TEXT("The equipped rune increases reach only after an uninterrupted stop"),
                       FMath::IsNearlyEqual(NativeRadius, BaseRadius + (bActive ? Bonus : 0.f)))
                && TestTrue(TEXT("Stun and freeze protection starts and ends with the reach bonus"),
                       ASC->GetTagCount(GAS_IMMUNE_HARDCC) == int32(bActive)
                       && Effects.CountTag(Owner, GAS_IMMUNE_HARDCC) == int32(bActive))
                && TestTrue(TEXT("The stamina saving follows the same deadline"),
                       FMath::IsNearlyEqual(NativeDiscount, BaseDiscount + (bActive ? Saving : 0.f)))
                && TestTrue(TEXT("The same wait, cancellation and removal rules govern both owners"),
                       FMath::IsNearlyEqual(Reach.Current, NativeRadius) && FMath::IsNearlyEqual(Reduction.Current, NativeDiscount)
                       && FMath::IsNearlyEqual(Values[Energy].Current, Life->GetCurrentStamina()));
        };
        const auto Move = [&] { Life->SampleMovement({}, Travel, false); };
        const auto Hold = [&] {
            if (!Stop()) return false;
            for (float Elapsed = Interval; Elapsed < Delay; Elapsed += Interval) Life->SampleMovement({}, {}, false);
            return Check(Delay - .01f, false) && Check(.02f, true);
        };

        TickTimers(0.f);
        Move();
        if (!Stop() || !Check(Interval, false)) return false;
        Move();
        if (!TestTrue(TEXT("The brief stop leaves the travelling tag in place"), ASC->HasMatchingGameplayTag(GAS_STATE_MOVING))
            || !Actions.Signal(Owner, Cast, 1, GAS_STATE_MOVING) || !Check(Delay, false)) return false;

        if (!Stop() || !Check(Interval, false)) return false;
        ASC->AddLooseGameplayTag(TAG_GAS_State_Mounted);
        if (!Actions.Signal(Owner, Cast, 1, TAG_GAS_State_Mounted) || !Check(Delay, false)) return false;
        ASC->RemoveLooseGameplayTag(TAG_GAS_State_Mounted);

        Move();
        if (!Hold()) return false;
        Move();
        const auto Moving = Give(1);
        if (!Moving.IsValid() || !Check(0.f, false) || !Take(Moving) || !Hold()) return false;
        ASC->AddLooseGameplayTag(TAG_GAS_State_Mounted);
        const auto Mounted = Give(2);
        if (!Mounted.IsValid() || !Check(0.f, false)) return false;
        const auto StopWhileRiding = [&] {
            Move();
            return Stop(EActionResult::Source) && !Actions.NumTimers() && Check(Delay + Interval, false);
        };
        if (!TestTrue(TEXT("Stopping while mounted cannot start the bonus"), StopWhileRiding())) return false;
        Reference->Detach();
        if (!Take(Source)) return false;
        Reference = EquipTestRune(ASC, Definition->Ability, Definition);
        if (!Reference) return false;
        Source = Give(0);
        if (!Source.IsValid() || !TestTrue(TEXT("Equipping during a ride keeps the same requirement"), StopWhileRiding())
            || !Take(Mounted)) return false;
        ASC->RemoveLooseGameplayTag(TAG_GAS_State_Mounted);

        Move();
        if (!Stop() || !Check(Interval, false)) return false;
        Reference->Detach();
        if (!Take(Source) || !Check(Delay, false)) return false;

        Reference = EquipTestRune(ASC, Definition->Ability, Definition);
        if (!Reference) return false;
        Source = Give(0);
        Move();
        if (!Source.IsValid() || !Hold()) return false;
        Reference->Detach();
        if (!Take(Source) || !Check(0.f, false) || Actions.NumActive() || Actions.NumTimers()) return false;
    }
    AddInfo(FString::Printf(TEXT("RuneStill delay=%g range=%g saving=%g applications=%d occupied=%d"),
        Delay, Bonus, Saving, Applications, Held));
    return TestTrue(TEXT("Three completed waits per owner with no component available"),
        Applications == 6 && Group.Living->NumActiveHusks() == Held && Group.Matches(0));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneMotionTest, "Mythic.GAS.MassExperiment.RuneMotion",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneMotionTest::RunTest(const FString &) {
    using namespace UE::MassAbilities;
    using namespace MythicCombat;
    MythicEffectStudy::FCohort Group;
    if (!Group.Fixture.World) return false;
    const int32 Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
    if (!TestTrue(TEXT("All NPC components are occupied"), Group.Create(2, Held))) return false;
    auto *Pawn = SpawnRuneBonusTestPlayer(Group.Fixture.World);
    auto *Definition = FindRuneAbilityTestDefinition(TEXT("Rune_WolfsStride"));
    if (!TestTrue(TEXT("The character and the movement rune are available"),
            Pawn && Definition && Definition->Ability && Definition->Parameters.Num() == 1)) return false;
    auto *ASC = Pawn->GetPlayerState<AMythicPlayerState>()->GetMythicAbilitySystemComponent();
    const auto Attribute = UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute();
    const float Base = ASC->GetNumericAttribute(Attribute);
    const float Gain = Definition->GetParameterMidpoint(Definition->Parameters.CreateConstIterator().Key(), 0.f);
    if (!TestTrue(TEXT("The unrolled rune has a positive critical chance bonus"), Gain > 0.f)) return false;

    auto *Profile = NewObject<UMassAbilityProfile>();
    Profile->Parameters = {{GAS_HIT_CRITICAL, Base}};
    auto *Stride = NewObject<UMassAbilitySet>();
    Stride->Modifiers = NewObject<UMassAbilityRuleSet>();
    auto &Bonus = Stride->Modifiers->Modifiers.AddDefaulted_GetRef();
    Bonus.Parameter = GAS_HIT_CRITICAL;
    Bonus.Magnitude = Gain;
    FGameplayTagQueryExpression Condition;
    Condition.AllExprMatch()
        .AddExpr(FGameplayTagQueryExpression().AllTagsMatch().AddTag(GAS_STATE_MOVING))
        .AddExpr(FGameplayTagQueryExpression().NoTagsMatch().AddTag(TAG_GAS_State_Mounted));
    Bonus.Source = FGameplayTagQuery::BuildQuery(Condition);

    auto *Flank = NewObject<UMassAbilitySet>();
    auto &Rear = Flank->Outcomes.AddDefaulted_GetRef();
    Rear.Outcome = GAS_HIT_CRITICAL;
    Rear.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
    auto *Talent = NewObject<UMassAbilitySet>();
    auto &Follow = Talent->Outcomes.AddDefaulted_GetRef();
    Follow.Outcome = GAS_HIT_TALENT;
    Follow.RequiresResults = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_CRITICAL);
    auto *Move = NewObject<UMassAbilitySet>();
    Move->GrantedTags.AddTag(GAS_STATE_MOVING);
    auto *Ride = NewObject<UMassAbilitySet>();
    Ride->GrantedTags.AddTag(TAG_GAS_State_Mounted);
    const FAbilitySetSource Slots[]{{FGuid(1, 0, 0, 0), Stride}, {FGuid(2, 0, 0, 0), Flank},
        {FGuid(3, 0, 0, 0), Talent}, {FGuid(4, 0, 0, 0), Move}, {FGuid(5, 0, 0, 0), Ride}};
    FText Error;
    auto Kit = FAbilityLoadout::Compile(*Profile, Slots, Error);
    if (!Kit) {
        AddError(Error.ToString());
        return false;
    }

    const FParticipant Player{1, uint32(Pawn->GetUniqueID())};
    const auto Agent = MythicEffectStudy::Participant(Group, 0);
    const auto Target = MythicEffectStudy::Participant(Group, 1);
    const float SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    FMassAbilityWorkspace Work;
    FMythicImpactRules Rules;
    const FGuid Seed = FGuid::NewDeterministicGuid(Definition->GetPathName());
    const float BaseChance = DiminishProbability(Base, SoftCap);
    int32 Checks = 0;
    for (const auto Owner : {Player, Agent}) {
        FModifierValue Chance;
        FModifierInput Roll;
        FMassAbilityRows Rows{MakeArrayView(&Chance, 1), MakeArrayView(&Roll, 1)};
        if (!Kit->Initialize(Rows, {}, Work)) return false;
        const auto Give = [&](int32 I) { return Kit->Give(Owner, Slots[I].Id, Rows, Work); };
        const auto Take = [&](FGrantHandle Handle) { return Kit->Revoke(Handle, Owner, Rows, Work); };
        const auto Check = [&](bool bActive, bool bFlank, bool bTalent) {
            const float Native = ASC->GetNumericAttribute(Attribute);
            if (!TestEqual(TEXT("The native rune follows movement and mounting"), Native, Base + (bActive ? Gain : 0.f))
                || !TestTrue(TEXT("The same conditions change the Mass value"), FMath::IsNearlyEqual(Chance.Current, Native))) return false;
            const float NativeChance = DiminishProbability(Native, SoftCap);
            int32 FromStride = 0;
            for (uint32 Index = 0; Index < 256; ++Index) {
                const FHitRollKey Key{Seed, Index};
                const float Sample = FHitRolls(Key).Roll(ERollLane::CriticalHit);
                const bool bNatural = Native > 0.f && RollSucceeds(NativeChance, Sample);
                FromStride += int32(bNatural && !(Base > 0.f && RollSucceeds(BaseChance, Sample)));
                for (const bool bRear : {false, true}) {
                    FMythicHitIntent Intent;
                    const FVector Origin = bRear ? -FVector::ForwardVector : FVector::ForwardVector;
                    if (!Rules.Resolve(*Kit, {Owner, Target, {}, Origin, FTransform::Identity},
                            {Key, {}, MakeArrayView(&Chance.Current, 1), SoftCap}, MakeArrayView(&Intent, 1))) return false;
                    const bool bCrit = bNatural || (bRear && bFlank);
                    if (Intent.bEnabled != bCrit || Intent.bOverridden != (bRear && bFlank)
                        || Rules.Settled.Action.HasTagExact(GAS_HIT_TALENT) != (bCrit && bTalent)) {
                        AddError(FString::Printf(TEXT("RuneMotion roll %u rear=%d expected critical=%d talent=%d"),
                            Index, bRear, bCrit, bCrit && bTalent));
                        return false;
                    }
                    ++Checks;
                }
            }
            return TestEqual(TEXT("Only the active rune adds naturally rolled critical hits"), FromStride > 0, bActive);
        };

        auto *Worn = EquipTestRune(ASC, Definition->Ability, Definition);
        if (!Worn) return false;
        const auto Skill = Give(0);
        const auto Gear = Give(1);
        const auto Trigger = Give(2);
        if (!Skill.IsValid() || !Gear.IsValid() || !Trigger.IsValid() || !Check(false, true, true)) return false;

        ASC->AddLooseGameplayTag(GAS_STATE_MOVING);
        const auto Running = Give(3);
        if (!Running.IsValid() || !Check(true, true, true) || !Take(Gear) || !Check(true, false, true)) return false;
        ASC->AddLooseGameplayTag(TAG_GAS_State_Mounted);
        const auto Mounted = Give(4);
        if (!Mounted.IsValid() || !Check(false, false, true)) return false;
        ASC->RemoveLooseGameplayTag(GAS_STATE_MOVING);
        ASC->RemoveLooseGameplayTag(TAG_GAS_State_Mounted);
        if (!Take(Running) || !Take(Mounted) || !Check(false, false, true)) return false;

        ASC->AddLooseGameplayTag(GAS_STATE_MOVING);
        const auto Again = Give(3);
        if (!Again.IsValid() || !Take(Trigger) || !Check(true, false, false)) return false;
        TArray<FMythicPlayerEffect> Buffs;
        const auto Clock = FMythicVitalSchedule::ForStatus(*ASC);
        const auto Collect = [&] {
            Buffs.Reset();
            Clock->VisitEffects(*ASC, [&](const FMythicPlayerEffect &Effect) {
                if (Effect.Context.GetSourceObject() == Definition) Buffs.Add(Effect);
            });
        };
        if (Clock) Collect();
        if (!TestEqual(TEXT("One movement bonus belongs to this rune"), Buffs.Num(), 1)) return false;
        const auto First = Buffs[0].Handle;
        auto *BonusClass = Buffs[0].Definition->GetClass();
        if (!TestTrue(TEXT("Refreshing a continuous bonus leaves the same copy"),
                Worn->SetRuneBonus(BonusClass, Gain) && Clock->Holds(First)
                && FMath::IsNearlyEqual(ASC->GetNumericAttribute(Attribute), Base + Gain))) return false;
        auto *Second = UMythicRuneTestSeamAbility::Equip(ASC);
        if (!Second || !Second->SetRuneBonus(BonusClass, Gain)) return false;
        if (!TestTrue(TEXT("The same bonus from two separate sockets stacks"),
                FMath::IsNearlyEqual(ASC->GetNumericAttribute(Attribute), Base + Gain + Gain))) return false;
        Worn->Detach();
        if (!TestTrue(TEXT("Unequipping leaves the other source alone"),
                !Clock->Holds(First) && FMath::IsNearlyEqual(ASC->GetNumericAttribute(Attribute), Base + Gain))) return false;
        Second->Detach();
        if (!Take(Skill) || !Check(false, false, false)) return false;
        ASC->RemoveLooseGameplayTag(GAS_STATE_MOVING);
        if (!Take(Again)) return false;
    }
    AddInfo(FString::Printf(TEXT("RuneMotion checks=%d base=%g gain=%g occupied=%d"), Checks, Base, Gain, Held));
    return TestTrue(TEXT("Both NPC identities remain independent of the pool"),
        Group.Living->NumActiveHusks() == Held && Group.Matches(0) && Group.Matches(1));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRuneOutcomeTest, "Mythic.GAS.MassExperiment.RuneOutcomes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneOutcomeTest::RunTest(const FString &) {
    using namespace UE::MassAbilities;
    MythicEffectStudy::FCohort Group;
    if (!Group.Fixture.World) return false;
    const int32 Held = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Group.Fixture.World->GetNetMode());
    if (!TestTrue(TEXT("Reserve every combat component for other characters"), Group.Create(2, Held))) return false;

    auto *Pawn = SpawnRuneBonusTestPlayer(Group.Fixture.World);
    if (!TestNotNull(TEXT("Reference character"), Pawn)) return false;
    auto *ASC = Pawn->GetPlayerState<AMythicPlayerState>()->GetMythicAbilitySystemComponent();
    auto *Rune = UMythicRuneTestSeamAbility::Equip(ASC);
    if (!TestNotNull(TEXT("The reference rune is listening"), Rune)) return false;
    auto *Definition = FindRuneAbilityTestDefinition(TEXT("Rune_IronbarkPact"));
    if (!TestTrue(TEXT("The shipped Ironbark Pact has a rune ability"),
            Definition && Definition->HasPayload())) return false;

    auto *Combat = NewObject<UMassAbilitySet>();
    auto &Enemy = Combat->Outcomes.AddDefaulted_GetRef();
    Enemy.Outcome = RuneTest_KillCredit;
    Enemy.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_EVENT_KILL);

    auto *Pact = NewObject<UMassAbilitySet>();
    FGameplayTagContainer Strike;
    Strike.AddTag(GAS_EVENT_HARVEST_STRUCK);
    Strike.AddTag(HARVEST_FELLED);
    auto &Finish = Pact->Outcomes.AddDefaulted_GetRef();
    Finish.Outcome = RuneTest_KillCredit;
    Finish.Action = FGameplayTagQuery::MakeQuery_MatchAllTags(Strike);
    auto &WorkBonus = Pact->Outcomes.AddDefaulted_GetRef();
    WorkBonus.Outcome = RuneTest_Work;
    WorkBonus.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_EVENT_HARVEST_STRUCK);
    WorkBonus.Source = FGameplayTagQuery::MakeQuery_MatchNoTags(FGameplayTagContainer(GAS_STATE_HEALTH_LOW));

    auto *Listeners = NewObject<UMassAbilitySet>();
    const auto Watch = [&](FName Key, FGameplayTag Event, FGameplayTag Response) -> FMassReactionSpec & {
        auto *Asset = NewObject<UMassAbilityReaction>();
        Asset->Reaction.Listen = Event;
        Asset->Reaction.Response = Response;
        Listeners->Reactions.Add(Key, Asset);
        return Asset->Reaction;
    };
    auto &Follow = Watch(TEXT("Rune"), GAS_EVENT_KILL.GetTag().RequestDirectParent(), RuneTest_KillCredit);
    Follow.bIncludeChildren = true;
    Follow.Action = FGameplayTagQuery::MakeQuery_MatchTag(RuneTest_KillCredit);
    Watch(TEXT("Bounty"), GAS_EVENT_KILL, GAS_EVENT_KILL);
    Watch(TEXT("Work"), GAS_EVENT_HARVEST_STRUCK, GAS_EVENT_HARVEST_STRUCK);

    auto *Wounded = NewObject<UMassAbilitySet>();
    Wounded->GrantedTags.AddTag(GAS_STATE_HEALTH_LOW);
    const FAbilitySetSource Slots[]{{FGuid(1, 0, 0, 0), Combat}, {FGuid(2, 0, 0, 0), Listeners},
        {FGuid(3, 0, 0, 0), Pact}, {FGuid(4, 0, 0, 0), Pact}, {FGuid(5, 0, 0, 0), Wounded}};
    FText Error;
    auto Kit = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), Slots, Error);
    if (!Kit) {
        AddError(Error.ToString());
        return false;
    }

    const FParticipant Player{1, uint32(Pawn->GetUniqueID())};
    const FParticipant Agent = MythicEffectStudy::Participant(Group, 0);
    const FParticipant Target = MythicEffectStudy::Participant(Group, 1);
    FMassAbilityWorkspace Work;
    FReactionBatch Batch;
    FOutcomeSelection Choice;
    uint64 Sequence = 0;
    int32 Credits = 0, Bounties = 0, Strikes = 0;
    for (const auto Owner : {Player, Agent}) {
        const auto Equip = [&](int32 Slot) { return Kit->Give(Owner, Slots[Slot].Id, {}, Work); };
        if (!TestTrue(TEXT("Equip the general rules and the three listeners"),
                Equip(0).IsValid() && Equip(1).IsValid())) return false;
        const auto Check = [&](FGameplayTag Type, bool bFelled, bool bKill, bool bWork) {
            FGameplayEventData Payload;
            Payload.EventTag = Type;
            if (bFelled) Payload.InstigatorTags.AddTag(HARVEST_FELLED);
            const int32 Before = Rune->KillCount;
            ASC->HandleGameplayEvent(Type, &Payload);
            if (!TestEqual(TEXT("Native rune credit"), Rune->KillCount - Before, int32(bKill))) return false;

            FMassAbilityContext Context;
            Context.Action = Payload.InstigatorTags;
            Context.Action.AddTag(Type);
            if (!TestTrue(TEXT("Both characters resolve the same event rules"), Kit->Decide(Owner, Target, Context, {}, Choice))) return false;
            Choice.Apply(Context.Action);
            if (!TestEqual(TEXT("Work bonus follows its own conditions"), Context.Action.HasTagExact(RuneTest_Work), bWork)) return false;

            const FReactionEvent Fact{Owner, Target, Type, ++Sequence, {}};
            int32 Count = 0;
            FGameplayTagContainer Received;
            const auto Dispatch = [&] {
                return Kit->Reactions.Dispatch(Batch, Fact, Context, {}, {}, [](auto, auto) { return 0.f; },
                    [&](const FReactionResponse &Response) {
                        ++Count;
                        Received.AddTag(Response.Tag);
                        Credits += Response.Tag == RuneTest_KillCredit;
                        Bounties += Response.Tag == GAS_EVENT_KILL;
                        Strikes += Response.Tag == GAS_EVENT_HARVEST_STRUCK;
                        return Response.Grant.Owner == Owner && Response.Target == Owner;
                    });
            };
            const bool bHarvest = Type == GAS_EVENT_HARVEST_STRUCK;
            const bool bEnemy = Type == GAS_EVENT_KILL;
            const int32 Expected = int32(bKill) + int32(bEnemy) + int32(bHarvest);
            return TestTrue(TEXT("Only subscribers to this event or its final result respond"),
                    Dispatch() == (Expected ? EDelivery::Applied : EDelivery::Ineligible) && Count == Expected
                    && Received.HasTagExact(RuneTest_KillCredit) == bKill && Received.HasTagExact(GAS_EVENT_KILL) == bEnemy
                    && Received.HasTagExact(GAS_EVENT_HARVEST_STRUCK) == bHarvest)
                && TestTrue(TEXT("Replaying this event pays nothing"), Dispatch() == EDelivery::Replay && Count == Expected);
        };

        if (!Check(GAS_EVENT_HARVEST_STRUCK, true, false, false) || !Check(GAS_EVENT_KILL, false, true, false)) return false;
        const auto CurrentWork = [&] { return ASC->GetNumericAttribute(UMythicAttributeSet_Utility::GetHarvestWorkMultiplierAttribute()); };
        const float BaseWork = CurrentWork();
        auto *Reference = EquipTestRune(ASC, Definition->Ability, Definition);
        if (!TestTrue(TEXT("Equipping the real rune enables the native rule and work bonus"),
                Reference && ASC->HasMatchingGameplayTag(RUNE_RULE_FELLEDISKILL) && CurrentWork() > BaseWork)) return false;
        const float EquippedWork = CurrentWork();
        const auto First = Equip(2);
        if (!TestTrue(TEXT("Equip one source"), First.IsValid())
            || !Check(GAS_EVENT_HARVEST_STRUCK, false, false, true)
            || !Check(GAS_EVENT_HARVEST_STRUCK, true, true, true)
            || !Check(GAS_EVENT_ITEM_ACQUIRED, true, false, false)) return false;

        const auto Second = Equip(3);
        if (!TestTrue(TEXT("Grant the same rule from another slot"), Second.IsValid())
            || !Check(GAS_EVENT_HARVEST_STRUCK, true, true, true)
            || !TestTrue(TEXT("Remove one copy in each order"), Kit->Revoke(Owner == Player ? First : Second, Owner, {}, Work))
            || !Check(GAS_EVENT_KILL, false, true, false)) return false;
        ASC->AddLooseGameplayTag(GAS_STATE_HEALTH_LOW);
        const auto Low = Equip(4);
        if (!TestTrue(TEXT("Low health does not unequip the rule"), Low.IsValid() && ASC->HasMatchingGameplayTag(RUNE_RULE_FELLEDISKILL))
            || !Check(GAS_EVENT_HARVEST_STRUCK, true, true, false)) return false;
        const float LowWork = CurrentWork();
        ASC->RemoveLooseGameplayTag(GAS_STATE_HEALTH_LOW);
        if (!TestTrue(TEXT("Health recovers"), Kit->Revoke(Low, Owner, {}, Work))
            || !Check(GAS_EVENT_HARVEST_STRUCK, true, true, true)) return false;
        if (!TestEqual(TEXT("Low health suspends the native work bonus"), LowWork, BaseWork)
            || !TestEqual(TEXT("The original bonus returns after recovery"), CurrentWork(), EquippedWork)) return false;
        AddInfo(FString::Printf(TEXT("RuneOutcomes native base=%g low=%g recovered=%g"), BaseWork, LowWork, CurrentWork()));

        Reference->Detach();
        if (!TestTrue(TEXT("Removing the last source clears the rule and the work bonus"),
                Kit->Revoke(Owner == Player ? Second : First, Owner, {}, Work)
                && !ASC->HasMatchingGameplayTag(RUNE_RULE_FELLEDISKILL) && FMath::IsNearlyEqual(CurrentWork(), BaseWork))
            || !Check(GAS_EVENT_HARVEST_STRUCK, true, false, false)
            || !Check(GAS_EVENT_KILL, false, true, false)) return false;
    }
    AddInfo(FString::Printf(TEXT("RuneOutcomes events=%llu credits=%d bounties=%d strikes=%d occupied=%d"),
        Sequence, Credits, Bounties, Strikes, Held));
    return TestTrue(TEXT("No combat component was borrowed and native rune counts agree"),
        Credits == Rune->KillCount && Group.Living->NumActiveHusks() == Held && Group.Matches(0) && Group.Matches(1));
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneReadRolledTest,
    "Mythic.GAS.Rune.ReadRolledMidpoint",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneReadRolledTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the pawn spawned"), Pawn)) {
        return false;
    }
    UMythicAbilitySystemComponent *ASC = Pawn->AbilitySystem;

    // Any registered tag serves as a parameter key; the rune's own tags are minted with the content.
    const FGameplayTag Known = GAS_STATE_HEALTH_CRITICAL;
    const FGameplayTag Unknown = GAS_STATE_HEALTH_LOW;
    UMythicRuneDefinition *Definition = NewObject<UMythicRuneDefinition>(ASC);
    FRollDefinition Roll;
    Roll.Min = 2.0f;
    Roll.Max = 4.0f;
    Definition->Parameters.Add(Known, Roll);

    UMythicGA_Rune *Rune = EquipTestRune(ASC, UMythicRuneTestAbility::StaticClass(), Definition);
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }
    if (!TestTrue(TEXT("the rune uses the supplied definition"), Rune->GetRuneDefinition() == Definition)) {
        return false;
    }
    TestEqual(TEXT("with no roll set the parameter reads as its midpoint"), Rune->ReadRolled(Known, 99.0f), 3.0f);
    TestEqual(TEXT("a parameter the definition lacks reads as the fallback"), Rune->ReadRolled(Unknown, 99.0f), 99.0f);
    TestEqual(TEXT("an empty tag reads as the fallback"), Rune->ReadRolled(FGameplayTag(), 7.0f), 7.0f);
    TestEqual(TEXT("a standalone rune has no socket"), Rune->GetRuneSlotIndex(), static_cast<int32>(INDEX_NONE));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneDeferToNextTickTest,
    "Mythic.GAS.Rune.DeferToNextTick",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneDeferToNextTickTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the pawn spawned"), Pawn)) {
        return false;
    }
    UMythicGA_Rune *Rune = EquipTestRune(Pawn->AbilitySystem, UMythicRuneTestAbility::StaticClass());
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }

    UMythicRuneTestDeferredTarget *Target = NewObject<UMythicRuneTestDeferredTarget>(Pawn);
    FMythicRuneDeferredDelegate Callback;
    Callback.BindDynamic(Target, &UMythicRuneTestDeferredTarget::Fire);

    Rune->DeferToNextTick(Callback);
    TestEqual(TEXT("the deferred work does not run inside the frame that asked for it"), Target->Fires, 0);

    AdvanceRuneAbilityTestWorld(Fixture.World, 0.2f);
    TestEqual(TEXT("it runs on the next tick"), Target->Fires, 1);

    AdvanceRuneAbilityTestWorld(Fixture.World, 0.2f);
    TestEqual(TEXT("and only once"), Target->Fires, 1);

    // Work deferred by a rune that then leaves its socket is dropped with it.
    Rune->DeferToNextTick(Callback);
    Rune->Detach();
    AdvanceRuneAbilityTestWorld(Fixture.World, 0.2f);
    TestEqual(TEXT("unequipping drops the pending work"), Target->Fires, 1);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneDashSeamsTest,
    "Mythic.GAS.Rune.DashSeams",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneDashSeamsTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the pawn spawned"), Pawn)) {
        return false;
    }
    UMythicAbilitySystemComponent *ASC = Pawn->AbilitySystem;
    UMythicRuneTestSeamAbility *Rune = UMythicRuneTestSeamAbility::Equip(ASC);
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }

    UMythicRuneTestDashSkill *Dash = NewObject<UMythicRuneTestDashSkill>(Pawn);
    UMythicRuneTestStandSkill *Stand = NewObject<UMythicRuneTestStandSkill>(Pawn);
    const FVector Start = Pawn->GetActorLocation();

    // The ASC raises these for every ability; the rune keeps only the ones that move the caster.
    ASC->AbilityActivatedCallbacks.Broadcast(Stand);
    TestEqual(TEXT("a skill that stays put is not a dash"), Rune->DashStartedCount, 0);

    ASC->AbilityActivatedCallbacks.Broadcast(Dash);
    TestEqual(TEXT("a moving skill starting is a dash start"), Rune->DashStartedCount, 1);
    TestTrue(TEXT("with the skill that started"), Rune->LastDashSkill.Get() == Dash);
    TestTrue(TEXT("and where the avatar stood"), Rune->LastDashStart.Equals(Start, 0.01f));

    Pawn->SetActorLocation(Start + FVector(300.0f, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
    ASC->OnAbilityEnded.Broadcast(FAbilityEndedData(Stand, FGameplayAbilitySpecHandle(), false, false));
    TestEqual(TEXT("a still skill ending is not a dash end"), Rune->DashEndedCount, 0);

    ASC->OnAbilityEnded.Broadcast(FAbilityEndedData(Dash, FGameplayAbilitySpecHandle(), false, false));
    TestEqual(TEXT("the moving skill ending is a dash end"), Rune->DashEndedCount, 1);
    TestTrue(TEXT("with where the avatar ended"), Rune->LastDashEnd.Equals(Pawn->GetActorLocation(), 0.01f));

    // What the dash costs the owner: the authored ten, then half of it under half reduction.
    TestEqual(TEXT("the dash costs its authored stamina"), Rune->GetSkillStaminaCost(Dash), 10.0f);
    TestEqual(TEXT("a skill with no stamina cost costs nothing"), Rune->GetSkillStaminaCost(Stand), 0.0f);
    TestEqual(TEXT("no skill costs nothing"), Rune->GetSkillStaminaCost(nullptr), 0.0f);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Utility::GetStaminaCostReductionAttribute(), 0.5f);
    TestEqual(TEXT("the owner's stamina-cost reduction is what the cost reads after"), Rune->GetSkillStaminaCost(Dash), 5.0f);

    Rune->Detach();
    ASC->AbilityActivatedCallbacks.Broadcast(Dash);
    ASC->OnAbilityEnded.Broadcast(FAbilityEndedData(Dash, FGameplayAbilitySpecHandle(), false, false));
    TestEqual(TEXT("an unequipped rune hears no dash start"), Rune->DashStartedCount, 1);
    TestEqual(TEXT("nor a dash end"), Rune->DashEndedCount, 1);

    AddInfo(FString::Printf(TEXT("activations raised: 3, dash starts heard: %d; ends raised: 3, dash ends heard: %d"),
                            Rune->DashStartedCount, Rune->DashEndedCount));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneAvatarSeamsTest,
    "Mythic.GAS.Rune.AvatarSeams",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneAvatarSeamsTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    AMythicDamageTestPlayer *Pawn = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the pawn spawned"), Pawn)) {
        return false;
    }
    UMythicAbilitySystemComponent *ASC = Pawn->AbilitySystem;
    UMythicLifeComponent *Life = Pawn->GetCachedLife();
    UMythicRuneTestSeamAbility *Rune = UMythicRuneTestSeamAbility::Equip(ASC);
    if (!TestNotNull(TEXT("the rune is worn"), Rune)) {
        return false;
    }

    TestTrue(TEXT("the rune listens to the movement mode"), Pawn->OnMythicMovementModeChange.IsBound());
    TestTrue(TEXT("the rune listens to the resolved landing"), Pawn->OnFallDamageResolved.IsBound());
    TestTrue(TEXT("the rune listens for short stops"), Life->OnMovementGrace.IsBound());
    TestTrue(TEXT("the rune listens to the fall depth"), Life->OnFallDepthSampled.IsBound());

    UCharacterMovementComponent *Move = Pawn->GetCharacterMovement();
    Move->SetMovementMode(MOVE_Falling);
    TestEqual(TEXT("entering Falling is a fall beginning"), Rune->FallBeganCount, 1);
    Move->SetMovementMode(MOVE_Falling);
    TestEqual(TEXT("staying in Falling is not another"), Rune->FallBeganCount, 1);
    Move->SetMovementMode(MOVE_Walking);
    TestEqual(TEXT("leaving Falling is not one either"), Rune->FallBeganCount, 1);
    Move->SetMovementMode(MOVE_Falling);
    TestEqual(TEXT("a second fall is a second beginning"), Rune->FallBeganCount, 2);
    Move->SetMovementMode(MOVE_Walking);

    Life->OnMovementGrace.Broadcast(EMythicMovementGrace::Began);
    TestEqual(TEXT("the life component's still edge reaches the rune"), Rune->StillBeganCount, 1);
    Life->OnFallDepthSampled.Broadcast(3.5f);
    Life->OnFallDepthSampled.Broadcast(7.25f);
    if (TestEqual(TEXT("each fall-depth sample reaches the rune"), Rune->FallDepths.Num(), 2)) {
        TestEqual(TEXT("with the metres sampled"), Rune->FallDepths[1], 7.25f);
    }

    // A rune with no player behind it reads a purse of nothing and mints nothing, without falling over.
    TestEqual(TEXT("no controller means no gold"), Rune->GetCarriedGold(), 0);
    TestEqual(TEXT("and nothing minted"), Rune->GrantGold(5), 0);
    TestFalse(TEXT("and nothing charged"), Rune->TryChargeCurrency(5));
    Rune->RaiseRuneNotice(EMythicNoticeKind::Warning, FText::FromString(TEXT("no one hears this")));
    Rune->ShowRuneCallout(FText::FromString(TEXT("nor this")), FLinearColor::White);
    Rune->PlayRuneCue(FGameplayTag(), false);

    // The ledger on the owner takes the rune's counters.
    Rune->RecordRuneStat(STAT_RUNE_DEATHS_CHEATED, 2);
    TestEqual(TEXT("RecordRuneStat writes the owner's ledger"), Pawn->Ledger->GetCounter(STAT_RUNE_DEATHS_CHEATED), static_cast<int64>(2));
    Rune->RecordRuneStat(STAT_RUNE_DEATHS_CHEATED, 0);
    Rune->RecordRuneStat(FGameplayTag(), 5);
    TestEqual(TEXT("a zero delta or empty tag writes nothing"), Pawn->Ledger->GetCounter(STAT_RUNE_DEATHS_CHEATED), static_cast<int64>(2));

    Rune->Detach();
    TestFalse(TEXT("unequipping stops listening to the movement mode"), Pawn->OnMythicMovementModeChange.IsBound());
    TestFalse(TEXT("and to the resolved landing"), Pawn->OnFallDamageResolved.IsBound());
    TestFalse(TEXT("and for short stops"), Life->OnMovementGrace.IsBound());
    TestFalse(TEXT("and to the fall depth"), Life->OnFallDepthSampled.IsBound());
    Move->SetMovementMode(MOVE_Falling);
    TestEqual(TEXT("an unequipped rune hears no fall"), Rune->FallBeganCount, 2);
    Move->SetMovementMode(MOVE_Walking);

    Life->SampleMovement(Pawn->GetActorLocation(), FVector::ZeroVector, false);
    Rune = UMythicRuneTestSeamAbility::Equip(ASC);
    if (!TestNotNull(TEXT("the rune goes back on"), Rune)) return false;
    TestEqual(TEXT("a rune socketed while standing still hears that stop"), Rune->StillBeganCount, 1);
    Life->SampleMovement(Pawn->GetActorLocation(), FVector::ZeroVector, false);
    TestEqual(TEXT("and hears it once"), Rune->StillBeganCount, 1);
    Rune->Detach();

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRuneCueThrottleRuleTest,
    "Mythic.GAS.Rune.CueThrottleRule",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRuneCueThrottleRuleTest::RunTest(const FString &Parameters) {
    const float Throttle = GetDefault<UMythicCombatSettings>()->RuneCueThrottleSeconds;
    if (!TestTrue(TEXT("a cue throttle is authored"), Throttle > 0.0f)) {
        return false;
    }
    TestTrue(TEXT("a repeat inside the throttle is dropped"), UMythicGA_Rune::ShouldThrottleRuneCue(Throttle * 0.5, Throttle));
    TestTrue(TEXT("a repeat in the same instant is dropped"), UMythicGA_Rune::ShouldThrottleRuneCue(0.0, Throttle));
    TestFalse(TEXT("a repeat on the throttle plays"), UMythicGA_Rune::ShouldThrottleRuneCue(Throttle, Throttle));
    TestFalse(TEXT("a repeat past the throttle plays"), UMythicGA_Rune::ShouldThrottleRuneCue(Throttle * 3.0, Throttle));
    TestFalse(TEXT("no throttle drops nothing"), UMythicGA_Rune::ShouldThrottleRuneCue(0.0, 0.0f));
    AddInfo(FString::Printf(TEXT("authored throttle %.2fs"), Throttle));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRunePreLootRollTest,
    "Mythic.GAS.Rune.PreLootRoll",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunePreLootRollTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    UMythicLootManagerSubsystem *LootManager = Fixture.GameInstance->GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>();
    if (!TestNotNull(TEXT("the loot manager exists on the authority game instance"), LootManager)) {
        return false;
    }

    AMythicDamageTestPlayer *Wearer = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the rune-wearing pawn spawned"), Wearer)) {
        return false;
    }
    AMythicPlayerController *Owner = SpawnRuneAbilityTestController(Fixture.World, Wearer);
    AMythicPlayerController *PartyMember = SpawnRuneAbilityTestController(Fixture.World, nullptr);
    if (!TestNotNull(TEXT("the wearer's controller spawned"), Owner)
        || !TestNotNull(TEXT("a second crediting controller spawned"), PartyMember)) {
        return false;
    }

    UMythicRuneTestLootAbility *Rune = Cast<UMythicRuneTestLootAbility>(
        EquipTestRune(Wearer->AbilitySystem, UMythicRuneTestLootAbility::StaticClass()));
    if (!TestNotNull(TEXT("the loot rune is worn"), Rune)) {
        return false;
    }
    if (!TestTrue(TEXT("activating the rune bound the pre-loot-roll seam"), LootManager->OnPreLootRoll.IsBound())) {
        return false;
    }

    // A tier-one credit with no find carries nothing of its own, so every number below is the rune's alone.
    const FLootTierBonus Own = ULootReward::PrepareLootRoll(LootManager, Owner, 1, 0.0f);

    TestEqual(TEXT("the rune heard its owner's credit once"), Rune->PreLootRollCount, 1);
    TestTrue(TEXT("and was told the credit is its own"), Rune->bLastForOwner);
    TestEqual(TEXT("the rune's two extra drops reached the bonus"), Own.ExtraDropCount, 2);
    TestEqual(TEXT("and its rarity floor"), Own.GuaranteedMinRarity, 3);
    TestEqual(TEXT("and its drop scale"), Own.DropCountScale, 0.0f);
    TestEqual(TEXT("so the roll the tables then read pays nothing, extras included"),
              FMythicLootScaling::ResolveDropCount(3, Own, 1.0f), 0);

    // The same credit without the scale shows the extras really are in the bonus rather than lost to the zero.
    FLootTierBonus Unscaled = Own;
    Unscaled.DropCountScale = 1.0f;
    TestEqual(TEXT("the extras alone would have paid two more"), FMythicLootScaling::ResolveDropCount(1, Unscaled, 1.0f), 3);

    // Every rune hears every credit; only the ownership question separates the wearer's kill from a party member's.
    const FLootTierBonus Party = ULootReward::PrepareLootRoll(LootManager, PartyMember, 1, 0.0f);

    TestEqual(TEXT("the rune heard the party member's credit too"), Rune->PreLootRollCount, 2);
    TestTrue(TEXT("and was handed that controller"), Rune->LastCreditedTo.Get() == PartyMember);
    TestFalse(TEXT("but was told the credit is not its own"), Rune->bLastForOwner);
    TestEqual(TEXT("a rune that edits regardless still edits that bonus"), Party.ExtraDropCount, 2);

    AddInfo(FString::Printf(TEXT("credits rolled: 2, heard by the rune: %d, owned by the wearer: 1"), Rune->PreLootRollCount));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicRunePreLootRollUnbindTest,
    "Mythic.GAS.Rune.PreLootRollUnbind",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunePreLootRollUnbindTest::RunTest(const FString &Parameters) {
    FMythicRuneAbilityTestFixture Fixture;
    const bool bReady = BuildRuneAbilityTestWorld(*this, Fixture);
    ON_SCOPE_EXIT {
        if (Fixture.GameInstance) {
            Fixture.GameInstance->Shutdown();
        }
    };
    if (!bReady) {
        return false;
    }

    UMythicLootManagerSubsystem *LootManager = Fixture.GameInstance->GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>();
    AMythicDamageTestPlayer *Wearer = AMythicDamageTestPlayer::Spawn(Fixture.World, 100.0f);
    if (!TestNotNull(TEXT("the loot manager exists"), LootManager) || !TestNotNull(TEXT("the pawn spawned"), Wearer)) {
        return false;
    }
    AMythicPlayerController *Owner = SpawnRuneAbilityTestController(Fixture.World, Wearer);
    if (!TestNotNull(TEXT("the wearer's controller spawned"), Owner)) {
        return false;
    }

    UMythicRuneTestLootAbility *Rune = Cast<UMythicRuneTestLootAbility>(
        EquipTestRune(Wearer->AbilitySystem, UMythicRuneTestLootAbility::StaticClass()));
    if (!TestNotNull(TEXT("the loot rune is worn"), Rune)) {
        return false;
    }

    // Outside the event there is no bonus to edit. Each verb must say so and change nothing that a later roll reads.
    Rune->AddRuneLootDrops(5);
    Rune->SetRuneLootMinRarity(9);
    Rune->SetRuneLootDropScale(4.0f);
    TestFalse(TEXT("IsRuneLootForOwner outside the event owns nothing"), Rune->IsRuneLootForOwner());

    const FLootTierBonus Own = ULootReward::PrepareLootRoll(LootManager, Owner, 1, 0.0f);
    TestEqual(TEXT("the roll carries only the two drops the event asked for"), Own.ExtraDropCount, 2);
    TestEqual(TEXT("only the floor the event asked for"), Own.GuaranteedMinRarity, 3);
    TestEqual(TEXT("and only the scale the event asked for"), Own.DropCountScale, 0.0f);
    TestEqual(TEXT("the rune heard exactly one credit"), Rune->PreLootRollCount, 1);

    // Unsocketing must leave nothing behind on a subsystem that outlives the ability by a whole session.
    Rune->Detach();
    TestFalse(TEXT("unequipping unbinds the pre-loot-roll seam"), LootManager->OnPreLootRoll.IsBound());

    const FLootTierBonus AfterUnequip = ULootReward::PrepareLootRoll(LootManager, Owner, 1, 0.0f);
    TestEqual(TEXT("an unequipped rune adds no drops"), AfterUnequip.ExtraDropCount, 0);
    TestEqual(TEXT("floors no rarity"), AfterUnequip.GuaranteedMinRarity, 0);
    TestEqual(TEXT("and leaves the drop scale alone"), AfterUnequip.DropCountScale, 1.0f);
    TestEqual(TEXT("and hears nothing"), Rune->PreLootRollCount, 1);

    AddInfo(TEXT("verbs called outside the event: 4, credits they changed: 0; rolls after unequip: 1, heard: 0"));
    return true;
}
