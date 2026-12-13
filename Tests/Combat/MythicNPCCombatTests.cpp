#include "Misc/AutomationTest.h"

#include "AbilitySystemComponent.h"
#include "AI/MythicTags_AI.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GameplayEffect.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#endif

namespace {
const TCHAR *TierPawns[] = {
    TEXT("/Game/Mythic/AI/NPCs/Tiers/Pawn_Humanoid_Superior.Pawn_Humanoid_Superior_C"),
    TEXT("/Game/Mythic/AI/NPCs/Tiers/Pawn_Humanoid_Elite.Pawn_Humanoid_Elite_C"),
    TEXT("/Game/Mythic/AI/NPCs/Tiers/Pawn_Humanoid_Champion.Pawn_Humanoid_Champion_C"),
    TEXT("/Game/Mythic/AI/NPCs/Tiers/Pawn_Humanoid_Boss.Pawn_Humanoid_Boss_C"),
};

// Named rather than indexed into TierPawns: an index silently points at a different pawn the moment
// someone adds one, and the test would still pass while asserting nothing about a boss.
const TCHAR *BossPawn = TEXT("/Game/Mythic/AI/NPCs/Tiers/Pawn_Humanoid_Boss.Pawn_Humanoid_Boss_C");

const AMythicNPCCharacter *LoadPawn(const TCHAR *Path) {
    const UClass *Loaded = LoadClass<AActor>(nullptr, Path);
    return Loaded ? Cast<AMythicNPCCharacter>(Loaded->GetDefaultObject()) : nullptr;
}

class FScopedNPCCombatWorld final {
public:
    FScopedNPCCombatWorld() {
        Values = UWorld::InitializationValues()
                     .CreatePhysicsScene(false)
                     .ShouldSimulatePhysics(false)
                     .EnableTraceCollision(false)
                     .CreateNavigation(false)
                     .CreateAISystem(false);
        World = UWorld::CreateWorld(
            EWorldType::Game, false,
            MakeUniqueObjectName(nullptr, UWorld::StaticClass(),
                                 TEXT("NPCCombatInitializationTest")),
            nullptr, true, ERHIFeatureLevel::Num, &Values, true);
        if (World) {
            World->InitWorld(Values);
        }
    }

    ~FScopedNPCCombatWorld() {
        if (World) {
            World->DestroyWorld(false);
        }
    }

    UWorld *Get() const { return World; }

private:
    UWorld::InitializationValues Values;
    UWorld *World = nullptr;
};

/** Highest Override magnitude an effect applies to one attribute, or -1 when it never touches it. */
float FindOverride(const UGameplayEffect *Effect, const FGameplayAttribute &Attribute) {
    if (!Effect) {
        return -1.0f;
    }
    for (const FGameplayModifierInfo &Mod : Effect->Modifiers) {
        if (Mod.Attribute == Attribute) {
            float Magnitude = 0.0f;
            Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.0f, Magnitude);
            return Magnitude;
        }
    }
    return -1.0f;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNPCsCanFightTest,
    "Mythic.Combat.NPCsCanFight",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNPCsCanFightTest::RunTest(const FString &Parameters) {
    // THE REGRESSION THIS EXISTS FOR: no NPC in the project could deal damage. Every tier pawn had a null
    // AttackAbility, and the only default effect any of them carried set MaxHealth and Health and nothing
    // else - so DamagePerHit, Power and Armor all sat at the C++ default of 0. Any tier multiplier still
    // leaves a zero baseline at zero. Every defensive stat in the game was therefore
    // unmeasurable in play, and it looked like broken AI rather than empty data.
    for (const TCHAR *Path : TierPawns) {
        const AMythicNPCCharacter *Pawn = LoadPawn(Path);
        const FString Name = FPaths::GetBaseFilename(FString(Path));
        if (!TestNotNull(*FString::Printf(TEXT("%s loads"), *Name), Pawn)) {
            continue;
        }

        TestNotNull(*FString::Printf(TEXT("%s carries an attack ability"), *Name),
                    Pawn->GetAttackAbility().Get());
        TestTrue(*FString::Printf(TEXT("%s carries a stat baseline"), *Name),
                 Pawn->GetDefaultGameplayEffects().Num() > 0);
        TestTrue(*FString::Printf(TEXT("%s declares a tier"), *Name),
                 Pawn->GetEnemyTier().IsValid());

        // A baseline that never sets DamagePerHit leaves it at zero, which is the whole bug: the pawn
        // has an ability, swings it, and applies nothing.
        bool bGrantsDamage = false;
        bool bGrantsArmor = false;
        for (const TSubclassOf<UGameplayEffect> &EffectClass : Pawn->GetDefaultGameplayEffects()) {
            const UGameplayEffect *Effect = EffectClass ? EffectClass->GetDefaultObject<UGameplayEffect>() : nullptr;
            if (FindOverride(Effect, UMythicAttributeSet_Offense::GetDamagePerHitAttribute()) > 0.0f) {
                bGrantsDamage = true;
            }
            if (FindOverride(Effect, UMythicAttributeSet_Defense::GetArmorAttribute()) > 0.0f) {
                bGrantsArmor = true;
            }
        }
        TestTrue(*FString::Printf(TEXT("%s is given non-zero DamagePerHit"), *Name), bGrantsDamage);
        // Armor on the attacker matters too: it is what makes the mitigation curve observable from a fight.
        TestTrue(*FString::Printf(TEXT("%s is given non-zero Armor"), *Name), bGrantsArmor);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNPCTierDamageTest,
    "Mythic.Combat.NPCTierDamage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNPCTierDamageTest::RunTest(const FString &Parameters) {
    // A shared baseline plus a per-tier multiplier is the only reason a Boss hits harder than a Superior.
    // Assert the product, not the multiplier alone: a baseline of zero multiplies to zero at every tier,
    // which is exactly how this shipped.
    const AMythicNPCCharacter *Boss = LoadPawn(BossPawn);
    if (!TestNotNull(TEXT("the boss pawn loads"), Boss)) {
        return false;
    }

    float Baseline = 0.0f;
    for (const TSubclassOf<UGameplayEffect> &EffectClass : Boss->GetDefaultGameplayEffects()) {
        const UGameplayEffect *Effect = EffectClass ? EffectClass->GetDefaultObject<UGameplayEffect>() : nullptr;
        Baseline = FMath::Max(Baseline, FindOverride(Effect, UMythicAttributeSet_Offense::GetDamagePerHitAttribute()));
    }
    TestTrue(TEXT("the boss has a non-zero damage baseline to scale"), Baseline > 0.0f);

    const float SuperiorHit = Baseline * FMythicEnemyScaling::GetTierScaling(AI_TIER_SUPERIOR).DamageMult;
    const float BossHit = Baseline * FMythicEnemyScaling::GetTierScaling(AI_TIER_BOSS).DamageMult;

    TestTrue(TEXT("a superior actually hits for something"), SuperiorHit > 0.0f);
    TestTrue(TEXT("a boss hits harder than a superior"), BossHit > SuperiorHit);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNPCCommittedVitalityTest,
    "Mythic.Combat.NPCCommittedVitality",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNPCCommittedVitalityTest::RunTest(const FString &Parameters) {
    static const TCHAR *DummyPawnPath =
        TEXT("/Game/Mythic/AI/NPCs/Dummy/Pawn_Dummy.Pawn_Dummy_C");

    FScopedNPCCombatWorld Fixture;
    UWorld *World = Fixture.Get();
    UClass *PawnClass = LoadClass<AMythicNPCCharacter>(nullptr, DummyPawnPath);
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicNPCCharacter *NPC = World && PawnClass
        ? World->SpawnActor<AMythicNPCCharacter>(
              PawnClass, FTransform::Identity, SpawnParameters)
        : nullptr;
    UAbilitySystemComponent *ASC = NPC ? NPC->GetAbilitySystemComponent() : nullptr;
    // InitWorld intentionally omits the full map-start lifecycle to keep this fixture small. Production worlds call
    // InitializeComponent before BeginPlay; reproduce that one lifecycle step so GAS discovers the pawn's four
    // default-subobject AttributeSets instead of testing an impossible half-constructed actor.
    if (ASC && !ASC->HasBeenInitialized()) {
        ASC->InitializeComponent();
    }
    if (NPC && !NPC->HasActorBegunPlay()) {
        NPC->DispatchBeginPlay();
    }
    UMythicEntityPresentationComponent *Presentation = NPC
        ? NPC->GetEntityPresentationComponent_Implementation() : nullptr;
    if (!World || !PawnClass || !NPC || !ASC || !Presentation) {
        AddError(TEXT("the authored Pawn_Dummy vitality fixture could not initialize"));
        return false;
    }

    FMythicPublicIdentitySnapshot Identity;
    Identity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindHumanoid;
    const FMythicEntityId EntityId =
        FMythicEntityId::FromAuthorityGuid(
            EMythicEntityDomain::Runtime,
            FGuid(0x65065001u, 0x65065002u, 0x65065003u, 0x65065004u));
    TestTrue(TEXT("the authority prepares an exact logical embodiment"),
             Presentation->AuthorityPrepareEmbodiment(EntityId, Identity));
    TestTrue(TEXT("the complete combat transaction activates the NPC"),
             NPC->ActivatePreparedEmbodiment());

    const float MaximumHealth = ASC->GetNumericAttribute(
        UMythicAttributeSet_Life::GetMaxHealthAttribute());
    const float Health = ASC->GetNumericAttribute(
        UMythicAttributeSet_Life::GetHealthAttribute());
    const float Armor = ASC->GetNumericAttribute(
        UMythicAttributeSet_Defense::GetArmorAttribute());

    TestTrue(TEXT("the authored 500 baseline and 10 Strength resolve to 650 MaxHealth"),
             FMath::IsNearlyEqual(MaximumHealth, 650.0f, 0.01f));
    TestTrue(TEXT("a new embodiment starts at its resolved maximum"),
             FMath::IsNearlyEqual(Health, MaximumHealth, 0.01f));
    TestTrue(TEXT("the same derivation layer resolves 10 Armor to 11.5"),
             FMath::IsNearlyEqual(Armor, 11.5f, 0.01f));
    TestFalse(TEXT("a committed NPC is visible instead of being parked by a numeric sentinel"),
              NPC->IsHidden());
    TestTrue(TEXT("a committed NPC restores collision"),
             NPC->GetActorEnableCollision());

    TInlineComponentArray<UMythicLifeComponent *> LifeComponents;
    NPC->GetComponents(LifeComponents);
    TestEqual(TEXT("an NPC has exactly one authoritative life component"),
               LifeComponents.Num(), 1);
    TestTrue(TEXT("the spawned NPC owns the authoritative death transaction"),
             NPC->HasAuthority());
    TestTrue(TEXT("the canonical life component is bound to NPC teardown"),
             LifeComponents.Num() == 1
                 && LifeComponents[0]->OnDeathNative.IsBound());

    UGameplayEffect *LethalDamage = NewObject<UGameplayEffect>(
        GetTransientPackage(), TEXT("Test_NPCLethalDamage"));
    LethalDamage->DurationPolicy = EGameplayEffectDurationType::Instant;
    FGameplayModifierInfo DamageModifier;
    DamageModifier.Attribute =
        UMythicAttributeSet_Life::GetDamageAttribute();
    DamageModifier.ModifierOp = EGameplayModOp::Additive;
    DamageModifier.ModifierMagnitude =
        FGameplayEffectModifierMagnitude(FScalableFloat(MaximumHealth));
    LethalDamage->Modifiers.Add(DamageModifier);

    ASC->ApplyGameplayEffectToSelf(
        LethalDamage, 1.0f, ASC->MakeEffectContext());
    TestTrue(TEXT("lethal damage publishes the dead state"),
             ASC->HasMatchingGameplayTag(GAS_STATE_DEAD));
    TestTrue(TEXT("lethal damage consumes all health"),
             FMath::IsNearlyZero(ASC->GetNumericAttribute(
                 UMythicAttributeSet_Life::GetHealthAttribute())));
    TestFalse(TEXT("death immediately retires the living nameplate identity"),
               Presentation->GetPresentationInstance().IsValid());
    return true;
}
#if WITH_DEV_AUTOMATION_TESTS
namespace {
struct FMythicPoolTestWorld {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    FMassEntityManager *Manager = nullptr;
    const AMythicNPCCharacter *Tier = nullptr;
    TArray<FMassEntityHandle> Entities;

    bool Open(FAutomationTestBase &Test) {
        Tier = LoadPawn(BossPawn);
        if (!Test.TestTrue(TEXT("the shipped tier has a permanent attack"), Tier && Tier->GetAttackAbility())) return false;
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!World || !World->SetGameMode(FURL())) return false;
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        const auto *Settings = Living ? Living->GetSettings() : nullptr;
        if (!Test.TestTrue(TEXT("the authored class pool can retain both roles"), Mass && Living && Living->GetPersistentNPCRegistry()
                && Settings && Settings->bEnableEmbodimentPooling && Settings->EmbodimentPoolMaxPerClass > 1)) return false;
        Manager = &Mass->GetMutableEntityManager();
        return true;
    }

    ~FMythicPoolTestWorld() {
        for (const auto Entity : Entities) {
            if (auto *Body = Living->FindEmbodiedActor(Entity)) Living->ReleaseEmbodiedActor(Entity, Body);
            if (Manager->IsEntityValid(Entity)) Manager->DestroyEntity(Entity);
        }
        if (World) DestroyOwnedAbilityTestWorld(Game.Get());
    }

    FMassEntityHandle Create(FGameplayTag Tag, EMythicEntityIdentityProvenance Provenance = EMythicEntityIdentityProvenance::Runtime) {
        const UScriptStruct *Composition[] = {
            FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(), FMythicNPCTag::StaticStruct()
        };
        const auto Entity = Manager->CreateEntity(Manager->CreateArchetype(MakeArrayView(Composition)));
        Entities.Add(Entity);
        auto &Identity = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        Identity.RoleTag = Tag;
        Identity.NameSeed = GetTypeHash(Tag);
        Identity.EntityId = Living->GetPersistentNPCRegistry()->AllocateEntityIdentity(Identity.NameSeed, Provenance);
        return Entity;
    }

    AMythicNPCCharacter *Acquire(FMassEntityHandle Entity) {
        return Living->AcquireEmbodiedActor(Entity, Tier->GetClass(), FVector::ZeroVector, FRotator::ZeroRotator);
    }

    const FMythicCondition &Read(FMassEntityHandle Entity) const {
        return Manager->GetFragmentDataChecked<FMythicConditionFragment>(Entity).Values;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPoolAbilityKeyTest, "Mythic.Population.Pool.KeyedByAbilities",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPoolAbilityKeyTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Living = Fixture.Living;
    const auto *Tier = Fixture.Tier;
    const auto Fighter = Fixture.Create(TAG_NPC_ROLE_GUARD);
    const auto Civilian = Fixture.Create(TAG_NPC_ROLE_CIVILIAN, EMythicEntityIdentityProvenance::Encounter);
    const auto Other = Fixture.Create(TAG_NPC_ROLE_SOLDIER);

    auto *Body = Fixture.Acquire(Fighter);
    if (!TestTrue(TEXT("the armed body commits through GAS"), Body && Living->ActivateEmbodiedActor(Fighter, Body))) return false;
    auto *ASC = Body->GetAbilitySystemComponent();
    const auto *Attack = ASC->FindAbilitySpecFromClass(Tier->GetAttackAbility());
    if (!TestTrue(TEXT("the attack has a real body-owned instance"), Attack && Attack->SourceObject.Get() == Body
            && Attack->GetPrimaryInstance())) return false;
    const auto Handle = Attack->Handle;
    const TWeakObjectPtr<UGameplayAbility> Instance = Attack->GetPrimaryInstance();
    const auto Affixes = Body->ResolveIndividualAffixes();
    const auto Effects = ASC->GetActiveEffects(FGameplayEffectQuery());
    const auto Temporary = ASC->GiveAbility(FGameplayAbilitySpec(Attack->Ability.Get(), Attack->Level, INDEX_NONE, Fixture.Game.Get()));
    if (!TestTrue(TEXT("the same ability can also have a transient grant"), Temporary.IsValid() && Temporary != Handle)) return false;
    if (!TestTrue(TEXT("release preserves the body"), Living->ReleaseEmbodiedActor(Fighter, Body) && IsValid(Body))) return false;
    TestFalse(TEXT("the parked grant cannot attack"), Body->TryActivateAttack());
    TestFalse(TEXT("GAS cannot activate a retained grant while parked"), ASC->TryActivateAbility(Handle, false));
    TestTrue(TEXT("all occupant effects are removed"), !Effects.IsEmpty() && ASC->GetActiveEffects(FGameplayEffectQuery()).IsEmpty());
    TestTrue(TEXT("only the permanent spec survives"), ASC->GetActivatableAbilities().Num() == 1
        && ASC->FindAbilitySpecFromHandle(Handle) && !ASC->FindAbilitySpecFromHandle(Temporary));

    auto *Unarmed = Fixture.Acquire(Civilian);
    if (!TestTrue(TEXT("a generated civilian of this class cannot acquire an armed body"),
            Unarmed && Unarmed != Body && Unarmed->IsUnarmedCivilian() && !Unarmed->GetAttackAbility()
            && !Unarmed->GetAbilitySystemComponent()->FindAbilitySpecFromClass(Tier->GetAttackAbility()))) return false;
    if (!Living->ReleaseEmbodiedActor(Civilian, Unarmed)) return false;

    auto *Reused = Fixture.Acquire(Other);
    if (!TestTrue(TEXT("matching grants reuse the original body despite the more recent civilian"),
            Reused == Body && Living->ActivateEmbodiedActor(Other, Reused))) return false;
    const auto *Retained = ASC->FindAbilitySpecFromHandle(Handle);
    TestTrue(TEXT("the exact grant and object survive the next commit"), Instance.IsValid() && Retained
        && Retained->GetPrimaryInstance() == Instance.Get() && !Retained->IsActive() && !Retained->InputPressed);
    for (const auto Effect : Effects) {
        TestNull(TEXT("no prior effect handle returns"), ASC->GetActiveGameplayEffect(Effect));
    }

    auto *Replacement = Fixture.Acquire(Fighter);
    if (!TestTrue(TEXT("the same logical fighter can embody on a fresh body"),
            Replacement && Replacement != Body && Living->ActivateEmbodiedActor(Fighter, Replacement))) return false;
    TestTrue(TEXT("the same fighter on a fresh body reproduces its affix selection"),
        !Affixes.IsEmpty() && Replacement->ResolveIndividualAffixes() == Affixes);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicConditionHandoffTest, "Mythic.Population.Handoff.KeepsGauges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicConditionHandoffTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Living = Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!TestNotNull(TEXT("the authority owns a world clock"), Clock)) return false;
    Clock->SetPaused(true);

    const auto Fighter = Fixture.Create(TAG_NPC_ROLE_GUARD);
    const auto Rival = Fixture.Create(TAG_NPC_ROLE_BANDIT);
    auto *Target = Fixture.Acquire(Fighter);
    auto *Source = Fixture.Acquire(Rival);
    if (!TestTrue(TEXT("both combatants commit"), Living->ActivateEmbodiedActor(Fighter, Target)
            && Living->ActivateEmbodiedActor(Rival, Source))) return false;
    auto *ASC = Target->GetAbilitySystemComponent();
    auto *Attacker = Source->GetAbilitySystemComponent();
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC->GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC->GetSet<UMythicAttributeSet_Utility>();
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Target);
    if (!Life || !Defense || !Utility || !Vitals || !Vitals->TrySpendStamina(Utility->GetCurrentStamina() / 2.f)) return false;
    auto Context = Attacker->MakeEffectContext();
    UMythicGameplayEffectContextLibrary::SetPoison(Context, true);
    const auto Hit = Attacker->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Context);
    if (!Hit.IsValid()) return false;
    Attacker->ApplyGameplayEffectSpecToTarget(*Hit.Data, ASC);
    const float Health = Life->GetHealth();
    const float Stamina = Utility->GetCurrentStamina();
    const float Poison = Defense->GetPoisonBuildup();
    const float Strain = Living->ReadRecentEncounterStrain(*Target);
    if (!TestTrue(TEXT("a real hit creates a wound and strain for both participants"),
            Health > 0.f && Health < Life->GetMaxHealth() && Strain > 0.f && Living->ReadRecentEncounterStrain(*Source) > 0.f)) return false;
    if (!TestTrue(TEXT("the real cost opens room for recovery"), Stamina < Utility->GetMaxStamina()
            && Utility->GetStaminaRegenRate() > 0.f)) return false;
    const double Delay = (Utility->GetMaxStamina() - Stamina) / (2. * Utility->GetStaminaRegenRate());
    const float ExpectedStamina = Stamina + Utility->GetStaminaRegenRate() * static_cast<float>(Delay);
    const float ExpectedHealth = FMath::Min(Life->GetMaxHealth(), Health + Defense->GetHealthRegenRate() * static_cast<float>(Delay));
    const float ExpectedStrain = MythicEncounter::DecayStrain(Strain, Delay, MythicEncounter::GetTuning());
    const float ExpectedPoison = Defense->ComputeBuildupAfterDecay(Poison,
        GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond, static_cast<float>(Delay));
    if (!Living->ReleaseEmbodiedActor(Fighter, Target)) return false;
    TestTrue(TEXT("Mass alone retains the numbers"), !Living->FindEmbodiedActor(Fighter)
        && Fixture.Read(Fighter).Health.Value == Health && Fixture.Read(Fighter).Stamina.Value == Stamina
        && Fixture.Read(Fighter).Strain == Strain);
    auto *Pending = Fixture.Acquire(Fighter);
    if (!TestTrue(TEXT("identity mismatch does not consume a snapshot"), Pending
            && !Living->ActivateEmbodiedActor(Rival, Pending) && Living->ReleaseEmbodiedActor(Fighter, Pending)
            && Fixture.Read(Fighter).Health.Value == Health)) return false;

    Clock->Restore(Clock->GetWorldTime() + Delay, true);
    auto *Restored = Fixture.Acquire(Fighter);
    if (!Restored) return false;
    ASC = Restored->GetAbilitySystemComponent();
    int32 Commits = 0;
    const auto Handle = ASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [&Commits](UAbilitySystemComponent *, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
            if (Spec.Def && Spec.Def->IsA<UMythicGE_RestoreCondition>()) ++Commits;
        });
    int32 Hits = 0;
    const auto HitHandle = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&Hits](const FGameplayEventData *) { ++Hits; });
    ON_SCOPE_EXIT {
        ASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Handle);
        if (auto *Events = ASC->GenericGameplayEventCallbacks.Find(GAS_EVENT_DMG_RECEIVED)) Events->Remove(HitHandle);
    };
    if (!Living->ActivateEmbodiedActor(Fighter, Restored)) return false;
    TestEqual(TEXT("one condition effect restores all gauges"), Commits, 1);
    TestFalse(TEXT("the active actor now owns condition"), Fixture.Read(Fighter).IsSet());
    TestEqual(TEXT("health advances by the GAS rate"), ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(), ExpectedHealth, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("stamina advances without an offscreen tick"), ASC->GetSet<UMythicAttributeSet_Utility>()->GetCurrentStamina(), ExpectedStamina, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("strain advances on Clock time"), Living->ReadRecentEncounterStrain(*Restored), ExpectedStrain, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("buildup decays without a second proc"), ASC->GetSet<UMythicAttributeSet_Defense>()->GetPoisonBuildup(), ExpectedPoison, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("restoring a wound does not deal another hit"), Hits, 0);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusClockTest, "Mythic.Values.Status.ClockExecutesGAS",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusClockTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByBuildupAttribute(UMythicAttributeSet_Defense::GetPoisonBuildupAttribute()) : nullptr;
    if (!Clock || !Poison || !Poison->EffectToApply) return false;
    const auto *Effect = Poison->EffectToApply.GetDefaultObject();
    const double Period = Effect->Period.GetValueAtLevel(1.f);
    if (!TestTrue(TEXT("the shipped poison can stack before its first tick"), Period > 0. && Effect->StackLimitCount > 1)) return false;
    Clock->SetPaused(true);
    const double Start = Clock->GetWorldTime();
    const auto Fighter = Fixture.Create(TAG_NPC_ROLE_GUARD);
    const auto Rival = Fixture.Create(TAG_NPC_ROLE_BANDIT);
    auto *Target = Fixture.Acquire(Fighter);
    auto *Source = Fixture.Acquire(Rival);
    if (!Fixture.Living->ActivateEmbodiedActor(Fighter, Target) || !Fixture.Living->ActivateEmbodiedActor(Rival, Source)) return false;
    auto *ASC = CastChecked<UMythicAbilitySystemComponent>(Target->GetAbilitySystemComponent());
    auto *Attacker = Source->GetAbilitySystemComponent();
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    const float Before = Life->GetHealth();
    if (!Registry->ApplyStatusEffect(ASC, Poison, Source, Source)) return false;
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer());
    const auto Groups = ASC->GetActiveEffects(Query);
    if (!TestEqual(TEXT("one active poison"), Groups.Num(), 1)) return false;
    const auto Group = Groups[0];

    int32 Received = 0;
    int32 Sent = 0;
    const auto OnTarget = ASC->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddLambda(
        [&](UAbilitySystemComponent *Other, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle Handle) {
            if (Other == Attacker && Handle == Group && Spec.GetContext().GetSourceObject() == Poison) ++Received;
        });
    const auto OnSource = Attacker->OnPeriodicGameplayEffectExecuteDelegateOnTarget.AddLambda(
        [&](UAbilitySystemComponent *Other, const FGameplayEffectSpec &, FActiveGameplayEffectHandle Handle) {
            if (Other == ASC && Handle == Group) ++Sent;
        });
    ON_SCOPE_EXIT {
        ASC->OnPeriodicGameplayEffectExecuteDelegateOnSelf.Remove(OnTarget);
        Attacker->OnPeriodicGameplayEffectExecuteDelegateOnTarget.Remove(OnSource);
    };
    auto Advance = [&](double Offset) {
        Clock->Restore(Start + Offset);
        Fixture.World->Tick(LEVELTICK_All, 0.f);
    };
    Advance(Period / 2.);
    if (!Registry->ApplyStatusEffect(ASC, Poison, Source, Source)) return false;
    const auto *Active = ASC->GetActiveGameplayEffect(Group);
    if (!TestTrue(TEXT("refresh keeps the GAS stack and no periodic timer"),
            Active && Active->Spec.GetStackCount() == 2 && !Active->PeriodHandle.IsValid())) return false;
    const float Damage = Active->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    if (!TestTrue(TEXT("both contributions fit in the living target"), Damage > 0.f && Damage < Before)) return false;
    TestEqual(TEXT("neither application damages immediately"), Life->GetHealth(), Before);
    Advance(Period);
    TestEqual(TEXT("the original phase applies the exact aggregate once"), Life->GetHealth(), Before - Damage, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("target GAS callback"), Received, 1);
    TestEqual(TEXT("source GAS callback"), Sent, 1);
    if (!ASC->RemoveActiveGameplayEffect(Group)) return false;
    Advance(Period * 2.);
    TestEqual(TEXT("removing the group cancels its pulse"), Received, 1);
    return true;
}
#endif
