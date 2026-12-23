#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"

#include "AbilitySystemComponent.h"
#include "AI/MythicTags_AI.h"
#include "Replication/MythicNpcReplication.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "World/Death/MythicCorpse.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GameplayEffect.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/EnvironmentController/MythicEnvironmentHazardComponent.h"
#include "World/Feedback/MythicCamaraderieComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include <limits>
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Animation/AnimMontage.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/Abilities/MythicNpcStrikeAbility.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/Abilities/MythicGA_Skill.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Stats/MythicStatDefinition.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Itemization/MythicTags_Inventory.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicEntityCombatPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "MassAbilityRuntime.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#include "Tests/GAS/MythicHeldEffects.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Mass/MythicNpcAgent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "MassEntityQuery.h"
#include "Serialization/MemoryWriter.h"
#include "MassExecutionContext.h"
#include "MassExecutor.h"
#include "MassNavigationProcessors.h"
#include "MassProcessingContext.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Survival/SurvivalCore.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GAS/Effects/MythicRestoreCondition.h"
#include "GAS/Effects/MythicConditionCheckpoint.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicResidentGear.h"
#include "Itemization/MythicLootSettings.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusGroupReservation.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicAttributeProvenance.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "UI/ViewModels/MythicPlayerStatusViewModel.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassSimulationSubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Misc/ScopeExit.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Engine/LocalPlayer.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Settings/MythicClockSettings.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"

namespace {
float FindBaseline(const UGameplayEffect *Effect, const FGameplayAttribute &Attribute) {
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
    const auto& Roles = MythicNpcSpawner::GetRoles();
    const auto* Kind = MythicNpcSpawner::GetKinds().RoleKind;
    if (!TestTrue(TEXT("The role kind attacks with equipped weapons and has a baseline"),
        Kind && Kind->Body.bUseEquippedWeapon && !Kind->Body.Strike && !Kind->Body.Effects.IsEmpty())) return false;
    FMythicNpcBody Preview = Kind->Body;
    Preview.bUseEquippedWeapon = false;
    TestTrue(TEXT("A peaceful role needs no attack"), Preview.IsValid(true) && !Preview.HasAttack());
    Preview.StrikeTags.AddTag(ACTION_REACH_MELEE);
    TestFalse(TEXT("A missing natural attack cannot supply action tags"), Preview.IsValid(true));
    for (const auto &Definition : MythicNpcSpawner::GetKinds().Definitions) {
        const auto &Body = Definition->Body;
        if (!Body.Strike) continue;
        TestTrue(Definition->GetName() + TEXT(" classifies the reach of its own strike"), Body.StrikeTags.HasTag(ACTION_REACH));
        Preview = Body;
        Preview.bUseEquippedWeapon = true;
        TestFalse(TEXT("A natural attack and an equipped weapon cannot both own a strike"), Preview.IsValid(false));
    }
    for (const auto& Job : Roles.Assignments) {
        const auto* Role = Roles.Find(Job.Role);
        if (!Role || !Role->CanFight()) continue;
        const auto Tier = Kind->ResolveTier(&Job);
        TestTrue(Job.Name.ToString() + TEXT(" has a combat tier"), GetAITierInt(Tier) >= 0);
    }
    bool bGrantsDamage = false;
    bool bGrantsArmor = false;
    for (const TSubclassOf<UGameplayEffect> &EffectClass : Kind->Body.Effects) {
        const UGameplayEffect *Effect = EffectClass ? EffectClass->GetDefaultObject<UGameplayEffect>() : nullptr;
        if (FindBaseline(Effect, UMythicAttributeSet_Offense::GetDamagePerHitAttribute()) > 0.0f) {
            bGrantsDamage = true;
        }
        if (FindBaseline(Effect, UMythicAttributeSet_Defense::GetArmorAttribute()) > 0.0f) {
            bGrantsArmor = true;
        }
    }
    TestTrue(TEXT("The baseline grants damage"), bGrantsDamage);

    TestTrue(TEXT("The baseline grants armor"), bGrantsArmor);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNPCTierDamageTest,
    "Mythic.Combat.NPCTierDamage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNPCTierDamageTest::RunTest(const FString &Parameters) {
    const auto* Kind = MythicNpcSpawner::GetKinds().RoleKind;
    if (!TestNotNull(TEXT("The shared combat baseline is available"), Kind)) return false;
    float Baseline = 0.0f;
    for (const TSubclassOf<UGameplayEffect> &EffectClass : Kind->Body.Effects) {
        const UGameplayEffect *Effect = EffectClass ? EffectClass->GetDefaultObject<UGameplayEffect>() : nullptr;
        Baseline = FMath::Max(Baseline, FindBaseline(Effect, UMythicAttributeSet_Offense::GetDamagePerHitAttribute()));
    }
    TestTrue(TEXT("the boss has a non-zero damage baseline to scale"), Baseline > 0.0f);

    const float SuperiorHit = Baseline * FMythicEnemyScaling::GetTierScaling(AI_TIER_SUPERIOR).DamageMult;
    const float BossHit = Baseline * FMythicEnemyScaling::GetTierScaling(AI_TIER_BOSS).DamageMult;

    TestTrue(TEXT("a superior actually hits for something"), SuperiorHit > 0.0f);
    TestTrue(TEXT("a boss hits harder than a superior"), BossHit > SuperiorHit);

    return true;
}

namespace {
struct FMythicPoolTestWorld {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    FMassEntityManager *Manager = nullptr;
    TArray<FMassEntityHandle> Entities;

    AMythicPlayerState *Player = nullptr;
    AMythicPlayerController *Controller = nullptr;
    AMythicCharacter_Player *Pawn = nullptr;

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!World || !World->SetGameMode(FURL())) return false;
        World->InitializeActorsForPlay(FURL());
        Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        if (!Test.TestTrue(TEXT("The authority owns a live Mass population"),
            Mass && Living && Living->IsSystemActive() && Living->GetPersistentNPCRegistry())) return false;
        Manager = &Mass->GetMutableEntityManager();
        return true;
    }

    ~FMythicPoolTestWorld() {
        for (const auto Entity : Entities) {
            if (Manager->IsEntityValid(Entity)) Manager->DestroyEntity(Entity);
        }
        if (World) DestroyOwnedAbilityTestWorld(Game.Get());
    }

    FMassEntityHandle Create(FGameplayTag Tag, EMythicEntityIdentityProvenance Provenance = EMythicEntityIdentityProvenance::Runtime,
                             FMythicEntityId Existing = {}) {
        const UScriptStruct *Composition[] = {
            FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(), FMythicNPCTag::StaticStruct()
        };
        TArray<FMassEntityHandle> Created;
        const auto Creation = Manager->BatchCreateEntities(Manager->CreateArchetype(MakeArrayView(Composition)), 1, Created);
        const auto Entity = Created[0];
        Entities.Add(Entity);
        auto &Identity = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        auto& Inputs = MythicTestIdentity::Edit(Identity);
        Inputs.KindTag = MythicNpcSpawner::GetKinds().RoleKind->Profile.KindTag;
        Inputs.RoleTag = Tag;
        Inputs.NameSeed = GetTypeHash(Tag);
        Inputs.EntityId = Existing.IsValid() ? Existing
            : Living->GetPersistentNPCRegistry()->AllocateEntityIdentity(Inputs.NameSeed, Provenance);
        return Entity;
    }

    bool SpawnWearer(FAutomationTestBase &Test) {
        Player = MythicNpcPossessionTests::CreateWearer(Test, World);
        if (!Player) return false;
        Controller = Cast<AMythicPlayerController>(Player->GetOwner());
        if (!Controller) return false;
        Pawn = World->SpawnActor<AMythicCharacter_Player>();
        if (!Pawn) return false;
        Controller->Possess(Pawn);
        Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
        auto *ASC = Player->GetMythicAbilitySystemComponent();
        return Test.TestTrue(TEXT("The character owns the equipped player's abilities"),
            ASC && ASC->GetAvatarActor() == Pawn && Pawn->GetAbilitySystemComponent() == ASC);
    }

    bool SpawnPlayer() {
        Player = World->SpawnActor<AMythicPlayerState>();
        Controller = World->SpawnActor<AMythicPlayerController>();
        Pawn = World->SpawnActor<AMythicCharacter_Player>();
        if (!Player || !Controller || !Pawn) return false;
        Controller->PlayerState = Player;
        Player->SetOwner(Controller);
        if (!Player->AuthoritySetPersistentEntityId(FMythicEntityId::FromAuthorityGuid(
                EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid()))) return false;
        Controller->Possess(Pawn);
        return Pawn->GetController() == Controller;
    }

    void Activate(FMassEntityHandle Entity) {
        if (!Manager->DoesEntityHaveElement<FMythicSignificanceFragment>(Entity)) {
            Manager->AddFragmentToEntity(Entity, FMythicSignificanceFragment::StaticStruct());
        }
        const MythicNpcSpawner::FAgentSite Site{Entity, FVector::ZeroVector};
        MythicNpcSpawner::ActivateAgents(*Manager, *Living, MakeArrayView(&Site, 1));
    }

    AMythicNpcHusk *Host(FMassEntityHandle Entity, EMythicHuskDemand Demand = EMythicHuskDemand::Effect) {
        if (!Manager->DoesEntityHaveElement<FTransformFragment>(Entity)) {
            Manager->AddFragmentToEntity(Entity, FTransformFragment::StaticStruct());
        }
        if (Demand == EMythicHuskDemand::Hit) return Living->ClaimHit(Entity, Read(Entity).Subject);
        return MythicTestIdentity::BorrowForEffect(*Living, Entity);
    }

    bool Release(FMassEntityHandle Entity) {
        return MythicTestIdentity::ReleaseEffectHost(*Living, Entity);
    }

    FMythicCondition Read(FMassEntityHandle Entity) const {
        FMythicCondition Result;
        const auto &Identity = Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        Living->ReadBodyCondition(Entity, Identity.GetEntityId(), Result);
        return Result;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMovementHandoffTest, "Mythic.Population.Husks.MovementHandoff",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMovementHandoffTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto &Manager = *Fixture.Manager;
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!Clock || !Registry) return false;
    const auto Entity = Fixture.Create(MythicTestIdentity::GuardRole());
    Fixture.Activate(Entity);
    auto *Husk = Fixture.Host(Entity, EMythicHuskDemand::Effect);
    if (!TestNotNull(TEXT("A moving guard accepts effects"), Husk)) return false;
    const auto Speed = [&] { return Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).TopSpeed(); };
    const float FullSpeed = Speed();
    const auto *Slow = Registry->FindStatusByMeter(EMythicStatusMeter::Slow);
    const auto *Stun = Registry->FindStatusByMeter(EMythicStatusMeter::Stun);
    const auto *Combat = GetDefault<UMythicCombatSettings>();
    if (!TestTrue(TEXT("GAS slows the guard"), Registry->ApplyStatusEffect(Husk->GetAbilitySystemComponent(),
            Slow, Husk, Husk, Combat->MaxStatusDurationSeconds) && Speed() > 0.f && Speed() < FullSpeed)) return false;
    const float SlowSpeed = Speed();
    if (!TestTrue(TEXT("Stun stops a slowed guard"), Registry->ApplyStatusEffect(Husk->GetAbilitySystemComponent(),
            Stun, Husk, Husk, Combat->MinStatusDurationSeconds) && Speed() == 0.f)) return false;
    Living.CancelHuskRequest(Entity);
    Living.ServiceHusks(Manager, Clock->GetWorldTime());
    const auto Saved = Fixture.Read(Entity);
    const auto *Stop = Saved.Statuses.FindByPredicate([&](const auto &Group) { return Group.GrantedState == Stun->GrantedStateTag; });
    const auto *Walk = Saved.Statuses.FindByPredicate([&](const auto &Group) { return Group.GrantedState == Slow->GrantedStateTag; });
    if (!TestTrue(TEXT("Both effects outlive the lease"), !Living.FindHusk(Entity)
            && Stop && Walk && Stop->Remaining < Walk->Remaining && Speed() == 0.f)) return false;
    const auto Boundary = [&] { return Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).SpeedValidUntil; };
    const double Resume = Saved.WrittenAt + Stop->Remaining;
    const double Recover = Saved.WrittenAt + Walk->Remaining;
    TestEqual(TEXT("The first boundary is the end of stun"), Boundary(), Resume);
    MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
    Clock->Restore(Resume);
    Fixture.Activate(Entity);
    TestEqual(TEXT("Re-entering during slow matches GAS"), Speed(), SlowSpeed);
    TestEqual(TEXT("The remaining slow owns the next speed change"), Boundary(), Recover);
    Clock->Restore(Recover);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Living.RefreshAgentMovement(Entity, Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity), Clock->GetWorldTime());
    TestNull(TEXT("Movement recovery needs no host"), Living.FindHusk(Entity));
    TestEqual(TEXT("The guard recovers without another hit"), Speed(), FullSpeed);
    TestEqual(TEXT("No further check is due"), Boundary(), MAX_dbl);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHuskLeaseTest, "Mythic.Population.Husks.IdentityAndHandoff",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHuskLeaseTest::RunTest(const FString &) {
    auto Session = MakeShared<FMythicPoolTestWorld>();
    auto &Fixture = *Session;
    if (!Fixture.Open(*this)) return false;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    const auto &Pool = UMythicPopulationSettings::Get().HuskPool;
    TestEqual(TEXT("clients have no GAS pool"), Pool.HuskLimit(NM_Client), 0);
    TestTrue(TEXT("dedicated capacity covers a listen host"),
        Pool.HuskLimit(NM_DedicatedServer) >= Pool.HuskLimit(NM_ListenServer) && Pool.HuskLimit(NM_ListenServer) >= Pool.HusksPerPlayer);

    const auto Entity = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Other = Fixture.Create(MythicTestIdentity::BanditRole());
    const auto Id = Fixture.Read(Entity).Subject;
    Fixture.Activate(Entity);
    if (!TestTrue(TEXT("a real agent owns its transform"), Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity))) return false;
    FMythicCombatQueryHit Hit;
    Hit.Kind = EMythicCombatQueryHitKind::MassEntity;
    Hit.EntityId = Id;
    Hit.MassEntity = Entity;
    TestNull(TEXT("Selecting a Mass target leaves it on Mass"), Hit.ResolveActor(*Fixture.World));
    TestEqual(TEXT("A hit cannot allocate an ability actor"), Living.NumHusks(), 0);
    auto *Husk = Fixture.Host(Entity, EMythicHuskDemand::Hit);
    if (!TestTrue(TEXT("The test binds an existing GAS recipient"), Husk && Living.FindHusk(Entity) == Husk)) return false;
    TestEqual(TEXT("Only the requested actor exists"), Living.NumHusks(), 1);
    Hit.EntityId = Fixture.Read(Other).Subject;
    TestNull(TEXT("The wrong identity cannot resolve the bound actor"), Hit.ResolveActor(*Fixture.World));
    Hit.EntityId = Id;
    TestTrue(TEXT("the hit resolves to the same ASC throughout the lease"),
        Hit.ResolveActor(*Fixture.World) == Husk && Hit.ToHitResult(Husk->GetActorLocation()).GetActor() == Husk && Husk->GetActivation()
        && Husk->Health().GetEntityId() == Id && Husk->Health().GetHealth() > 0.f);
    TestEqual(TEXT("A claimed target has no NPC pawn"), MythicTestIdentity::CountNpcPawns(*Fixture.World), 0);
    const auto &ASC = Husk->Abilities();
    TestFalse(TEXT("no actor or component replication"), Husk->GetIsReplicated() || ASC.GetIsReplicated() || Husk->Health().GetIsReplicated());
    TestFalse(TEXT("no collision or movement"), Husk->GetActorEnableCollision() || Husk->FindComponentByClass<UMovementComponent>() != nullptr);
    TestTrue(TEXT("GAS cannot start an attack without a strike slot"),
        Husk->GetAttackClass() && !Husk->Abilities().TryActivateAbilityByClass(Husk->GetAttackClass()));
    const auto Now = UMythicClockSubsystem::Now(*Fixture.World);
    auto &Transform = Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform();
    Transform.AddToTranslation(FVector::ForwardVector * Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity).Radius);
    Living.ServiceHusks(Manager, Now);
    TestTrue(TEXT("the host follows the authoritative transform"), Husk->GetActorTransform().Equals(Transform));
    auto *Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto *View = Views ? Views->Find(Entity) : nullptr;
    if (!TestNotNull(TEXT("the active agent has a public frame"), View)) return false;
    Living.CancelHuskRequest(Entity);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Session, Entity, Hit, Husk, Views, Instance = View->Frame.Instance,
                                                       Claimed = GFrameCounter]() mutable {
        if (GFrameCounter == Claimed) return false;
        auto &World = *Session->World;
        auto &Entities = *Session->Manager;
        World.TimeSeconds += UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::Modular).EventRetentionSeconds;
        Session->Living->ServiceHusks(Entities, UMythicClockSubsystem::Now(World));
        TestNull(TEXT("disengagement releases the idle lease"), Session->Living->FindHusk(Entity));
        TestTrue(TEXT("parked GAS has no avatar identity"), !Husk->GetActivation() && !Husk->GetEntityId().IsValid()
            && !Husk->Health().GetBoundEntityId().IsValid() && !Husk->GetMassSource().IsSet());
        Views->Update(Entities);
        const auto *Idle = Views->Find(Entity);
        TestTrue(TEXT("the same body remains after its combat events expire"), Idle && Idle->Frame.Instance == Instance);
        TestEqual(TEXT("The visible idle agent needs no pawn"), MythicTestIdentity::CountNpcPawns(World), 0);
        TestNull(TEXT("A previous hit cannot reclaim a parked actor"), Hit.ResolveActor(World));
        TestTrue(TEXT("An explicit request reuses the idle actor"),
            Session->Host(Entity, EMythicHuskDemand::Hit) == Husk && Session->Living->NumHusks() == 1);
        const auto *Rejoined = Views->Find(Entity);
        TestTrue(TEXT("a later hit still names the original body"), Rejoined && Rejoined->Frame.Instance == Instance);
        MythicNpcSpawner::ReleaseAgents(Entities, MakeArrayView(&Entity, 1));
        TestNull(TEXT("leaving the activation area retires the frame"), Views->Find(Entity));
        Entities.DestroyEntity(Entity);
        TestNull(TEXT("retiring the agent unbinds its lease"), Session->Living->FindHusk(Entity));
        TestNull(TEXT("an old hit cannot target a recycled lease"), Hit.ResolveActor(World));
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHuskStrikeTest, "Mythic.Combat.NpcStrike.AuthoredContact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace {
bool ExerciseHuskStrike(FAutomationTestBase &Test, FMythicPoolTestWorld &Fixture) {
    auto *World = Fixture.World;
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Brain = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Clock || !Brain) return false;
    const auto Entity = Fixture.Create(MythicTestIdentity::BanditRole());
    const auto Id = Fixture.Read(Entity).Subject;
    auto &Manager = *Fixture.Manager;
    Manager.AddTagToEntity(Entity, FMythicDebugNpcTag::StaticStruct());
    Fixture.Activate(Entity);
    auto *Husk = Fixture.Living->ClaimHit(Entity, Id);
    const auto *Weapon = Husk ? Husk->GetResidentWeapon() : nullptr;
    if (!Test.TestTrue(TEXT("the shipped bandit equips a real weapon"), Weapon && Weapon->GetOwningItemInstance())) return false;
    auto *Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto *View = Views ? Views->Find(Entity) : nullptr;
    if (!Test.TestTrue(TEXT("the same agent presents its equipped outfit"), View && !View->Frame.Outfit.Parts.IsEmpty())) return false;
    const auto Instance = View->Frame.Instance;
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    for (const auto &Part : View->Frame.Outfit.Parts) {
        const auto *Definition = Catalog ? Catalog->FindPart(Part.Part) : nullptr;
        if (!Test.TestTrue(TEXT("the viewing client can load each published part"), Definition && Definition->Mesh.LoadSynchronous())) return false;
    }
    const auto *Grant = Husk->Abilities().FindAbilitySpecFromClass(UMythicNpcStrikeAbility::StaticClass());
    const auto *Strike = Grant ? Cast<UMythicNpcStrikeAbility>(Grant->GetPrimaryInstance()) : nullptr;
    if (!Test.TestNotNull(TEXT("the host owns its permanent strike"), Strike)) return false;

    for (const auto &Spec : Husk->Abilities().GetActivatableAbilities()) {
        Test.TestNull(TEXT("The comparison NPC has no separate weapon ability"), Cast<UAttackFragment>(Spec.SourceObject.Get()));
    }
    const auto *Montage = Weapon->AttackConfig.AttackMontage.Get();
    TArray<FName> Sections;
    if (!Montage || !Weapon->GetRuntimeAttackSectionNames(Sections)) return false;
    float Earliest = MAX_flt, LatestFirst = 0.f, EarliestSecond = MAX_flt, Duration = 0.f;
    FVector Center = FVector::ZeroVector;
    double MaxRange = 0.;
    int32 Count = 0;
    for (const FName Name : Sections) {
        const auto *Section = Weapon->GetRuntimeSection(Name);
        if (!Test.TestTrue(TEXT("each equipped variant offers a later contact"),
                Section && Section->AuthorizedHitSamples.Num() > 1)) return false;
        const auto &Samples = Section->AuthorizedHitSamples;
        Duration = FMath::Max(Duration, Section->DurationSeconds);
        Earliest = FMath::Min(Earliest, Samples[0].OffsetSeconds);
        LatestFirst = FMath::Max(LatestFirst, Samples[0].OffsetSeconds);
        EarliestSecond = FMath::Min(EarliestSecond, Samples[1].OffsetSeconds);
        float Begin, End;
        Montage->GetSectionStartAndEndTime(Montage->GetSectionIndex(Name), Begin, End);
        for (const auto &Sample : Samples) {
            const auto *Notify = Sample.Notify.Get();
            if (!Notify) return false;
            const auto *Event = Montage->Notifies.FindByPredicate([Notify](const auto &N) { return N.Notify.Get() == Notify; });
            Test.TestTrue(TEXT("the server sample is the exact montage notify relative to its section"),
                Event && FMath::IsNearlyEqual(Event->GetTriggerTime() - Begin, Sample.OffsetSeconds));
            MaxRange = FMath::Max(MaxRange, Notify->HitboxLocationOffset.Size() + Notify->HitboxRadius);
            Center += Notify->HitboxLocationOffset;
            ++Count;
        }
    }
    if (!Test.TestTrue(TEXT("the first hit and follow-through can be observed separately"),
            Earliest > 0.f && LatestFirst < EarliestSecond)) return false;
    const auto Other = Fixture.Create(MythicTestIdentity::GuardRole());
    Fixture.Activate(Other);
    const FMythicStrikeTarget Target(Other, Fixture.Read(Other).Subject);
    auto* Victim = Fixture.Living->ClaimHit(Other, Target.Id);
    FMythicCombatCapsule Capsule;
    if (!Victim || !Target.Resolve(*World, Capsule)) return false;
    const auto Move = [&](const FVector& Position) {
        Manager.GetFragmentDataChecked<FTransformFragment>(Other).GetMutableTransform().SetLocation(
            Position - FVector::UpVector * Victim->GetCenterHeight());
    };
    auto *Receiver = Victim->GetAbilitySystemComponent();
    int32 Applied = 0;
    const auto Listener = Receiver->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [&](UAbilitySystemComponent *Source, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
            if (!Spec.Def || Spec.Def->GetClass() != MythicWeaponDamage::GetApplicationEffectClass().Get()) return;
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
            Test.TestTrue(TEXT("application retains the host, item and damage origin"),
                Source == &Husk->Abilities() && Context && Context->GetSourceObject() == Weapon
                && Context->DamageOrigin == GAS_HIT_DIRECTWEAPON);
            ++Applied;
        });
    ON_SCOPE_EXIT { Receiver->OnGameplayEffectAppliedDelegateToSelf.Remove(Listener); };
    Center /= Count;
    const FVector Near = Center + FVector::UpVector * Husk->GetCenterHeight();
    const FVector Far = Near + FVector::ForwardVector * (MaxRange + Capsule.Radius + Center.Size());
    const auto Advance = [&](double Time) {
        Clock->Restore(Time);
        // Run the real deadline phase without evicting agents from this viewerless test world.
        FWorldDelegates::OnWorldPreActorTick.Broadcast(World, LEVELTICK_All, 0.f);
    };
    const auto Start = [&] {
        return Brain->RequestStrike(Id, Target.Id, EMythicStrikeRole::Melee, {}) == EMythicEngagementAction::Strike
            && Husk->TryStrike(Target) && Strike->IsActive();
    };
    for (const bool bMissFirst : {false, true}) {
        Move(bMissFirst ? Far : Near);
        if (!Test.TestTrue(TEXT("slot holder commits a strike"), Start())) return false;
        const int32 Before = Applied;
        const double At = Clock->GetWorldTime();
        const float Rate = Strike->GetClampedAttackSpeedPlayRate();
        Advance(At + Earliest / Rate / 2.);
        Test.TestEqual(TEXT("no damage during anticipation"), Applied, Before);
        Advance(At + FMath::Lerp(LatestFirst, EarliestSecond, .5f) / Rate);
        Test.TestEqual(TEXT("only a contact at the first sample hits"), Applied, Before + !bMissFirst);
        Move(Near);
        Advance(At + Duration / Rate);
        Test.TestEqual(TEXT("a later sample can rescue a miss but cannot double hit"), Applied, Before + 1);
        Test.TestFalse(TEXT("the slot returns after recovery"), Strike->IsActive() || Brain->GetEngagements().Holds(Id));
    }
    if (!Test.TestTrue(TEXT("a new windup may start"), Start())) return false;
    const float Rate = Strike->GetClampedAttackSpeedPlayRate();
    Husk->Abilities().CancelAbilityHandle(Grant->Handle);
    Advance(Clock->GetWorldTime() + Duration / Rate);
    Test.TestEqual(TEXT("cancelling the ability cancels contact"), Applied, 2);

    const auto ItemId = Weapon->GetOwningItemInstance()->GetItemInstanceGuid();
    auto &Life = Husk->Health();
    TWeakObjectPtr<AMythicCorpse> Corpse;
    const auto Death = Life.OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Record) {
        Test.TestTrue(TEXT("the death names the same Mass bandit"), Record.Entity == Entity && Record.VictimId == Id);
        Corpse = Record.Corpse;
    });
    ON_SCOPE_EXIT { Life.OnDeathResolved.Remove(Death); };
    auto Context = Receiver->MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    const auto Counter = Receiver->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Context);
    if (!Counter.IsValid()) return false;
    UMythicAttributeSet_Life::SeedHealth(Husk->Abilities(), GetDefault<UMythicCombatSettings>()->MinChipDamage);
    Receiver->ApplyGameplayEffectSpecToTarget(*Counter.Data, &Husk->Abilities());
    if (!Test.TestTrue(TEXT("a lethal return hit kills the bandit"), Life.IsDead())
        || !Test.TestTrue(TEXT("the registry records permanent death"), Fixture.Living->GetPersistentNPCRegistry()->IsPermaDead(Id))
        || !Test.TestTrue(TEXT("the corpse belongs to the dead bandit"), Corpse.IsValid() && Corpse->GetSourceEntityId() == Id)
        || !Test.TestTrue(TEXT("the corpse inventory is open for transfers"), Corpse->CanReceivePossessions()
            && !Corpse->GetContainerInventory()->GetAllSlots().IsEmpty())) return false;
    Test.TestTrue(TEXT("death is public before pool release"), Views->Lingers(Entity));
    Test.TestTrue(TEXT("the corpse takes over the exact public body"), Instance.IsValid()
        && Corpse->GetSourceInstance() == Instance && Views->HasCorpse(Instance));
    const auto CountItems = [&] {
        int32 Found = 0;
        for (const auto &Slot : Corpse->GetContainerInventory()->GetAllSlots()) {
            if (Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == ItemId) ++Found;
        }
        return Found;
    };
    Test.TestEqual(TEXT("the exact equipped item has one new owner"), CountItems(), 1);
    Test.TestNull(TEXT("a transferred item cannot be used by the husk"), Husk->GetResidentWeapon());
    Fixture.Living->ServiceHusks(Manager, Clock->GetWorldTime());
    Test.TestNull(TEXT("the dead host is parked after settlement"), Fixture.Living->FindHusk(Entity));
    Test.TestEqual(TEXT("parking the host preserves the transferred item"), CountItems(), 1);
    World->TimeSeconds += UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::Modular).DeathLingerSeconds;
    Views->Update(Manager);
    Test.TestNull(TEXT("the corpse outlives the retired animation"), Views->Find(Entity));
    return true;
}
}

bool FMythicHuskStrikeTest::RunTest(const FString &) {
    const auto Fixture = MakeShared<FMythicPoolTestWorld>();
    if (!Fixture->Open(*this)) return false;
    Fixture->World->BeginPlay();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            TestTrue(TEXT("the equipped strike runs to completion"), ExerciseHuskStrike(*this, *Fixture));
        });
    }));
    return true;
}

namespace {
void IndexSkillTargets(FMythicPoolTestWorld &Fixture) {
    auto &Manager = *Fixture.Manager;
    auto *Grid = NewObject<UMassNavigationObstacleGridProcessor>(Fixture.World);
    Grid->CallInitialize(Fixture.World, Manager.AsShared());
    UE::Mass::FProcessingContext Frame(Manager.AsShared(), Fixture.World->GetDeltaSeconds());
    UE::Mass::Executor::Run(*Grid, Frame);
    Manager.FlushCommands();
}

struct FMassCombatWorld : FMythicPoolTestWorld {
    FMythicStrikeTarget First;
    FMythicStrikeTarget Bandit;
    float PerHit = 0.f;
    float PerKill = 0.f;
    TWeakObjectPtr<UMythicGA_AbilityWindow> CastWindow;
    uint64 Started = 0;
};

bool BeginEquippedSkill(FAutomationTestBase &Test, FMassCombatWorld &Fixture, const FMythicStrikeTarget &Target) {
    auto *Skills = Fixture.Player->GetSkillComponent();
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    auto *Skill = LoadObject<UMythicSkillDefinition>(nullptr,
        TEXT("/Game/Mythic/Progression/Abilities/DA_Ability_Winterbite.DA_Ability_Winterbite"));
    if (!Test.TestTrue(TEXT("Learn the catalogued ability"), Skill && Skill->RuntimeAbility.LoadSynchronous()
        && Skills->IsReady() && Skills->LearnSkill(Skill))) return false;
    Skills->ServerEquipSkill(0, Skill);
    auto *Window = Skills->GetWindow(0);
    if (!Test.TestNotNull(TEXT("Equipping grants the live Blueprint"), Window)) return false;

    auto &Pose = Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Target.Entity).GetMutableTransform();
    Pose.SetLocation(FVector(4000, 0, 0));
    FMythicCombatCapsule Bounds;
    if (!Target.Resolve(*Fixture.World, Bounds)) return false;
    FVector Eye;
    FRotator Facing;
    Fixture.Pawn->GetActorEyesViewPoint(Eye, Facing);
    Fixture.Pawn->AddActorWorldOffset(Bounds.Center - Eye - FVector(250, 0, 0));
    Fixture.Controller->SetControlRotation(FRotator::ZeroRotator);
    IndexSkillTargets(Fixture);
    const auto Source = UMythicCombatRelationshipLibrary::ResolveEntityId(Fixture.Pawn);
    Fixture.Manager->GetFragmentDataChecked<FMythicNpcFightFragment>(Target.Entity).Opponent = Source;
    if (!Test.TestTrue(TEXT("The bandit pursues the player"),
        UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Fixture.World, Source, Target.Id))) return false;
    // A headless controller supplies the aim, with no camera viewport.
    TGuardValue<bool> Headless(Window->bRequiresCameraAim, false);
    Fixture.Started = GFrameCounter;
    Fixture.Bandit = Target;
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    if (!Vitals || Window->WindupSeconds <= 0.f) return false;
    const float Before = Vitals->GetCurrentStamina();
    const auto Pending = [&] {
        return Skills->PressSkill(0) && Window->IsActive() && Window->IsAwaitingCommit()
            && Vitals->GetCurrentStamina() == Before && Skills->GetCooldownRemaining(Skill) <= 0.f;
    };
    if (!Test.TestTrue(TEXT("Windup reserves no stamina and starts no cooldown"), Pending())) return false;
    ASC->AddLooseGameplayTag(GAS_DEBUFF_STUNNED);
    ASC->RemoveLooseGameplayTag(GAS_DEBUFF_STUNNED);
    if (!Test.TestTrue(TEXT("A brief stun cancels the windup for free"), !Window->IsActive()
        && Vitals->GetCurrentStamina() == Before && Skills->GetCooldownRemaining(Skill) <= 0.f)) return false;
    if (!Test.TestTrue(TEXT("The same equipped skill can start again immediately"), Pending())) return false;
    const auto Focus = Window->GetWindowRecipient();
    if (!Test.TestTrue(TEXT("Winterbite locks the pursuing bandit"),
        Focus.Id == Target.Id && Focus.Entity == Target.Entity)) return false;
    Fixture.CastWindow = Window;
    return true;
}

bool FinishEquippedSkill(FAutomationTestBase &Test, FMassCombatWorld &Fixture) {
    auto *Window = Fixture.CastWindow.Get();
    if (!Window || !Window->IsAwaitingCommit()) return false;
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    const auto &Target = Fixture.Bandit;
    const auto &Pose = Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Target.Entity).GetTransform();
    int32 Openings = 0;
    FGameplayEffectContextHandle Opening;
    bool bSelected = false;
    const auto OnBegin = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_SKILL_BEGIN).AddLambda([&](const FGameplayEventData *Event) {
        ++Openings;
        Opening = Event->ContextHandle;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Opening);
        const auto *Participant = Context ? Context->MassParticipant : nullptr;
        bSelected = Participant && Participant->Entity == Target.Entity && Context->MassTarget == Target.Id
            && Participant->HealthFraction > 0.f && Participant->HealthFraction < 1.f
            && Participant->Forward.Equals(Pose.GetUnitAxis(EAxis::X)) && Participant->Location.Equals(Pose.GetLocation())
            && Event->TargetTags == Participant->Tags;
    });
    int32 PreHits = 0;
    FGuid Interrupt;
    const FGameplayTagContainer DamageEvents(GAS_EVENT_DMG_PRE.GetTag().RequestDirectParent());
    const auto BeforeHit = ASC->AddGameplayEventTagContainerDelegate(DamageEvents,
        FGameplayEventTagMulticastDelegate::FDelegate::CreateLambda([&](FGameplayTag Tag, const FGameplayEventData *Event) {
            if (Tag != GAS_EVENT_DMG_PRE || !Event) return;
            const auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
            if (Hit && Hit->MassParticipant && Hit->MassParticipant->Entity == Target.Entity && Hit->MassTarget == Target.Id
                && Event->TargetTags == Hit->MassParticipant->Tags && Event->TargetData.Num() == 1) {
                ++PreHits;
                if (Interrupt.IsValid() && Hit->ActionGroupId == Interrupt) Window->EndAbilityAction(Interrupt);
            }
        }));
    int32 Delivered = 0;
    FName Action;
    FGameplayTagContainer DeliveredTags;
    FMythicCondition AtImpact;
    auto &Events = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED);
    const auto Listener = Events.AddLambda([&](const FGameplayEventData *Event) {
        const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (!Hit || !Hit->MassParticipant || Hit->MassTarget != Target.Id || !Hit->ActionSnapshot
            || Hit->SourceActivationId != Window->GetWindowActivationId()) return;
        ++Delivered;
        Action = Hit->ActionId;
        DeliveredTags = Event->TargetTags;
        AtImpact = Fixture.Read(Target.Entity);
    });
    const auto Before = Fixture.Read(Target.Entity);
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    auto *Skills = Fixture.Player->GetSkillComponent();
    const float Stamina = Vitals->GetCurrentStamina();
    Fixture.World->Tick(LEVELTICK_All, Window->WindupSeconds + .001f);
    Fixture.World->GetSubsystem<UMassSimulationSubsystem>()->ResumeSimulation();
    ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_SKILL_BEGIN).Remove(OnBegin);
    ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_DELIVERED).Remove(Listener);
    Test.TestEqual(TEXT("A listener for the damage family sees the chosen NPC before impact"), PreHits, 1);
    const auto After = Fixture.Read(Target.Entity);
    Test.TestEqual(TEXT("The damage event sees the paid hit"), AtImpact.Health.Value, After.Health.Value);
    const auto *Skill = Skills->GetSkillInSlot(0);
    const auto *Profile = Skill ? Skill->Actions.FindByPredicate([&](const auto &Row) { return Row.ActionId == Action; }) : nullptr;
    if (!Test.TestNotNull(TEXT("The delivered action belongs to the equipped skill"), Profile)) return false;
    // An equipped talent can add a different status later in the same event.
    for (const auto &Effect : After.Statuses) {
        if (Effect.Activation != Window->GetWindowActivationId() || Effect.Status != Profile->StatusType || Effect.bInhibited) continue;
        Test.TestTrue(TEXT("The damage event sees the skill's status on the target"),
            DeliveredTags.HasTagExact(Effect.GrantedState) && AtImpact.Statuses.ContainsByPredicate([&](const auto &Group) {
                return Group.Status == Effect.Status && Group.Activation == Effect.Activation && Group.Rolls == Effect.Rolls;
            }));
    }
    Interrupt = Window->BeginAbilityAction(Action);
    const auto Cancelled = Window->ApplyActionToRecipient(Window->GetWindowRecipient(), Interrupt);
    ASC->RemoveGameplayEventTagContainerDelegate(DamageEvents, BeforeHit);
    Test.TestTrue(TEXT("A pre-hit reaction that ends the action prevents its damage"),
        Interrupt.IsValid() && PreHits == 2 && !Cancelled.bAccepted && Fixture.Read(Target.Entity).Health.Value == After.Health.Value);
    const auto *Stored = FMythicGameplayEffectContext::ExtractEffectContext(Opening);
    if (!Test.TestTrue(TEXT("One paid cast exposes the wounded bandit only during its opening event"),
        Openings == 1 && bSelected && Stored && !Stored->MassParticipant && Window->IsWindowAuthority()
        && Vitals->GetCurrentStamina() < Stamina && Skills->GetCooldownRemaining(Skills->GetSkillInSlot(0)) > 0.f)) return false;
    Test.AddInfo(FString::Printf(TEXT("Equipped Winterbite %s on Mass %.2f -> %.2f, events %d, borrowed %d"),
        *Action.ToString(), Before.Health.Value, After.Health.Value, Delivered, Fixture.Living->FindHusk(Target.Entity) != nullptr));
    auto *Talent = LoadObject<UTalentDefinition>(nullptr,
        TEXT("/Game/Mythic/Itemization/Talents/Talent_SunderChant.Talent_SunderChant"));
    if (!Test.TestTrue(TEXT("The equipped talent has a shared rule"), Talent && Talent->HasSharedRules())) return false;
    auto *Item = MythicNpcPossessionTests::CreateGift(*Fixture.Game, *Fixture.Controller, GetTypeHash(Target.Id));
    if (!Test.TestNotNull(TEXT("Issue a wearable item"), Item)) return false;
    UTalentFragment *Source = nullptr;
    for (UItemFragment *Fragment : Item->GetFragmentsView()) {
        if (auto *Talents = Cast<UTalentFragment>(Fragment)) Source = Talents;
    }
    if (!Test.TestNotNull(TEXT("Equipment has a talent pool"), Source)) return false;
    auto &Rolls = Source->TalentRuntimeReplicatedData.RolledTalents;
    Rolls.Reset();
    FRandomStream Roll(GetTypeHash(Item->GetItemInstanceGuid()));
    Rolls.Emplace(*Talent, Roll);
    auto &Inventory = *Fixture.Player->GetEquipmentInventory();
    const int32 Slot = MythicNpcPossessionTests::FindSlot(Inventory, *Item, EMythicInventorySlotDomain::Equipment);
    if (!Test.TestTrue(TEXT("Equipping Sunder Chant listens without a GAS grant"),
            Slot != INDEX_NONE && Inventory.TryTransferToSlot(Item, Slot) && Source->CountListeners(*ASC) == 1
            && !ASC->GetActivatableAbilities().ContainsByPredicate(
                [Source](const auto &Spec) { return Spec.SourceObject.Get() == Source; }))) return false;
    Window->EndAbilityWindow(EMythicAbilityWindowEnd::Completed);
    ASC->CancelAllAbilities();
    if (!Test.TestEqual(TEXT("Cancelling active skills leaves the worn talent listening"), Source->CountListeners(*ASC), 1)) return false;
    const int32 Pack = MythicNpcPossessionTests::FindSlot(Inventory, *Item, EMythicInventorySlotDomain::Carried);
    if (!Test.TestTrue(TEXT("Stowing the gear stops Sunder Chant"),
            Pack != INDEX_NONE && Inventory.TryTransferToSlot(Item, Pack) && Source->CountListeners(*ASC) == 0)) return false;
    if (!Test.TestTrue(TEXT("Sunder Chant stays on the stowed item"), Rolls.Num() == 1 && Rolls[0].TalentDef.Get() == Talent)) return false;
    const auto &Grant = Rolls[0];
    if (!Test.TestTrue(TEXT("Sunder Chant sees the same Mass target once at the end of the skill"),
        Grant.Progress.Num() == 1 && Grant.Progress[0].Event == GAS_EVENT_SKILL_END && Grant.Progress[0].Count == 1)) return false;
    return Test.TestTrue(TEXT("The equipped Blueprint spends one cold hit on the same Mass row"),
        Action == TEXT("BiteSlow") && Delivered == 1 && After.Health.Value < Before.Health.Value
            && !Fixture.Living->FindHusk(Target.Entity));
}

bool ExerciseMassAreaSkill(FAutomationTestBase &Test, FMythicPoolTestWorld &Fixture, const FMythicStrikeTarget &Near,
        const FMythicStrikeTarget &Far) {
    IndexSkillTargets(Fixture);

    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!ASC || !Poison) return false;
    const auto Handle = ASC->GiveAbility(FGameplayAbilitySpec(UMythicGA_Skill::StaticClass(), 1));
    const auto *Granted = ASC->FindAbilitySpecFromHandle(Handle);
    auto *Skill = Granted ? Cast<UMythicGA_Skill>(Granted->GetPrimaryInstance()) : nullptr;
    if (!Skill) return false;
    Skill->Damage = MythicWeaponDamage::MakeDamageContainer();
    Skill->Shape.Shape = EMythicSkillShape::Sphere;
    Skill->Shape.Radius = 500.f;
    Skill->Shape.MaxTargets = 0;
    Skill->StatusToApply = Poison->StatusType;
    Skill->StatusChance = 1.f;
    Fixture.Pawn->SetActorLocation(FVector(-150, 0, 65));
    const auto Caster = UMythicCombatRelationshipLibrary::ResolveEntityId(Fixture.Pawn);
    TArray<FMythicEntityId> Order;
    TArray<MythicCombat::FHitRollKey> Keys;
    auto &Events = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED);
    const auto Listener = Events.AddLambda([&](const FGameplayEventData *Event) {
        const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (!Hit || !Hit->MassParticipant || Hit->DamageOrigin != GAS_HIT_SKILL) return;
        Order.Add(Hit->MassTarget);
        Keys.Add(Hit->HitRolls);
    });
    const auto BeforeNear = Fixture.Read(Near.Entity);
    const auto BeforeFar = Fixture.Read(Far.Entity);
    const bool bActivated = ASC->TryActivateAbility(Handle);
    Events.Remove(Listener);
    ASC->ClearAbility(Handle);
    Test.AddInfo(FString::Printf(TEXT("Mass skill recipients %d, occupied slots %d"), Order.Num(), Fixture.Living->NumActiveHusks()));
    if (!Test.TestTrue(TEXT("The area skill activated"), bActivated)
        || !Test.TestTrue(TEXT("Both targets confirm once, nearest first"), Order.Num() == 2 && Order[0] == Near.Id && Order[1] == Far.Id)
        || !Test.TestTrue(TEXT("Each contact has a distinct roll"), Keys[0].IsValid() && Keys[1].IsValid() && Keys[0] != Keys[1])) return false;
    const auto Paid = [&](const FMythicStrikeTarget &Target, const FMythicCondition &Before, int32 Index) {
        const auto After = Fixture.Read(Target.Entity);
        const auto *Group = After.Statuses.FindByPredicate([&](const auto &Row) {
            return Row.Status == Poison->StatusType && Row.Source == Caster;
        });
        Test.AddInfo(FString::Printf(TEXT("Mass skill target %d health %.2f -> %.2f, poison %d, borrowed %d"), Index,
            Before.Health.Value, After.Health.Value, Group ? Group->Stacks : 0, Fixture.Living->FindHusk(Target.Entity) != nullptr));
        return Test.TestTrue(TEXT("The NPC took damage without a borrowed actor"),
                After.Health.Value < Before.Health.Value && !Fixture.Living->FindHusk(Target.Entity))
            && Test.TestTrue(TEXT("The follow-up status belongs to this hit"), Group && Group->Rolls == Keys[Index]);
    };
    return Paid(Near, BeforeNear, 0) && Paid(Far, BeforeFar, 1);
}

bool EquipResidentWeapon(FMassCombatWorld &Fixture, const FMythicStrikeTarget &Bandit, const FMythicCreateItemRequest &Request) {
    auto *Registry = Fixture.Living->GetPersistentNPCRegistry();
    const auto *Resident = Registry->FindNpcInventory(Bandit.Id);
    const auto *Profile = UMythicLootSettings::Get().NpcInventory.Get();
    if (!Profile || !Resident || !Resident->Gear || !Registry->FlushEquipment(Bandit.Id)) return false;
    const auto Result = Fixture.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
    if (!Result.IsSuccess()) return false;
    TArray<FMythicInventorySlotEntry> Layout;
    FMythicInventorySlotEntry::VisitProfile(*Profile, [&](const auto &Slot) { Layout.Add(Slot); });
    FSerializedInventoryData Data;
    TArray<FMythicInventoryRestoreSlot> Staged;
    if (!Data.ReadResident(Resident->InventorySnapshot, Bandit.Id) || !Data.StageItems(Layout, *Registry, Staged)) return false;
    bool bEquipped = false;
    for (const auto &Row : Staged) {
        auto &Slot = Layout[Row.TargetIndex];
        auto *Item = Row.Item.Get();
        if (Item && Item->GetItemInstanceGuid() == Resident->Gear->WeaponId) {
            Item = Result.Item.Get();
            if (!Slot.AcceptsType(*Item)) return false;
            bEquipped = true;
        }
        Slot.SlottedItemInstance = Item;
    }
    TArray<uint8> Snapshot;
    return bEquipped && Data.WriteResident(Layout, Bandit.Id, Snapshot)
        && Registry->StoreResidentInventory(Bandit.Id, MoveTemp(Snapshot))
        && Fixture.Living->MassCombat().CanReceive(*Fixture.Manager, Bandit)
        && Resident->Gear && Resident->Gear->WeaponId == Result.Item->GetItemInstanceGuid();
}

bool HasRecoveryRolls(const UMythicItemizationDataRegistrySubsystem &Data, const UMythicItemInstance &Weapon) {
    const auto *Fragment = Weapon.GetFragment<UAffixesFragment>();
    const auto *Hit = Data.FindStat(UMythicAttributeSet_Defense::GetLifePerHitAttribute());
    const auto *Kill = Data.FindStat(UMythicAttributeSet_Defense::GetLifePerKillAttribute());
    if (!Fragment || !Hit || !Kill) return false;
    bool bHit = false, bKill = false;
    for (const auto &Row : Fragment->GetAffixSnapshots().Items) {
        const auto *Def = Data.FindAffix(Row.Affix.AffixDefinition.GetPrimaryAssetId());
        if (!Def || Row.Affix.Magnitude <= 0.f) continue;
        const auto Target = Def->TargetStat.GetPrimaryAssetId();
        bHit |= Target == Hit->GetPrimaryAssetId();
        bKill |= Target == Kill->GetPrimaryAssetId();
    }
    return bHit && bKill;
}

bool ExerciseMassWeaponHit(FAutomationTestBase &Test, FMassCombatWorld &Fixture,
        const FMythicStrikeTarget &Hunter, const FMythicStrikeTarget &First, const FMythicCondition &Wounded) {
    if (!Fixture.SpawnWearer(Test)) return false;
    auto *Items = Fixture.Game->GetSubsystem<UItemizationSubsystem>();
    auto *Factory = Fixture.Game->GetSubsystem<UMythicItemFactorySubsystem>();
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    if (!Test.TestTrue(TEXT("The player can create items"), Items && Factory)) return false;
    FMythicCreateItemRequest Request;
    Request.OwningActor = Fixture.Controller;
    const auto *Data = Fixture.Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    if (!Data) return false;
    TArray<UItemDefinition *> Weapons;
    const auto Consider = [&](UItemDefinition *Definition) {
        if (Definition && Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)
            && UItemDefinition::GetFragment<UAttackFragment>(Definition)
            && UItemDefinition::GetFragment<UAffixesFragment>(Definition)) Weapons.AddUnique(Definition);
    };
    for (auto *Definition : Items->GetItemDefinitions()) Consider(Definition);
    for (const auto &Path : Fixture.Living->GetRoleCatalog().ItemAssets) Consider(Cast<UItemDefinition>(Path.ResolveObject()));
    Weapons.Sort([](const UItemDefinition &A, const UItemDefinition &B) { return A.GetPathName() < B.GetPathName(); });
    // Use the same roll for both owners, even when the catalog loads in a different order.
    Request.ServerSeed = 79;
    FMythicCreateItemResult Weapon;
    for (auto *Definition : Weapons) {
        Request.ItemDefinition = Definition;
        Weapon = Factory->CreateItemReady(Request);
        if (!Test.TestTrue(TEXT("The authority issues the weapon"), Weapon.IsSuccess())) return false;
        if (HasRecoveryRolls(*Data, *Weapon.Item)) break;
        Weapon.Item->Destroy();
        Weapon.Item = nullptr;
    }
    if (!Test.TestTrue(TEXT("The catalog supplies life on hit and kill"), Weapon.Item != nullptr)) return false;
    auto &Inventory = *Fixture.Player->GetEquipmentInventory();
    const int32 Slot = MythicNpcPossessionTests::FindSlot(Inventory, *Weapon.Item.Get(), EMythicInventorySlotDomain::Equipment);
    if (!Test.TestTrue(TEXT("The player equips the weapon"), Slot != INDEX_NONE && Inventory.TryTransferToSlot(Weapon.Item.Get(), Slot))) return false;
    const auto *Defense = ASC->GetSet<UMythicAttributeSet_Defense>();
    if (!Defense) return false;
    Fixture.PerHit = Defense->GetLifePerHit();
    Fixture.PerKill = Defense->GetLifePerKill();
    if (!Test.TestTrue(TEXT("The rolled weapon grants both recovery bonuses"), Fixture.PerHit > 0.f && Fixture.PerKill > 0.f)) return false;
    const auto *Attack = Weapon.Item->GetFragment<UAttackFragment>();
    const auto *Durability = Weapon.Item->GetFragment<UDurabilityFragment>();
    TArray<FName> Sections;
    TArray<const UMythicAnimNotify_SphereOverlap *> Samples;
    if (!Test.TestTrue(TEXT("The live weapon has an authored hit window"),
        Attack && Attack->GetRuntimeAttackSectionNames(Sections) && !Sections.IsEmpty()
        && Attack->GetRuntimeAuthorizedHitSamples(Sections[0], Samples) && !Samples.IsEmpty())) return false;
    for (const auto &Spec : ASC->GetActivatableAbilities()) {
        Test.TestNull(TEXT("The equipped weapon has no GAS attack to call"), Cast<UAttackFragment>(Spec.SourceObject.Get()));
    }
    FGameplayEventData Report;
    const auto Swing = [&](const FMythicStrikeTarget &Target, const FMythicCondition &Before) {
        const auto *Sample = Samples[0];
        FMythicCombatCapsule Bounds;
        if (!Sample || !Target.Resolve(*Fixture.World, Bounds)) return false;
        const auto Origin = Bounds.Center - Sample->HitboxLocationOffset;
        Fixture.Pawn->SetActorLocation(Origin);
        FMythicCombatQueryHit Hit;
        if (!FMythicCombatCapsule::IntersectSphere(Origin + Sample->HitboxLocationOffset, Sample->HitboxRadius,
            Bounds, Hit.ImpactPoint, Hit.ImpactNormal, Hit.Distance)) return false;
        FMythicSwingContacts Contacts;
        const FMythicSwingTarget Key{Target.Id};
        if (!Test.TestTrue(TEXT("A follow-through cannot spend another hit on the same identity"),
            Contacts.Accept(Key, Sample->MaxTargets, false) && !Contacts.Accept(Key, Sample->MaxTargets, false))) return false;

        int32 Delivered = 0;
        auto &Callbacks = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED);
        const auto Listener = Callbacks.AddLambda([&](const FGameplayEventData *Event) {
            const auto *Context = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
            if (Context && !Context->GetAbility() && Context->GetSourceObject() == Attack
                && Context->DamageOrigin == GAS_HIT_DIRECTWEAPON && Context->MassParticipant && Context->MassParticipant->Entity == Target.Entity
                && Context->MassTarget == Target.Id && Context->HitRolls.IsValid()
                && Context->HitRolls == Context->SourceRolls && Context->ResolvedDamage.bAccepted) {
                ++Delivered;
                Report = *Event;
            }
        });
        const int32 Fresh = Durability ? Durability->GetCurrentDurability() : 0;
        const FMythicMassContact Contact{Target, Hit.ToHitResult(Origin)};
        bool bWearPaid = false;
        const bool Accepted = MythicWeaponDamage::ApplyHits(*Attack, *ASC, *Attack, {}, MakeArrayView(&Contact, 1), bWearPaid);
        ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).Remove(Listener);
        if (!Test.TestTrue(TEXT("The equipped item pays for a swing without a granted ability"), Accepted && bWearPaid)) return false;
        const auto Paid = Fixture.Read(Target.Entity);
        const int32 Wear = Durability ? Fresh - Durability->GetCurrentDurability() : 0;
        Test.AddInfo(FString::Printf(TEXT("Mass weapon %s health %.2f -> %.2f shield %.2f -> %.2f events %d wear %d durable %d"),
            *GetNameSafe(Weapon.Item->GetItemDefinition()), Before.IsSet() ? Before.Health.Value : Paid.MaxHealth, Paid.Health.Value,
            Before.IsSet() ? Before.Shield.Value : Paid.MaxShield, Paid.Shield.Value,
            Delivered, Wear, Durability != nullptr));
        return Test.TestEqual(TEXT("Player receives one confirmed Mass hit"), Delivered, 1)
            && Test.TestTrue(TEXT("The weapon spends the target's shield or health"),
                Paid.Subject == Target.Id && (Paid.Shield.Value < (Before.IsSet() ? Before.Shield.Value : Paid.MaxShield)
                    || Paid.Health.Value < (Before.IsSet() ? Before.Health.Value : Paid.MaxHealth)))
            && (!Durability || Test.TestEqual(TEXT("The weapon pays once"), Wear,
                GetDefault<UMythicCombatSettings>()->WeaponWearPerHit));
    };
    auto *Life = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    if (!Life) return false;
    Life->ServerSetHealthFraction(.5f);
    const float BeforeHit = Life->GetHealth();
    if (!Swing(First, Wounded)) return false;
    Test.AddInfo(FString::Printf(TEXT("Player recovery %.3f, hit roll %.3f, kill roll %.3f"),
        Life->GetHealth() - BeforeHit, Fixture.PerHit, Fixture.PerKill));
    const float Recovered = Life->GetHealth();
    if (!Test.TestEqual(TEXT("One confirmed contact pays the player once"), Recovered, BeforeHit + Fixture.PerHit, UE_KINDA_SMALL_NUMBER)) return false;
    ASC->HandleGameplayEvent(Report.EventTag, &Report);
    if (!Test.TestEqual(TEXT("Replaying the delivery notice cannot heal twice"), Life->GetHealth(), Recovered, 0.f)
        || !ExerciseMassAreaSkill(Test, Fixture, Hunter, First)) return false;

    auto &Manager = *Fixture.Manager;
    auto &Living = *Fixture.Living;
    const auto Entity = Fixture.Create(MythicTestIdentity::BanditRole());
    Manager.AddTagToEntity(Entity, FMythicDebugNpcTag::StaticStruct());
    Fixture.Activate(Entity);
    const auto Before = Fixture.Read(Entity);
    const FMythicStrikeTarget Bandit{Entity, Before.Subject};
    auto *Registry = Living.GetPersistentNPCRegistry();
    if (!Test.TestTrue(TEXT("An armed resident can be hit directly"), Living.MassCombat().CanReceive(Manager, Bandit))) return false;
    if (!Test.TestTrue(TEXT("An independently issued weapon enters the bandit inventory"), EquipResidentWeapon(Fixture, Bandit, Request))) return false;
    const auto *Resident = Registry->FindNpcInventory(Bandit.Id);
    if (!Test.TestTrue(TEXT("The bandit equips its own inventory"), Resident && Resident->Gear
        && !Resident->InventorySnapshot.IsEmpty())) return false;
    const auto Rolls = Resident->Gear->Stats.Candidates;
    const auto Condition = Resident->Gear->Durability;
    const auto Original = Resident->InventorySnapshot;
    TArray<FGuid> Granted;
    for (const auto &Talent : Resident->Gear->Talents) Granted.Add(Talent.Item);
    Test.AddInfo(FString::Printf(TEXT("Mass resident %d rolls, %d talents, %d durable pieces, %d bytes"),
        Rolls.Num(), Granted.Num(), Condition.Num(), Original.Num()));
    if (!Swing(Bandit, Before)) return false;
    MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
    Resident = Registry->FindNpcInventory(Bandit.Id);
    if (!Test.TestTrue(TEXT("Leaving the area releases the combat data"), Resident && !Resident->Gear)) return false;
    Fixture.Activate(Entity);
    if (!Test.TestTrue(TEXT("Returning reads the saved equipment"), Living.MassCombat().CanReceive(Manager, Bandit))) return false;
    Resident = Registry->FindNpcInventory(Bandit.Id);
    if (!Resident || !Resident->Gear) return false;
    if (!Test.TestEqual(TEXT("All equipped talents return"), Resident->Gear->Talents.Num(), Granted.Num())) return false;
    for (int32 Index = 0; Index < Granted.Num(); ++Index) {
        const auto &Talent = Resident->Gear->Talents[Index];
        if (!Test.TestTrue(TEXT("The talent is still on the same item"), Talent.Item == Granted[Index] && Talent.Definition.IsValid())) return false;
    }
    for (const auto &Pair : Rolls) {
        const auto *Restored = Resident->Gear->Stats.Candidates.Find(Pair.Key);
        if (!Test.TestTrue(TEXT("A reloaded roll belongs to the same physical item"), Restored
            && Restored->SourceItemGuid == Pair.Value.SourceItemGuid && Restored->Magnitude == Pair.Value.Magnitude)) return false;
    }
    for (const auto &Part : Condition) {
        const auto *Restored = Resident->Gear->Durability.FindByPredicate([&](const auto &Other) { return Part.Item == Other.Item; });
        const int32 Wear = Part.bWeapon ? 0 : GetDefault<UMythicCombatSettings>()->ArmorWearPerHit;
        if (!Test.TestTrue(TEXT("Armor wear survives the handoff"), Restored && Restored->Remaining == Part.Remaining - Wear)) return false;
    }
    if (!Test.TestTrue(TEXT("The same items survive a reload without borrowing an actor"), !Living.FindHusk(Entity)
        && (!Condition.IsEmpty() || Original == Resident->InventorySnapshot))) return false;

    Fixture.First = First;
    return BeginEquippedSkill(Test, Fixture, Bandit);
}

UMythicRuneDefinition *SocketCombatRune(AMythicPlayerState &Player, FName Name) {
    auto *Runes = Player.GetRuneComponent();
    auto *Rune = FindRuneAbilityTestDefinition(Name);
    if (!Rune || !Runes) return nullptr;
    if (Rune->RequiredTag.IsValid()) Player.GetMythicAbilitySystemComponent()->AddLooseGameplayTag(Rune->RequiredTag);
    Runes->ServerEquipRune(0, Rune);
    return Runes->GetRuneInSlot(0) == Rune && Runes->GetActiveRune(0) ? Rune : nullptr;
}

UMythicItemInstance *EquipGuardWeapon(FAutomationTestBase &Test, FMythicPoolTestWorld &Fixture, FMythicCreateItemRequest &Request) {
    auto *Items = Fixture.Game->GetSubsystem<UItemizationSubsystem>();
    auto *Factory = Fixture.Game->GetSubsystem<UMythicItemFactorySubsystem>();
    if (!Test.TestTrue(TEXT("The player can create items"), Items && Factory)) return nullptr;
    Request.OwningActor = Fixture.Controller;
    for (auto *Definition : Items->GetItemDefinitions()) {
        if (Definition && UItemDefinition::GetFragment<UWeaponBlockFragment>(Definition)) {
            Request.ItemDefinition = Definition;
            break;
        }
    }
    if (!Test.TestTrue(TEXT("A shipped weapon can guard"), Request.ItemDefinition != nullptr)) return nullptr;
    const auto Result = Factory->CreateItemReady(Request);
    if (!Test.TestTrue(TEXT("The player receives the weapon"), Result.IsSuccess())) return nullptr;
    auto *Item = Result.Item.Get();
    auto &Inventory = *Fixture.Player->GetEquipmentInventory();
    const int32 Slot = MythicNpcPossessionTests::FindSlot(Inventory, *Item, EMythicInventorySlotDomain::Equipment);
    if (!Test.TestTrue(TEXT("The player equips it"), Slot != INDEX_NONE && Inventory.TryTransferToSlot(Item, Slot))) return nullptr;
    return Item;
}

bool ExerciseLandingRune(FAutomationTestBase &Test, FMythicPoolTestWorld &Fixture, bool bEquipped) {
    if (bEquipped) {
        FMythicCreateItemRequest Request;
        if (!EquipGuardWeapon(Test, Fixture, Request)) return false;
    }
    auto &Player = *Fixture.Player;
    const auto *Rune = SocketCombatRune(Player, TEXT("Rune_Ridgebreaker"));
    if (!Test.TestNotNull(TEXT("The character sockets the landing rune"), Rune)) return false;
    auto *Runes = Player.GetRuneComponent();
    float Metres, Radius, Stun;
    if (!Runes->GetRolledRuneValue(Rune, FGameplayTag::RequestGameplayTag(TEXT("Rune.Param.Ridgebreaker.MinFall")), Metres)
        || !Runes->GetRolledRuneValue(Rune, FGameplayTag::RequestGameplayTag(TEXT("Rune.Param.Ridgebreaker.Radius")), Radius)
        || !Runes->GetRolledRuneValue(Rune, FGameplayTag::RequestGameplayTag(TEXT("Rune.Param.Ridgebreaker.Stun")), Stun)) return false;

    auto &Living = *Fixture.Living;
    const auto Faction = MythicTestIdentity::CivicFaction(Living);
    auto *Standing = Player.GetFactionStanding();
    auto *Party = Fixture.World->GetSubsystem<UMythicPartySubsystem>();
    if (!Faction.IsValid() || !Party || !Standing) return false;
    Standing->SetStanding(Faction, Standing->GetHostileThreshold());
    auto &Body = *Fixture.Pawn;
    const auto Start = Body.GetActorLocation();
    const auto Offset = Body.GetActorForwardVector() * (Radius * 100.f * .5f);
    const auto AddGuard = [&](const FVector &Point) {
        const auto Row = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::GuardRole(), Faction, Point);
        if (Row.IsSet()) Fixture.Entities.Add(Row);
        return Row;
    };
    const auto Enemy = AddGuard(Start + Offset);
    const auto Friend = AddGuard(Start - Offset);
    if (!Enemy.IsSet() || !Friend.IsSet()) return false;
    auto &Manager = *Fixture.Manager;
    const auto IdOf = [&](FMassEntityHandle Row) { return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Row).GetEntityId(); };
    const FMythicStrikeTarget Target{Enemy, IdOf(Enemy)};
    const FMythicStrikeTarget Ally{Friend, IdOf(Friend)};
    if (!Party->AddCompanion(Player.GetCanonicalPlayerKey(), Ally.Id)) return false;
    auto &Combat = Living.MassCombat();
    MythicMassCombat::FEventTarget Before, Safe;
    if (!Test.TestTrue(TEXT("The guards start alive and in reach"), Combat.Describe(Manager, Target, Before)
        && Combat.Describe(Manager, Ally, Safe) && Before.HealthFraction > 0.f && Safe.HealthFraction > 0.f)) return false;
    IndexSkillTargets(Fixture);

    auto *ASC = Player.GetMythicAbilitySystemComponent();
    int32 Hits = 0;
    MythicCombat::FHitRollKey Roll;
    const auto Listener = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).AddLambda(
        [&](const FGameplayEventData *Event) {
            const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
            if (!Hit || Hit->DamageOrigin != GAS_HIT_RUNE || Hit->GetSourceObject() != Rune) return;
            ++Hits;
            if (Hit->MassTarget == Target.Id && Hit->GetBonusDamageMultiplier() > 1.f) Roll = Hit->HitRolls;
        });
    auto *Movement = Body.GetCharacterMovement();
    const auto Land = [&](float Height) {
        Movement->Velocity.Z = -FMath::Sqrt(2.f * FMath::Abs(Movement->GetGravityZ()) * (Height * 100.f));
        Body.Landed(FHitResult{});
    };
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    Land(Metres * .5f);
    Test.TestEqual(TEXT("A short drop cannot trigger the rune"), Hits, 0);
    Land(Metres + 1.f);
    ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_DELIVERED).Remove(Listener);
    const auto After = Fixture.Read(Enemy);
    MythicMassCombat::FEventTarget Struck, Protected;
    if (!Combat.Describe(Manager, Target, Struck) || !Combat.Describe(Manager, Ally, Protected)) return false;
    const auto *Control = After.Statuses.FindByPredicate([](const auto &Row) {
        return Row.GrantedState == GAS_DEBUFF_STUNNED;
    });
    const float Damage = ASC->GetNumericAttribute(UMythicAttributeSet_Offense::GetDamagePerHitAttribute());
    Test.AddInfo(FString::Printf(TEXT("Landing base %.2f, hits %d, enemy %.2f -> %.2f, companion %.2f -> %.2f, rolled stun %.3f, remaining %.3f"),
        Damage, Hits, Before.HealthFraction, Struck.HealthFraction, Safe.HealthFraction, Protected.HealthFraction, Stun,
        Control ? Control->Remaining : 0.));
    if (!Test.TestTrue(TEXT("Landing stuns the enemy for the wearer's roll"), Control && FMath::IsNearlyEqual(float(Control->Remaining), Stun))) return false;
    const bool bPaid = bEquipped || Damage > 0.f;
    return (bPaid
        ? Test.TestTrue(TEXT("The amplified landing hit reaches one enemy"), Hits == 1 && Roll.IsValid()
            && Control->Rolls == Roll && Struck.HealthFraction < Before.HealthFraction)
        : Test.TestTrue(TEXT("A stun without damage pays no on-hit rewards"), Hits == 0 && Struck.HealthFraction == Before.HealthFraction))
        && Test.TestTrue(TEXT("The companion inside the same radius is unharmed"),
            Protected.HealthFraction == Safe.HealthFraction && !Protected.Tags.HasTag(GAS_DEBUFF_STUNNED))
        && Test.TestTrue(TEXT("Neither guard borrowed an ability actor"), !Living.FindHusk(Enemy) && !Living.FindHusk(Friend));
}

bool ExerciseResidentStrike(FAutomationTestBase &Test, FMassCombatWorld &Fixture) {
    auto &Manager = *Fixture.Manager;
    auto &Living = *Fixture.Living;
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    const auto &Bandit = Fixture.Bandit;
    Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Bandit.Entity).Opponent = {};
    const auto &First = Fixture.First;
    const auto Entity = Bandit.Entity;
    auto *Registry = Living.GetPersistentNPCRegistry();
    const auto *Resident = Registry->FindNpcInventory(Bandit.Id);
    if (!Resident || !Resident->Gear) return false;

    const auto &Stats = Resident->Gear->Stats;
    TSet<FGuid> Winners;
    TMap<FGameplayAttribute, float> Equipped;
    if (!FMythicActionAffixSnapshot::SelectPermanent(Stats.Candidates, Winners) || !Stats.Compose(Winners, Equipped)) return false;
    const float PerHit = Equipped.FindRef(UMythicAttributeSet_Defense::GetLifePerHitAttribute());
    const float PerKill = Equipped.FindRef(UMythicAttributeSet_Defense::GetLifePerKillAttribute());
    if (!Test.TestTrue(TEXT("The bandit's full outfit includes both weapon rolls"),
            PerHit >= Fixture.PerHit && PerKill >= Fixture.PerKill)) return false;
    const auto *Blade = Resident->Gear->Weapon.Get();
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Brain = Fixture.World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto *View = Views ? Views->Find(Entity) : nullptr;
    TArray<FName> Variants;
    if (!Test.TestTrue(TEXT("The returning resident has an equipped weapon and an outfit"),
        Blade && Blade->GetRuntimeAttackSectionNames(Variants) && !Variants.IsEmpty() && View
        && !View->Frame.Outfit.Parts.IsEmpty() && Clock && Brain)) return false;
    Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).bEngaged = true;
    Views->Update(Manager);
    View = Views->Find(Entity);
    if (!View) return false;
    const auto Public = FMythicCombatPresentationProjectionRules::BuildAuthorityRequest(
        FMythicEntityPresentationView(Fixture.World, View->Frame.Instance), Fixture.Pawn, ASC, {});
    const auto Recorded = Fixture.Read(Entity);
    if (!Test.TestTrue(TEXT("focus shows the returning fighter's recorded pressure without borrowing an actor"),
        Public.AssessmentInputs.bAssessmentPermitted && Recorded.EffectivePressure > 0.f
        && Public.AssessmentInputs.SubjectEffectivePressure == Recorded.EffectivePressure && !Living.FindHusk(Entity))) return false;
    const auto Rival = Fixture.Create(MythicTestIdentity::GuardRole());
    Manager.AddTagToEntity(Rival, FMythicDebugNpcTag::StaticStruct());
    Fixture.Activate(Rival);
    const FMythicStrikeTarget Other{Rival, Fixture.Read(Rival).Subject};
    FMythicCombatCapsule Sender, Recipient;
    if (!Bandit.Resolve(*Fixture.World, Sender) || !Other.Resolve(*Fixture.World, Recipient)) return false;
    FVector Offset = FVector::ZeroVector;
    for (const auto SectionName : Variants) {
        const auto *Section = Blade->GetRuntimeSection(SectionName);
        if (!Section || Section->AuthorizedHitSamples.IsEmpty()) return false;
        const auto *Notify = Section->AuthorizedHitSamples[0].Notify.Get();
        if (!Notify) return false;
        Offset += Notify->HitboxLocationOffset;
    }
    auto &Pose = Manager.GetFragmentDataChecked<FTransformFragment>(Rival).GetMutableTransform();
    Pose.AddToTranslation(Sender.Center + Offset / Variants.Num() - Recipient.Center);
    IndexSkillTargets(Fixture);
    auto &Combat = Living.MassCombat();
    float CounterLoss = 0.f;
    const auto Strike = [&](const FMythicStrikeTarget &Opponent, bool bFatal = false) {
        // A defender's equipment can stun the attacker on any hit, including a killing blow.
        const auto HitState = Fixture.Read(Entity);
        double At = Clock->GetWorldTime();
        for (const auto &Status : HitState.Statuses) {
            if (!Status.bInhibited && (Status.Grants(GAS_DEBUFF_STUNNED) || Status.Grants(GAS_DEBUFF_FROZEN))) {
                At = FMath::Max(At, HitState.WrittenAt + Status.Remaining + FTimespan(1).GetTotalSeconds());
            }
        }
        if (At > Clock->GetWorldTime()) {
            Test.AddInfo(FString::Printf(TEXT("Waiting %.3f seconds for crowd control to end"), At - Clock->GetWorldTime()));
            Clock->Restore(At);
        }
        Combat.Advance(Manager, *Brain, At);
        const auto Before = Fixture.Read(Entity);
        const int32 Contacts = Opponent.Entity.IsSet() ? Fixture.Read(Opponent.Entity).StrikesTaken : 0;
        const auto *State = Views->Find(Entity);
        if (!State) return false;
        const uint32 Prior = State->Frame.Events.LatestSequence();
        if (!Test.TestTrue(TEXT("A resident may use its actual weapon"), Combat.CanStrike(Manager, Entity, Opponent))
            || !Test.TestTrue(TEXT("The bandit takes its melee turn"), Brain->RequestStrike(Bandit.Id, Opponent.Id,
                EMythicStrikeRole::Melee, {}) == EMythicEngagementAction::Strike)
            || !Test.TestTrue(TEXT("The equipped Mass attack starts"), Combat.Start(Manager, Entity, Opponent))) return false;
        if (Opponent.Entity.IsSet() && !Test.TestEqual(TEXT("No contact before the first sample"), Fixture.Read(Opponent.Entity).StrikesTaken, Contacts)) return false;
        const auto *SwingView = Views->Find(Entity);
        const auto *Event = SwingView ? SwingView->Frame.Events.Events.FindByPredicate([&](const auto &Entry) {
            return Entry.Sequence > Prior && Entry.Kind == EMythicMassRowEventKind::Swing;
        }) : nullptr;
        if (!Test.TestTrue(TEXT("The equipped swing duration is published for replication"), Event && Event->DurationSeconds > 0.f)) return false;
        Clock->Restore(Clock->GetWorldTime() + Event->DurationSeconds + .001);
        // This comparison needs a landed hit. Impact tests exercise the dodge roll separately.
        {
            TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
            Combat.Advance(Manager, *Brain, Clock->GetWorldTime());
        }
        const auto After = Fixture.Read(Entity);
        const float BeforeGain = FMythicStatusProjection(Before, After.WrittenAt - Before.WrittenAt).Health;
        // The counter lands before the original attacker receives life on hit.
        const float Restored = After.Health.Value - (BeforeGain - CounterLoss);
        const float Expected = PerHit + (bFatal ? PerKill : 0.f);
        Test.AddInfo(FString::Printf(TEXT("Mass recovery %.3f, expected %.3f, final death %d"), Restored, Expected, bFatal));
        return Test.TestEqual(TEXT("Only a confirmed death adds the kill bonus"), Restored, Expected, UE_KINDA_SMALL_NUMBER)
            && Test.TestTrue(TEXT("The Mass attack releases its turn"), !Brain->GetEngagements().Holds(Bandit.Id)
                && !Living.FindHusk(Entity));
    };
    if (!Strike(Other)) return false;
    const auto Result = Fixture.Read(Rival);
    Test.AddInfo(FString::Printf(TEXT("Mass weapon %s against resident %.2f/%.2f, contacts %d"),
        *GetNameSafe(Blade->AttackConfig.AttackMontage.Get()), Result.Health.Value, Result.MaxHealth, Result.StrikesTaken));
    if (!Test.TestTrue(TEXT("The axe hit the guard once"), Result.StrikesTaken == 1
        && Result.Health.Value < Result.MaxHealth && !Living.FindHusk(Rival))) return false;
    Manager.GetFragmentDataChecked<FMythicConditionFragment>(Rival).Values.Health.Value = 1.f;
    if (!Strike(Other, true) || !Test.TestTrue(TEXT("The second contact killed the guard"),
            Manager.DoesEntityHaveElement<FMythicDeadTag>(Rival))) return false;

    auto *Statuses = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Statuses ? Statuses->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!Poison) return false;
    const auto &Empty = FGameplayTagContainer::EmptyContainer;
    const auto Read = [](const FGameplayAttribute &, const FGameplayTagContainer &) { return 1.f; };
    constexpr float Duration = 5.f;
    const auto ApplyStatus = [&](const UMythicStatusEffectDefinition &Definition, const FMythicEntityId &Id, uint32 Index) {
        MythicMassCombat::FAttack Source{Id, FVector::ZeroVector, Empty, Empty, Empty, GAS_HIT_TALENT, Read};
        const MythicCombat::FHitRollKey Key{Id.GetAuthorityGuid(), Index};
        return UMythicStatusRegistry::ApplyFromMass(*Fixture.Pawn, Source, Definition.StatusType, Duration, Key, 0.f);
    };
    const auto Apply = [&](const FMythicEntityId &Id, uint32 Index) { return ApplyStatus(*Poison, Id, Index); };
    TArray<FMythicEntityId> Sources;
    const auto OnStatus = ASC->GenericGameplayEventCallbacks.FindOrAdd(TAG_Event_ApplyStatus).AddLambda(
        [&](const FGameplayEventData *Payload) {
            if (!Payload || !Payload->InstigatorTags.HasTagExact(Poison->StatusType)) return;
            FMythicTriggerParty Party;
            Party.ReadOther(*Payload);
            if (Party.Contact.MassEntity.IsSet() && !Party.Contact.Actor.IsValid()) Sources.Add(Party.Contact.EntityId);
        });
    const bool bStarted = Apply(Bandit.Id, 1);
    auto Choice = FMythicStatusGroupReservation::Reserve(ASC, {Poison});
    const bool bOther = Apply(First.Id, 1) && Choice && Choice->IsCurrent();
    const bool bApplied = bStarted && bOther && Apply(Bandit.Id, 2);
    ASC->GenericGameplayEventCallbacks.FindChecked(TAG_Event_ApplyStatus).Remove(OnStatus);
    if (!Test.TestTrue(TEXT("Another NPC's poison leaves the selected group removable"), bOther)
        || !Test.TestTrue(TEXT("Refreshing the selected group invalidates the old cleanse"), bApplied && !Choice->Consume().bRemoved)) return false;
    if (!Test.TestTrue(TEXT("Each player status event identifies the NPC that applied that stack"),
        bApplied && Sources == TArray<FMythicEntityId>{Bandit.Id, First.Id, Bandit.Id})) return false;
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer());
    const auto Store = FMythicVitalSchedule::ForStatus(*ASC);
    if (!Test.TestTrue(TEXT("Poison lives on the player's Mass generation without an active GAS effect"),
        Store && ASC->GetActiveEffects(Query).IsEmpty() && ASC->HasMatchingGameplayTag(Poison->GrantedStateTag))) return false;
    const auto ReadStatus = [&](const UMythicStatusEffectDefinition &Definition, const FMythicEntityId &Applier) {
        FMythicTimedStatus Match;
        Store->VisitStatuses(*ASC, [&](const FMythicTimedStatus &Status) {
            const auto &Spec = *Status.Spec.Data;
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
            if (!Context || Context->GetSourceObject() != &Definition || Context->StatusSource != Applier) return;
            Test.TestTrue(TEXT("A source has exactly one group with no borrowed component"),
                !Match.Handle.IsValid() && !Context->GetOriginalInstigatorAbilitySystemComponent()
                && Store->FindStack(*ASC, Spec).Data == Status.Spec.Data);
            Match = Status;
        });
        return Match;
    };
    const auto ReadPoison = [&](const FMythicEntityId &Id) { return ReadStatus(*Poison, Id); };
    const auto BanditPoison = ReadPoison(Bandit.Id);
    const auto OtherPoison = ReadPoison(First.Id);
    if (!Test.TestTrue(TEXT("Only the reapplying source adds a stack"),
        BanditPoison.Handle.IsValid() && OtherPoison.Handle.IsValid()
        && BanditPoison.Spec.Data->GetStackCount() == 2 && OtherPoison.Spec.Data->GetStackCount() == 1)) return false;
    if (!Test.TestTrue(TEXT("Cleansing one attacker leaves the other poison active"),
        Store->RemoveStatus(*ASC, BanditPoison.Handle) && !ReadPoison(Bandit.Id).Handle.IsValid()
        && ReadPoison(First.Id).Handle == OtherPoison.Handle && ASC->GetGameplayTagCount(Poison->GrantedStateTag) == 1)
        || !Apply(Bandit.Id, 3)) return false;
    const auto Fresh = ReadPoison(Bandit.Id);
    if (!Test.TestTrue(TEXT("Reapplying after a cleanse starts fresh and preserves the other attacker"),
        Fresh.Handle.IsValid() && Fresh.Handle != BanditPoison.Handle && Fresh.Spec.Data->GetStackCount() == 1
        && ReadPoison(First.Id).Handle == OtherPoison.Handle)) return false;

    TArray<FMythicStatusSpill> SavedGroups;
    if (!Statuses->CaptureGroups(*ASC, Clock->GetWorldTime(), SavedGroups)) return false;
    const auto *SavedPoison = SavedGroups.FindByPredicate([&](const auto &Row) {
        return Row.Status == Poison->StatusType && Row.Source == Bandit.Id;
    });
    if (!SavedPoison || !Store->RemoveStatus(*ASC, Fresh.Handle)
        || !Statuses->ResumeGroup(*ASC, *SavedPoison, SavedPoison->Remaining, SavedPoison->FirstPulse)) return false;
    const auto ResumedPoison = ReadPoison(Bandit.Id);
    if (!Test.TestTrue(TEXT("Resuming one NPC's poison keeps both clocks and cannot revive an old handle"),
        ResumedPoison.Handle.IsValid() && ResumedPoison.Handle != Fresh.Handle && !Store->RemoveStatus(*ASC, Fresh.Handle)
        && ResumedPoison.Phase.NextPulse == Fresh.Phase.NextPulse && ResumedPoison.Phase.Ends == Fresh.Phase.Ends
        && ReadPoison(First.Id).Handle == OtherPoison.Handle && ASC->GetActiveEffects(Query).IsEmpty())) return false;
    int32 Observed = 0;
    const auto Observer = ASC->OnGameplayEffectAppliedDelegateToSelf.AddLambda(
        [&](UAbilitySystemComponent *, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
            if (Spec.GetContext().GetSourceObject() == Poison) ++Observed;
        });
    const bool bObserved = Store->RemoveStatus(*ASC, ResumedPoison.Handle)
        && Statuses->ResumeGroup(*ASC, *SavedPoison, SavedPoison->Remaining, SavedPoison->FirstPulse);
    ASC->OnGameplayEffectAppliedDelegateToSelf.Remove(Observer);
    if (!Test.TestTrue(TEXT("A restore preserves an effect listener and leaves the other source on Mass"),
        bObserved && Observed == 1 && ASC->GetActiveEffects(Query).Num() == 1
        && ASC->GetGameplayTagCount(Poison->GrantedStateTag) == 2
        && !ReadPoison(Bandit.Id).Handle.IsValid() && ReadPoison(First.Id).Handle == OtherPoison.Handle)) return false;
    UMythicStatusRegistry::RemoveGrantedStatuses(*ASC, Poison->GrantedStateTag);
    if (!Test.TestTrue(TEXT("A single cleanse by tag releases both sources and the last tag"),
        !ASC->HasMatchingGameplayTag(Poison->GrantedStateTag) && ASC->GetActiveEffects(Query).IsEmpty()
        && !ReadPoison(First.Id).Handle.IsValid())) return false;

    const auto *Slow = Statuses->FindStatusByMeter(EMythicStatusMeter::Slow);
    const auto *Weaken = Statuses->FindStatusByMeter(EMythicStatusMeter::Weaken);
    const auto *Movement = Fixture.Pawn->GetCharacterMovement();
    if (!Slow || !Weaken || !Movement) return false;
    const auto Speed = Movement->MaxWalkSpeed;
    const auto CheckSpeed = [&] {
        FGameplayEffectQuery Active;
        Active.EffectDefinition = Slow->EffectToApply;
        const float Factor = Statuses->GetControlReductionMultiplier(ASC, Slow->GrantedStateTag, 0.f);
        return Test.TestTrue(TEXT("Walking speed follows the remaining Slow groups without an engine effect"),
            ASC->GetActiveEffects(Active).IsEmpty() && FMath::IsNearlyEqual(Movement->MaxWalkSpeed, Speed * Factor, UE_KINDA_SMALL_NUMBER));
    };
    if (!ApplyStatus(*Slow, Bandit.Id, 4) || !CheckSpeed()) return false;
    const auto OneSlow = Movement->MaxWalkSpeed;
    if (!ApplyStatus(*Slow, First.Id, 2) || !CheckSpeed()) return false;
    const auto BothSlow = Movement->MaxWalkSpeed;
    if (!ApplyStatus(*Slow, First.Id, 3) || !CheckSpeed()) return false;
    const auto Slowed = ReadStatus(*Slow, First.Id);
    if (!Test.TestTrue(TEXT("The second attacker slows the player independently and can refresh its own group"),
            Slowed.Handle.IsValid() && Slowed.Spec.Data->GetStackCount() == 2 && OneSlow < Speed && BothSlow < OneSlow)
        || !Store->RemoveStatus(*ASC, Slowed.Handle) || !CheckSpeed()
        || !Test.TestEqual(TEXT("Cleansing one attacker preserves the first Slow"), Movement->MaxWalkSpeed, OneSlow)) return false;
    UMythicTagComponent::Set(*ASC, GAS_STATE_DOWNED, true);
    Statuses->RemoveGrantedStatuses(*ASC, Slow->GrantedStateTag);
    UMythicTagComponent::Set(*ASC, GAS_STATE_DOWNED, false);
    if (!CheckSpeed() || !Test.TestEqual(TEXT("A Slow that ends while the player is down does not outlast it"), Movement->MaxWalkSpeed, Speed)) return false;

    if (!ApplyStatus(*Weaken, Bandit.Id, 5)) return false;
    const auto OneWeak = ReadStatus(*Weaken, Bandit.Id);
    if (!ApplyStatus(*Weaken, First.Id, 4)) return false;
    const auto BothWeak = ReadStatus(*Weaken, First.Id);
    if (!Test.TestTrue(TEXT("Target-wide control keeps one group and remembers the latest attacker"),
        BothWeak.Handle.IsValid() && BothWeak.Handle == OneWeak.Handle && BothWeak.Spec.Data->GetStackCount() == 2
        && ASC->GetGameplayTagCount(Weaken->GrantedStateTag) == 1 && Store->RemoveStatus(*ASC, BothWeak.Handle)
        && !ASC->HasMatchingGameplayTag(Weaken->GrantedStateTag))) return false;

    auto *Presentation = Fixture.Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    if (!Presentation || !Life) return false;
    const FMythicEntityInstanceHandle PlayerInstance(Presentation->GetPresentationInstance(), Presentation);
    const FMythicStrikeTarget PlayerTarget(PlayerInstance);
    FMythicCombatCapsule Bounds;
    if (!Test.TestTrue(TEXT("The player has a live combat target"), PlayerTarget.Resolve(*Fixture.World, Bounds))) return false;
    Fixture.Pawn->AddActorWorldOffset(Sender.Center + Offset / Variants.Num() - Bounds.Center);
    const float Health = Life->GetHealth();
    int32 Received = 0;
    FGameplayEffectContextHandle Receipt;
    auto &Events = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED);
    const auto Listener = Events.AddLambda([&](const FGameplayEventData *Event) {
        if (!Event) return;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        if (Context && Context->StatusSource == Bandit.Id && Context->MassTarget == Bandit.Id
            && Context->MassParticipant && Context->MassParticipant->Entity == Entity && Context->HitRolls.IsValid()
            && !Context->GetOriginalInstigatorAbilitySystemComponent()) {
            Test.TestTrue(TEXT("The hit keeps its authored weapon and attack tags for reactions"),
                Context->MassSource && Event->InstigatorTags.HasAllExact(Context->MassSource->Weapon)
                && Event->InstigatorTags.HasAllExact(Context->ActionFacets)
                && Event->OptionalObject == MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject());
            ++Received;
            Receipt = Event->ContextHandle;
        }
    });
    const bool bResolved = Strike(PlayerTarget);
    ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_RECEIVED).Remove(Listener);
    const auto *After = FMythicGameplayEffectContext::ExtractEffectContext(Receipt);
    Test.AddInfo(FString::Printf(TEXT("Mass weapon against player %.2f -> %.2f, events %d, source actor %d"),
        Health, Life->GetHealth(), Received, Living.FindHusk(Entity) != nullptr));
    if (!bResolved || !Test.TestTrue(TEXT("The player received a hit from the same resident"),
        Received == 1 && After && !After->MassParticipant && !After->MassSource && After->StatusSource == Bandit.Id
        && (Life->GetHealth() < Health || After->ResolvedDamage.ShieldAbsorbed > 0.f))) return false;

    Life->ServerSetHealthFraction(1.f);
    ASC->AddLooseGameplayTag(GAS_BUFF_FORTIFY);
    const auto *Counter = SocketCombatRune(*Fixture.Player, TEXT("Rune_Riposte"));
    if (!Test.TestNotNull(TEXT("The character sockets a counterattack"), Counter)) return false;
    auto *Runes = Fixture.Player->GetRuneComponent();
    const auto State = [&] { return Runes->GetRuneHudState(0); };
    if (!Test.TestTrue(TEXT("The new rune sees Fortify already held"), State() == EMythicRuneHudState::Active)) return false;
    ASC->AddLooseGameplayTag(GAS_BUFF_FORTIFY);
    ASC->RemoveLooseGameplayTag(GAS_BUFF_FORTIFY);
    Test.TestTrue(TEXT("One remaining source keeps the guard"), State() == EMythicRuneHudState::Active);
    ASC->RemoveLooseGameplayTag(GAS_BUFF_FORTIFY);
    Test.TestTrue(TEXT("The last source ends the guard"), State() == EMythicRuneHudState::Hidden);
    const float Guarded = Life->GetHealth();
    int32 Replies = 0;
    const auto Reply = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).AddLambda(
        [&](const FGameplayEventData *Event) {
            const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
            if (Hit && Hit->DamageOrigin == GAS_HIT_RUNE && Hit->GetSourceObject() == Counter && Hit->MassTarget == Bandit.Id
                && Hit->MassParticipant && Hit->MassParticipant->Entity == Entity && Hit->GetReactions().Num() == 1) {
                CounterLoss += Hit->ResolvedDamage.HealthLost;
                ++Replies;
            }
        });
    ASC->AddLooseGameplayTag(GAS_BUFF_FORTIFY);
    const bool bBlocked = Strike(PlayerTarget);
    ASC->RemoveLooseGameplayTag(GAS_BUFF_FORTIFY);
    ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_DELIVERED).Remove(Reply);
    Runes->ServerUnequipRune(0);
    Test.AddInfo(FString::Printf(TEXT("Riposte responses %d, counter loss %.2f, player %.2f -> %.2f"), Replies, CounterLoss, Guarded, Life->GetHealth()));
    if (!Test.TestTrue(TEXT("The parry protects the wearer and hits the same Mass attacker once"),
        bBlocked && Replies == 1 && CounterLoss > 0.f && Guarded == Life->GetHealth() && !Living.FindHusk(Entity))) return false;
    CounterLoss = 0.f;

    Life->ServerSetHealthFraction(1.f / Life->GetMaxHealth());
    if (!Strike(PlayerTarget)) return false;
    if (!Test.TestTrue(TEXT("A downed player remembers the same attacker without an actor"),
        Life->IsDowned() && Life->GetLifeState().DownedBy == Bandit.Id)) return false;

    const auto Guard = Fixture.Create(MythicTestIdentity::GuardRole());
    Manager.AddTagToEntity(Guard, FMythicDebugNpcTag::StaticStruct());
    Fixture.Activate(Guard);
    const FMythicStrikeTarget Victim{Guard, Fixture.Read(Guard).Subject};
    MythicMassCombat::FAttack Source{Bandit.Id, Sender.Center, Empty, Empty, Empty, GAS_HIT_TALENT, Read};
    const auto Inflict = [&](const UMythicStatusEffectDefinition &Definition) {
        const auto Key = Combat.Reserve(Manager, Bandit.Id, Victim);
        return Combat.ApplyStatus(Manager, Source, Victim, Definition.StatusType, Duration, Key, 0.f);
    };
    if (!Test.TestTrue(TEXT("The bandit poisons a second guard"), Inflict(*Poison))) return false;
    const auto &Granted = Poison->EffectToApply.GetDefaultObject()->GetGrantedTags();
    MythicMassCombat::FEventTarget Current;
    FGameplayTagContainer States;
    if (!Test.TestTrue(TEXT("Combat and the living world see all poison tags"),
            Combat.Describe(Manager, Victim, Current) && Current.Tags.HasAllExact(Granted)
            && Living.ReadBodyStates(Guard, Victim.Id, States) && States == Granted)) return false;
    bool bReacted = false;
    for (const auto *Next : Statuses->GetAllStatuses()) {
        const auto *Reaction = Next->SelectReaction(Current.Tags);
        if (!Reaction || !Reaction->bConsumeExistingStatus || !Reaction->bSuppressStatusApplication
            || !Granted.HasTag(Reaction->RequiredTargetTag)) continue;
        if (!Test.TestTrue(TEXT("The authored reaction consumes poison and replaces the incoming status"),
                Inflict(*Next) && Living.ReadBodyStates(Guard, Victim.Id, States) && States.IsEmpty()
                && Combat.Describe(Manager, Victim, Current) && !Current.Tags.HasAnyExact(Granted))) return false;
        bReacted = true;
        break;
    }
    if (!Test.TestTrue(TEXT("A fresh poison can land after the reaction"), bReacted && Inflict(*Poison))) return false;
    Manager.GetFragmentDataChecked<FMythicConditionFragment>(Guard).Values.Health.Value = 1.f;
    const auto Deadline = Fixture.Read(Guard).LethalDeadline();
    if (!Test.TestTrue(TEXT("Poison can finish the guard"), Deadline.IsSet())) return false;

    MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
    if (Manager.DoesEntityHaveElement<FTransformFragment>(Entity)) Manager.RemoveFragmentFromEntity(Entity, FTransformFragment::StaticStruct());
    const auto Before = Fixture.Read(Entity);
    Clock->Restore(Deadline.GetValue() + .001);
    Combat.Advance(Manager, *Brain, Clock->GetWorldTime());
    if (!Test.TestTrue(TEXT("The poison killed the second guard"), Manager.DoesEntityHaveElement<FMythicDeadTag>(Guard))) return false;
    Combat.Advance(Manager, *Brain, Clock->GetWorldTime());
    const auto Rewarded = Fixture.Read(Entity);
    const float Restored = Rewarded.Health.Value - FMythicStatusProjection(Before, Rewarded.WrittenAt - Before.WrittenAt).Health;
    Test.AddInfo(FString::Printf(TEXT("Poison kill recovery %.3f, roll %.3f, borrowed %d"), Restored, PerKill,
        Living.FindHusk(Entity) != nullptr || Living.FindHusk(Guard) != nullptr));
    return Test.TestTrue(TEXT("The offscreen killer and guard stayed on Mass"), !Living.FindHusk(Entity)
            && !Living.FindHusk(Guard))
        && Test.TestEqual(TEXT("The delayed kill earns life once without another hit"), Restored, PerKill, UE_KINDA_SMALL_NUMBER);
}

bool ExerciseMassStrike(FAutomationTestBase &Test, FMassCombatWorld &Fixture) {
    UWorld &World = *Fixture.World;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    auto *Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Clock || !Brain || !Living.GetTerritoryGrid()) return false;

    const int32 Capacity = UMythicPopulationSettings::Get().HuskPool.HuskLimit(World.GetNetMode());
    for (int32 Index = 0; Index < Capacity; ++Index) {
        if (!Fixture.Host(Fixture.Create(MythicTestIdentity::GuardRole()), EMythicHuskDemand::Hit)) return false;
    }
    if (!Test.TestEqual(TEXT("Other identities occupy every GAS slot"), Living.NumActiveHusks(), Capacity)) return false;

    const auto &Relations = Living.GetKindRelations();
    const auto &Kinds = Living.GetKindDefinitions();
    const auto *Hunter = Kinds.FindByPredicate([&](const auto &Kind) {
        return Kind->Profile.Habitat == EMythicNpcHabitat::Wild && Kind->Body.Strike
            && Relations.Hunts(Relations.Find(Kind->Profile.KindTag));
    });
    if (!Test.TestTrue(TEXT("The catalog contains a wild hunter"), Hunter != nullptr)) return false;
    const auto From = Relations.Find((*Hunter)->Profile.KindTag);
    const auto *Prey = Kinds.FindByPredicate([&](const auto &Kind) {
        return Kind->Profile.Habitat == EMythicNpcHabitat::Wild
            && Relations.Get(From, Relations.Find(Kind->Profile.KindTag)).Predation > 0.f;
    });
    if (!Test.TestTrue(TEXT("The hunter has natural prey"), Prey != nullptr)) return false;
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    FMythicNpcSpawn Spawns[2];
    Request.Kind = (*Hunter)->Profile.KindTag;
    if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Spawns[0])) return false;
    Request.Kind = (*Prey)->Profile.KindTag;
    if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Spawns[1])) return false;
    const auto Pair = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(Spawns));
    if (Pair.Num() != UE_ARRAY_COUNT(Spawns)) return false;
    const auto Source = Pair[0];
    const auto Target = Pair[1];
    Fixture.Entities.Add(Source);
    Fixture.Entities.Add(Target);
    const MythicNpcSpawner::FAgentSite Sites[] = {{Source, FVector::ZeroVector}, {Target, FVector::ZeroVector}};
    MythicNpcSpawner::ActivateAgents(Manager, Living, MakeArrayView(Sites));
    const auto Id = Spawns[0].Identity.GetEntityId();
    const FMythicStrikeTarget Victim(Target, Spawns[1].Identity.GetEntityId());
    const auto &Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Source);
    FMythicCombatCapsule Bounds;
    if (!Victim.Resolve(World, Bounds)) return false;
    Manager.GetFragmentDataChecked<FTransformFragment>(Source).GetMutableTransform() = FTransform::Identity;
    Manager.GetFragmentDataChecked<FTransformFragment>(Target).GetMutableTransform().SetLocation(
        FVector::ForwardVector * (Bounds.Radius + Fight.Reach * .5));
    auto &Combat = Living.MassCombat();
    const double Start = Clock->GetWorldTime();
    Combat.Advance(Manager, *Brain, Start);
    if (!Test.TestTrue(TEXT("The hunt uses the Mass action"), Combat.CanStrike(Manager, Source, Victim))
        || !Test.TestTrue(TEXT("The hunter takes its normal attack turn"),
            Brain->RequestStrike(Id, Victim.Id, EMythicStrikeRole::Melee, {}) == EMythicEngagementAction::Strike)
        || !Test.TestTrue(TEXT("The hunter commits without borrowing a slot"), Combat.Start(Manager, Source, Victim))) return false;

    Clock->Restore(Start + (*Hunter)->Body.StrikeDuration() + GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds);
    Combat.Advance(Manager, *Brain, Clock->GetWorldTime());
    const auto Wounded = Fixture.Read(Target);
    Test.AddInfo(FString::Printf(TEXT("Mass combat %s -> %s health %.2f/%.2f shield %.2f/%.2f occupied slots %d/%d"),
        *(*Hunter)->Profile.KindTag.ToString(), *(*Prey)->Profile.KindTag.ToString(), Wounded.Health.Value, Wounded.MaxHealth,
        Wounded.Shield.Value, Wounded.MaxShield, Living.NumActiveHusks(), Capacity));
    return Test.TestTrue(TEXT("Health or shield spent belongs to the struck Mass identity"),
            Wounded.Subject == Victim.Id && Wounded.MaxHealth > 0.f
            && (Wounded.Health.Value < Wounded.MaxHealth || Wounded.Shield.Value < Wounded.MaxShield))
        && Test.TestTrue(TEXT("Recovery releases the attack turn"), !Brain->GetEngagements().Holds(Id, Victim.Id))
        && ExerciseMassWeaponHit(Test, Fixture, {Source, Id}, Victim, Wounded)
        && Test.TestTrue(TEXT("Neither side borrowed a slot"), !Living.FindHusk(Source) && !Living.FindHusk(Target)
            && Living.NumActiveHusks() == Capacity && Living.NumHusks() == Capacity);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassCombatTest, "Mythic.Combat.NpcStrike.MassCombat",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMassCombatTest::RunTest(const FString &) {
    const auto Fixture = MakeShared<FMassCombatWorld>();
    if (!Fixture->Open(*this)) return false;
    Fixture->World->BeginPlay();
    // The path processor retires every agent on this navigation-free map. A pause takes effect at frame end.
    Fixture->World->GetSubsystem<UMassSimulationSubsystem>()->PauseSimulation();
    Fixture->World->Tick(LEVELTICK_All, 0.f);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            TestTrue(TEXT("The Mass strike resolves with the GAS pool occupied"), ExerciseMassStrike(*this, *Fixture));
        });
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture] {
        if (!Fixture->CastWindow.IsValid()) return true;
        if (GFrameCounter == Fixture->Started) return false;
        if (!TestTrue(TEXT("Winterbite reaches the bandit after windup"), FinishEquippedSkill(*this, *Fixture))) return true;
        TestTrue(TEXT("The returning bandit fights without borrowing an actor"), ExerciseResidentStrike(*this, *Fixture));
        return true;
    }));
    return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMythicLandingRuneTest, "Mythic.Combat.NpcStrike.LandingRune",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FMythicLandingRuneTest::GetTests(TArray<FString> &Names, TArray<FString> &Commands) const {
    Names = {TEXT("Unarmed"), TEXT("Equipped")};
    Commands = Names;
}

bool FMythicLandingRuneTest::RunTest(const FString &Command) {
    const auto Fixture = MakeShared<FMythicPoolTestWorld>();
    if (!Fixture->Open(*this)) return false;
    Fixture->World->BeginPlay();
    Fixture->World->GetSubsystem<UMassSimulationSubsystem>()->PauseSimulation();
    Fixture->World->Tick(LEVELTICK_All, 0.f);
    const bool bEquipped = Command == TEXT("Equipped");
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, bEquipped, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            if (Fixture->SpawnWearer(*this)) TestTrue(TEXT("Landing resolves against the Mass population"), ExerciseLandingRune(*this, *Fixture, bEquipped));
        });
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassDefenseTest, "Mythic.Combat.WeaponDefense.EquippedGuard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMassDefenseTest::RunTest(const FString &) {
    const auto Fixture = MakeShared<FMassCombatWorld>();
    if (!Fixture->Open(*this)) return false;
    Fixture->World->BeginPlay();
    Fixture->World->GetSubsystem<UMassSimulationSubsystem>()->PauseSimulation();
    Fixture->World->Tick(LEVELTICK_All, 0.f);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            if (!Fixture->SpawnWearer(*this)) return;
            FMythicCreateItemRequest Request;
            auto *Item = EquipGuardWeapon(*this, *Fixture, Request);
            if (!Item) return;
            auto &Inventory = *Fixture->Player->GetEquipmentInventory();
            FGuid Id;
            const auto *Guard = Cast<UWeaponBlockFragment>(MythicWeaponAction::EquippedSecondary(&Inventory, Id));
            if (!TestTrue(TEXT("The secondary belongs to the equipped weapon"),
                Guard && Id == Item->GetItemInstanceGuid())) return;
            TestNull(TEXT("The weapon reads its guard from the definition"), Item->GetFragment<UWeaponBlockFragment>());
            auto &Living = *Fixture->Living;
            auto &Combat = Living.MassCombat();
            auto &Manager = *Fixture->Manager;
            const auto Entity = Fixture->Create(MythicTestIdentity::BanditRole());
            Manager.AddTagToEntity(Entity, FMythicDebugNpcTag::StaticStruct());
            Fixture->Activate(Entity);
            const FMythicStrikeTarget Npc{Entity, Fixture->Read(Entity).Subject};
            if (!TestTrue(TEXT("The NPC equips its own copy"), Combat.CanReceive(Manager, Npc)
                && EquipResidentWeapon(*Fixture, Npc, Request))) return;
            const auto *Resident = Living.GetPersistentNPCRegistry()->FindNpcInventory(Npc.Id);
            if (!TestTrue(TEXT("Separate rolls share the same guard definition"),
                Resident && Resident->Gear && Resident->Gear->WeaponId != Id && Resident->Gear->Defense.Get() == Guard)) return;
            auto &Player = *Fixture->Pawn;
            auto &System = *Fixture->Player->GetMythicAbilitySystemComponent();
            Player.ServerSetWeaponDefense(Resident->Gear->WeaponId);
            TestFalse(TEXT("A player cannot borrow the NPC weapon"), System.HasMatchingGameplayTag(GAS_STATE_GUARDING));
            Player.ServerSetWeaponDefense(Id);
            Combat.Defend(Manager, Npc, true);
            MythicMassCombat::FEventTarget Target;
            TestTrue(TEXT("Both defend with the same buffs and no borrowed actor"),
                Combat.HasAction(Entity) && Combat.Describe(Manager, Npc, Target) && !Living.FindHusk(Entity)
                && Target.Tags.HasTagExact(GAS_STATE_GUARDING) && Target.Tags.HasAllExact(Guard->GrantedTags)
                && System.HasMatchingGameplayTag(GAS_STATE_GUARDING) && System.HasAllMatchingGameplayTags(Guard->GrantedTags));
            Player.ServerSetWeaponDefense({});
            TestTrue(TEXT("Releasing one weapon leaves the other defending"),
                !System.HasMatchingGameplayTag(GAS_STATE_GUARDING) && Combat.HasAction(Entity));
            Player.ServerSetWeaponDefense(Id);
            const int32 Pack = MythicNpcPossessionTests::FindSlot(Inventory, *Item, EMythicInventorySlotDomain::Carried);
            TestTrue(TEXT("Putting the weapon away ends the hold"),
                System.HasMatchingGameplayTag(GAS_STATE_GUARDING) && Pack != INDEX_NONE && Inventory.TryTransferToSlot(Item, Pack)
                && !System.HasMatchingGameplayTag(GAS_STATE_GUARDING));
            Combat.Defend(Manager, Npc, false);
            TestTrue(TEXT("Leaving support releases the NPC guard"), !Combat.HasAction(Entity)
                && Combat.Describe(Manager, Npc, Target) && !Target.Tags.HasTagExact(GAS_STATE_GUARDING));
            Player.ServerSetWeaponDefense(Id);
            TestFalse(TEXT("A stale press cannot guard with the stowed weapon"), System.HasMatchingGameplayTag(GAS_STATE_GUARDING));
        });
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassExposureTest, "Mythic.Arch.Combat.Status.MassWorldExposure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMassExposureTest::RunTest(const FString &) {
    const auto Fixture = MakeShared<FMythicPoolTestWorld>();
    if (!Fixture->Open(*this)) return false;
    Fixture->World->BeginPlay();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Fixture->Game, [&] {
            auto &World = *Fixture->World;
            auto &Living = *Fixture->Living;
            auto &Manager = *Fixture->Manager;
            auto *Hazards = World.GetSubsystem<UMythicCorpseHazardSubsystem>();
            auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
            if (!TestTrue(TEXT("The authority owns world hazards"), Hazards && Clock) || !Fixture->SpawnWearer(*this)) return;
            const auto &Config = Hazards->GetConfig();
            Fixture->Pawn->SetActorLocation(FVector::ForwardVector * (Config.DiseaseRadius * .5f), false, nullptr, ETeleportType::TeleportPhysics);
            World.Tick(LEVELTICK_All, 0.f);
            auto *ASC = Fixture->Player->GetMythicAbilitySystemComponent();
            const auto Entity = Fixture->Create(MythicTestIdentity::BanditRole());
            Manager.AddTagToEntity(Entity, FMythicDebugNpcTag::StaticStruct());
            Fixture->Activate(Entity);
            IndexSkillTargets(*Fixture);
            const FMythicStrikeTarget Npc{Entity, Fixture->Read(Entity).Subject};
            auto *Strong = World.SpawnActor<AMythicCorpse>();
            auto *Weak = World.SpawnActor<AMythicCorpse>();
            const auto *Disease = Hazards->Disease.Get();
            if (!TestTrue(TEXT("Both sources registered with the live status library"), Strong && Weak && Disease)) return;
            FMythicCombatQueryFilter Filter;
            Filter.bRequireAbilityTarget = true;
            Filter.SourceActor = Strong;
            TArray<FMythicCombatQueryHit> Nearby;
            FMythicCombatQueryResolver::QuerySphere(World, Strong->GetActorLocation(), Config.DiseaseRadius, Filter, Nearby);
            const auto *Player = Nearby.FindByPredicate([&](const auto &Hit) { return Hit.Actor.Get() == Fixture->Pawn; });
            const auto *Bandit = Nearby.FindByPredicate([&](const auto &Hit) { return Hit.MassEntity == Entity; });
            if (!TestTrue(TEXT("The player's grid and collision hits share one pawn while the bandit stays in Mass"),
                    Nearby.Num() == 2 && Player && Player->Kind == EMythicCombatQueryHitKind::Actor
                    && Bandit && Bandit->Kind == EMythicCombatQueryHitKind::MassEntity)) return;
            Strong->SetDecompStage(EMythicDecompStage::Skeletal);
            Weak->SetDecompStage(Config.DiseaseStartStage);
            const auto Sample = [&](AMythicCorpse &Expected) {
                const auto Level = FMythicCorpseHazardRules::DiseaseSeverity(static_cast<int32>(Expected.GetDecompStage()), Config);
                Hazards->TickHazards();
                TArray<FMythicPlayerEffect> Held;
                if (const auto Effects = FMythicVitalSchedule::ForStatus(*ASC)) {
                    Effects->VisitEffects(*ASC, [&](const FMythicPlayerEffect &Effect) {
                        if (Effect.Definition == Disease->EffectToApply.GetDefaultObject()) Held.Add(Effect);
                    });
                }
                const auto *Active = Held.Num() == 1 && !CountEngineEffects(*ASC, Disease->EffectToApply) ? &Held[0] : nullptr;
                const auto Saved = Fixture->Read(Entity);
                AddInfo(FString::Printf(TEXT("Exposure severity %.2f, player %.2f, NPC groups %d, healing %.3f, actors %d"),
                    Level, Active ? Active->Level : 0.f, Saved.Statuses.Num(), Saved.Health.PerSecond, Living.NumHusks()));
                if (!TestTrue(TEXT("One player penalty from the strongest nearby source"), Active && Active->Level == Level
                    && Active->Context.GetEffectCauser() == &Expected)
                    || !TestEqual(TEXT("One Mass penalty in the overlapping fields"), Saved.Statuses.Num(), 1)) return false;
                const auto &Group = Saved.Statuses[0];
                return TestTrue(TEXT("The world owns one renewable status without a combat actor"), Group.bWorldSource
                    && !Group.Source.IsValid() && Group.Status == Disease->StatusType && Group.Level == Level
                    && Group.Stacks == 1 && Group.Remaining == Hazards->DiseaseDurationSeconds && Group.Rolls.IsValid()
                    && Living.NumHusks() == 0 && Living.MassCombat().CanReceive(Manager, Npc));
            };
            if (!Sample(*Strong)) return;
            const float StrongRate = Fixture->Read(Entity).Health.PerSecond;
            Strong->Destroy();
            if (!Sample(*Weak)) return;
            Weak->Destroy();
            const auto Saved = Fixture->Read(Entity);
            TestTrue(TEXT("Lower severity restores part of the NPC's healing rate"), Saved.Health.PerSecond > StrongRate);
            MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
            Fixture->Activate(Entity);
            MythicMassCombat::FEventTarget Snapshot;
            TestTrue(TEXT("The penalty follows the NPC across cells after the corpse is gone"),
                Living.MassCombat().Describe(Manager, Npc, Snapshot) && Snapshot.Tags.HasTagExact(Disease->GrantedStateTag));
            Clock->Restore(Saved.WrittenAt + Saved.Statuses[0].Remaining);
            TestTrue(TEXT("Expiry clears the penalty without an actor"),
                Living.MassCombat().Describe(Manager, Npc, Snapshot) && !Snapshot.Tags.HasTagExact(Disease->GrantedStateTag)
                && Living.NumHusks() == 0);
        });
    }));
    return true;
}

namespace {
using namespace UE::MassAbilities;

struct FNaturalStrikeStudy {
    FMythicPoolTestWorld &Fixture;
    const FMythicStrikeTarget Attacker;
    const float Reach;
    const float Windup;
    const float Recovery;
    const FVector Retreats[3] = {FVector::ForwardVector, FVector::UpVector, FVector::ZeroVector};

    FMassAbilityProgram Program;
    FActionRuntime Actions{Program};
    FActionRequest Request{};
    FModifierValue Values[1];

    bool Prepare(FText &Error) {
        const FMassAbilityParameter Parameters[]{{GAS_SETBYCALLER_RANGE, Reach}};
        FMassAbilityWorkspace Work;
        if (!Program.Compile(Parameters, {}, Error) || !Program.Initialize({Values, {}}, {}, Work)) return false;
        FMassAbilityActionSpec Attack;
        Attack.Duration.Fixed = Recovery;
        auto &Sample = Attack.Tasks.AddDefaulted_GetRef();
        Sample.Delay.Fixed = Windup;
        Sample.Event = GAS_HIT_NATURALATTACK;
        Sample.Magnitude.Value = GAS_SETBYCALLER_RANGE;
        const int32 Definition = Actions.Define(Attack, Error);
        if (Definition == INDEX_NONE) return false;
        Request.Source = MythicEffectStudy::Participant(Attacker.Entity);
        Request.Grant = Actions.Give(Request.Source, Definition);
        return true;
    }

    FVector Move(const FMythicStrikeTarget &Target, const FMythicCombatCapsule &Capsule, const FVector &Retreat) const {
        const FVector Near(Capsule.Radius + Reach * .5, 0., Capsule.HalfHeight);
        const FVector Center = Near + Retreat * (Capsule.HalfHeight + Reach);
        if (Target.Entity.IsSet()) {
            Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Target.Entity).GetMutableTransform().SetLocation(
                Center - FVector::UpVector * Capsule.HalfHeight);
        } else {
            Fixture.Pawn->SetActorLocation(Center);
        }
        return Center;
    }

    void StepAside() const {
        Fixture.Pawn->SetActorLocation(Fixture.Pawn->GetActorLocation() + FVector::ForwardVector * Reach);
    }

    bool Touches(const FMythicStrikeTarget &Target, float Distance, bool bImpact) const {
        FMythicCombatCapsule Origin, Bounds;
        auto &World = *Fixture.World;
        if (!Attacker.Resolve(World, Origin) || !Target.Resolve(World, Bounds)) return false;
        auto Frame = Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Attacker.Entity).GetTransform();
        Frame.SetLocation(Origin.Center);
        FMythicCombatQueryHit Contact;
        return FMythicStrikeTarget::NaturalContact(Frame, Bounds, Distance, Contact)
            && (!bImpact || FMythicCombatQueryResolver::HasLineOfSight(World, Origin.Center, Contact.ImpactPoint,
                                                                      nullptr, Target.GetActor()));
    }

    bool Sample(const FMythicStrikeTarget &Target, const FMythicCombatCapsule &Capsule, const FVector &Retreat, int32 &Hits) {
        Move(Target, Capsule, FVector::ZeroVector);
        const auto Begin = Actions.GetTime();
        const auto Impact = Begin + FTimespan::FromSeconds(Windup);
        const auto End = Begin + FTimespan::FromSeconds(Recovery);
        FActionHandle Cast;
        ++Request.Input;
        if (!Touches(Target, Reach, false) || Actions.Request(Request, {Values, {}}, {}, Cast) != EActionResult::Accepted) return false;
        FActionEvent Event;
        while (Actions.Poll(Impact - FTimespan(1), Event)) {
            if (Event.Stage == EActionStage::Signal) return false;
        }
        Move(Target, Capsule, Retreat);
        if (!Actions.Poll(End, Event) || Event.Stage != EActionStage::Signal || Event.Handle != Cast
            || Event.Source != Request.Source || Event.Target != Request.Target || Event.Tag != GAS_HIT_NATURALATTACK
            || Event.Time != Impact || Event.Magnitude != Reach) return false;
        Hits = int32(Touches(Target, Event.Magnitude, true));
        return Hits == int32(Retreat.IsZero()) && Actions.Poll(End, Event) && Event.Stage == EActionStage::Completed
            && Event.Time == End && Event.Handle == Cast && !Actions.Poll(End, Event) && !Actions.NumActive();
    }

    bool Project(const FMythicStrikeTarget &Target, TArray<int32> &Hits) {
        FMythicCombatCapsule Capsule;
        if (!Target.Resolve(*Fixture.World, Capsule)) return false;
        Request.Target = Target.Entity.IsSet() ? MythicEffectStudy::Participant(Target.Entity)
            : FParticipant{1, Target.Presentation.Instance.EmbodimentGeneration};
        for (const auto &Retreat : Retreats) {
            if (!Sample(Target, Capsule, Retreat, Hits.AddDefaulted_GetRef())) return false;
        }
        auto Stale = Target;
        if (Stale.Entity.IsSet()) ++Stale.Entity.SerialNumber;
        else ++Stale.Presentation.Instance.EmbodimentGeneration;
        if (Touches(Stale, Reach, true)) return false;

        ++Request.Input;
        FActionHandle Cancelled;
        if (Actions.Request(Request, {Values, {}}, {}, Cancelled) != EActionResult::Accepted
            || !Actions.Finish(Request.Source, Cancelled, true)) return false;
        const auto Through = Actions.GetTime() + FTimespan::FromSeconds(Recovery);
        FActionEvent Event;
        int32 Cancellations = 0;
        while (Actions.Poll(Through, Event)) {
            if (Event.Stage == EActionStage::Cancelled && Event.Handle == Cancelled) ++Cancellations;
            if (Event.Stage == EActionStage::Signal || Event.Stage == EActionStage::Completed) return false;
        }
        return Cancellations == 1 && Actions.NumActive() == 0;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNaturalContactTest, "Mythic.Combat.NpcStrike.NaturalContact",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNaturalContactTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *World = Fixture.World;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Brain = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Player = Fixture.Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
    if (!Clock || !Brain || !Player || !Living.GetTerritoryGrid()) return false;

    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    Request.Kind = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Cat"));
    FMythicNpcSpawn Hunter;
    if (!TestTrue(TEXT("the shipped small hunter can spawn"), MythicNpcSpawner::PrepareSpawn(Living, Request, Hunter))) return false;
    const auto Batch = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Hunter, 1));
    if (Batch.Num() != 1) return false;
    const auto Entity = Batch[0];
    Fixture.Entities.Add(Entity);
    const auto Guard = Fixture.Create(MythicTestIdentity::GuardRole());
    Manager.AddFragmentToEntity(Guard, FMythicSignificanceFragment::StaticStruct());
    const MythicNpcSpawner::FAgentSite Sites[] = {{Entity, FVector::ZeroVector}, {Guard, FVector::ZeroVector}};
    MythicNpcSpawner::ActivateAgents(Manager, Living, MakeArrayView(Sites));
    const auto Id = Hunter.Identity.GetEntityId();
    const auto &Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity);
    const auto *Kind = Living.FindKind(Request.Kind);
    if (!TestTrue(TEXT("the Mass row uses its authored strike"), Kind && Kind->Body.Strike && Fight.NaturalWindup > 0.f
        && Fight.NaturalWindup == Kind->Body.Windup && Fight.Reach > 0.f)) return false;
    const auto &Body = Kind->Body;
    const float Reach = Fight.Reach;
    const float Recovery = FMath::Max(Body.StrikeDuration(),
        Body.Windup + GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds);
    const FMythicStrikeTarget Attacker(Entity, Id);
    const FMythicEntityInstanceHandle Instance(Player->GetPresentationInstance(), Player);
    if (!Instance.IsValid()) return false;
    const FMythicStrikeTarget PlayerTarget(Instance);
    const FMythicStrikeTarget GuardTarget(Guard, Fixture.Read(Guard).Subject);
    FNaturalStrikeStudy Study{Fixture, Attacker, Reach, Fight.NaturalWindup, Recovery};
    FText Error;
    if (!Study.Prepare(Error)) {
        AddError(Error.ToString());
        return false;
    }
    TArray<int32> PlayerHits, GuardHits;
    if (!TestTrue(TEXT("Actorless strike samples the live player"), Study.Project(PlayerTarget, PlayerHits))) return false;
    Study.StepAside();
    if (!TestTrue(TEXT("The same action samples the live Mass target"), Study.Project(GuardTarget, GuardHits))
        || !TestEqual(TEXT("Windup and contact never claimed a husk"), Living.NumActiveHusks(), 0)) return false;

    auto *Husk = Living.ClaimHit(Entity, Id);
    if (!TestTrue(TEXT("a small agent has a natural attack"), Husk && Husk->GetProfile() && Husk->GetProfile()->Body.Strike)) return false;
    const auto *Grant = Husk->Abilities().FindAbilitySpecFromClass(UMythicNpcStrikeAbility::StaticClass());
    const auto *Strike = Grant ? Cast<UMythicNpcStrikeAbility>(Grant->GetPrimaryInstance()) : nullptr;
    if (!TestTrue(TEXT("Mass and GAS select the same attack"), Strike && Husk->GetProfile() == Kind)) return false;
    const FVector Start = Husk->GetActorLocation() + FVector::UpVector * Husk->GetCenterHeight();
    const auto Advance = [&](double Time) {
        Clock->Restore(Time);
        FWorldDelegates::OnWorldPreActorTick.Broadcast(World, LEVELTICK_All, 0.f);
    };
    const auto Exercise = [&](const FMythicStrikeTarget &Target, UAbilitySystemComponent &Receiver, TConstArrayView<int32> Expected) {
        FMythicCombatCapsule Capsule;
        if (!TestTrue(TEXT("the target has live body dimensions"), Target.Resolve(*World, Capsule))) return false;
        int32 Applied = 0;
        const auto Listener = Receiver.OnGameplayEffectAppliedDelegateToSelf.AddLambda(
            [&](UAbilitySystemComponent *Source, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
                if (!Spec.Def || Spec.Def->GetClass() != MythicWeaponDamage::GetApplicationEffectClass().Get()) return;
                const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
                TestTrue(TEXT("contact uses the hunter's natural damage"), Source == &Husk->Abilities() && Context
                    && Context->DamageOrigin == GAS_HIT_NATURALATTACK);
                ++Applied;
            });
        ON_SCOPE_EXIT { Receiver.OnGameplayEffectAppliedDelegateToSelf.Remove(Listener); };
        int32 Index = 0;
        for (const auto &Retreat : Study.Retreats) {
            const auto Near = Study.Move(Target, Capsule, FVector::ZeroVector);
            if (!TestTrue(TEXT("the legs are closer than the unreachable torso"),
                FVector::DistSquared(Start, Near) > FMath::Square(Reach))) return false;
            if (!TestTrue(TEXT("a reachable body permits windup"),
                Brain->RequestStrike(Id, Target.Id, EMythicStrikeRole::Melee, {}) == EMythicEngagementAction::Strike
                && Husk->TryStrike(Target) && Strike->IsActive())) return false;
            const double At = Clock->GetWorldTime();
            Advance(At + Body.Windup * .5);
            TestEqual(TEXT("no damage during anticipation"), Applied, 0);
            Study.Move(Target, Capsule, Retreat);
            Advance(At + Recovery);
            TestEqual(TEXT("Live GAS applies damage exactly on projected contacts"), Applied, Expected[Index++]);
            Applied = 0;
            TestFalse(TEXT("recovery releases the slot"), Strike->IsActive() || Brain->GetEngagements().Holds(Id));
        }
        return true;
    };
    auto *PlayerASC = Fixture.Player->GetMythicAbilitySystemComponent();
    if (!PlayerASC || !Exercise(PlayerTarget, *PlayerASC, PlayerHits)) return false;
    Study.StepAside();
    auto *Receiver = Living.ClaimHit(Guard, GuardTarget.Id);
    return TestNotNull(TEXT("the Mass target can receive effects"), Receiver) && Exercise(GuardTarget, Receiver->Abilities(), GuardHits);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOutcomeGearTest, "Mythic.GAS.MassExperiment.OutcomeGear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOutcomeGearTest::RunTest(const FString &) {
    using namespace UE::MassAbilities;
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    const auto Guard = Fixture.Create(MythicTestIdentity::GuardRole());
    Fixture.Activate(Guard);
    auto *Presentation = Fixture.Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!Registry || !Presentation || Registry->GetOnHit().IsEmpty()) return false;
    const FParticipant Player{1, Presentation->GetPresentationInstance().EmbodimentGeneration};
    const FParticipant Agent = MythicEffectStudy::Participant(Guard);
    const auto Procs = Registry->GetOnHit();

    FGameplayTagContainer Strikes;
    Strikes.AddTag(GAS_HIT_DIRECTWEAPON);
    Strikes.AddTag(GAS_HIT_NATURALATTACK);
    Strikes.AddTag(GAS_HIT_SKILL);
    auto *Gear = NewObject<UMassAbilitySet>();
    auto &FromAngle = Gear->Outcomes.AddDefaulted_GetRef();
    FromAngle.Owner = EMassOutcomeSide::Launch;
    FromAngle.Outcome = GAS_HIT_CRITICAL;
    FromAngle.Action = FGameplayTagQuery::MakeQuery_MatchAnyTags(Strikes);
    FromAngle.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
    auto *Ward = NewObject<UMassAbilitySet>();
    auto &Protect = Ward->Outcomes.AddDefaulted_GetRef();
    Protect.Owner = EMassOutcomeSide::Target;
    Protect.Outcome = GAS_HIT_CRITICAL;
    Protect.Decision = EMassOutcomeDecision::Prevent;
    auto *Rune = NewObject<UMassAbilitySet>();
    auto &AtRange = Rune->Outcomes.AddDefaulted_GetRef();
    AtRange.Outcome = Procs[0].Type;
    AtRange.Action = FromAngle.Action;
    const float Range = UMythicDecisionSettings::Get().SupportSpacing;
    AtRange.Tests.Add({GAS_MEASURE_IMPACT_DISTANCE, EMassMeasureComparison::AtLeast, {}, Range});
    const auto Divide = [](UMassAbilitySet &Set, const FMassAbilityOutcome &Required, FGameplayTag Lane) {
        auto &Rule = Set.Conversions.AddDefaulted_GetRef();
        Rule.From = GAS_SETBYCALLER_DAMAGE;
        Rule.To = Lane;
        Rule.Fraction.Fixed = .6f;
        Rule.Owner = Required.Owner;
        Rule.Action = FGameplayTagQuery::MakeQuery_MatchTag(Required.Outcome);
    };
    Divide(*Gear, FromAngle, GAS_DEBUFF_BURNING);
    Divide(*Rune, AtRange, GAS_DEBUFF_BLEEDING);
    auto *Trigger = NewObject<UMassAbilitySet>();
    auto &OnCritical = Trigger->Outcomes.AddDefaulted_GetRef();
    OnCritical.Outcome = Procs[0].Type;
    OnCritical.RequiresResults = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_CRITICAL);
    const FAbilitySetSource Slots[]{{FGuid(1, 0, 0, 0), Gear}, {FGuid(2, 0, 0, 0), Ward},
        {FGuid(3, 0, 0, 0), Rune}, {FGuid(4, 0, 0, 0), Trigger}};
    FText Error;
    auto Kit = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), Slots, Error);
    if (!Kit) {
        AddError(Error.ToString());
        return false;
    }

    TArray<FMythicHitIntent> Results;
    Results.SetNum(Procs.Num() + 1);
    TArray<float> Chances;
    Chances.Init(0.f, Results.Num());
    MythicCombat::FHitRollKey Key{Fixture.Player->GetPersistentEntityId().GetAuthorityGuid(), 0};
    const auto SoftCap = GetDefault<UMythicCombatSettings>()->ProbabilitySoftCap;
    const float Chance = MythicCombat::DiminishProbability(1.f, SoftCap);
    if (!Key.IsValid() || !(Chance > 0.f)) return false;
    while (MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::CriticalHit) > Chance) ++Key.HitIndex;
    FMassAbilityWorkspace Work;
    FMythicImpactRules Rules;
    FMassAbilityContext Event;
    const FVector Behind = -FVector::ForwardVector * Range;
    const FVector Front = -Behind;
    FHitResult Trace;
    const TMap<FGameplayTag, float> Damage{{GAS_SETBYCALLER_DAMAGE, 100.f}};
    FConversionResult Split;
    int32 Samples = 0;
    int32 Contested = 0;
    for (const auto Source : {Player, Agent}) {
        const FParticipant Target = Source == Player ? Agent : Player;
        const auto &Frame = Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Guard).GetTransform();
        FEventCapture Unarmed, Armed;
        bool bWearingGear = true;
        const auto Contact = [&](FVector From, bool bCritical, bool bStatus, const FHitResult *Hit = nullptr,
                                 const FEventCapture *Launch = nullptr) {
            const auto Body = Target == Player ? Fixture.Pawn->GetActorTransform() : Frame;
            const auto Origin = Body.GetLocation() + Body.TransformVectorNoScale(From);
            if (!Rules.Resolve(*Kit, {Source, Target, Event, Origin, Body, Hit, Launch}, {Key, Procs, Chances, SoftCap}, Results)) return false;
            ++Samples;
            for (int32 I = 0; I < Results.Num(); ++I) {
                if (Results[I].bEnabled != ((I == 0 && bCritical) || (I == 1 && bStatus))) return false;
            }
            if (!Kit->Convert({Source, Target, Rules.Settled, Rules.Measurements, Damage, {}, {}, Launch}, Split)) return false;
            const bool bBurn = bCritical && (Launch ? Launch == &Armed : bWearingGear);
            const int32 Claims = Split.Contributions().Num();
            if (Claims != int32(bBurn) + int32(bStatus)) return false;
            Contested += Claims == 2;
            const float Share = bBurn && bStatus ? 50.f : 60.f;
            const float Burn = bBurn ? Share : 0.f;
            const float Bleed = bStatus ? Share : 0.f;
            const auto &Amounts = Split.Amounts();
            return FMath::IsNearlyEqual(Amounts.FindRef(GAS_SETBYCALLER_DAMAGE), 100.f - Burn - Bleed, UE_KINDA_SMALL_NUMBER)
                && FMath::IsNearlyEqual(Amounts.FindRef(GAS_DEBUFF_BURNING), Burn, UE_KINDA_SMALL_NUMBER)
                && FMath::IsNearlyEqual(Amounts.FindRef(GAS_DEBUFF_BLEEDING), Bleed, UE_KINDA_SMALL_NUMBER);
        };
        if (!Kit->Capture(Source, {}, {}, Unarmed)) return false;
        const auto Item = Kit->Give(Source, Slots[0].Id, {}, Work);
        if (!Item.IsValid() || !Kit->Capture(Source, {}, {}, Armed)) return false;
        const auto Extra = Kit->Give(Source, Slots[2].Id, {}, Work);
        if (!Extra.IsValid()) return false;
        for (auto Tag : Strikes) {
            Event.Action.Reset();
            Event.Action.AddTag(Tag);
            if (!TestTrue(TEXT("One input, independently evaluated contacts"),
                Contact(Behind * 2., true, true) && Contact(Front * 2., false, true)
                && Contact(Behind * .5, true, false) && Contact(FVector::ZeroVector, false, false))) return false;
        }
        const auto Body = Target == Player ? Fixture.Pawn->GetActorTransform() : Frame;
        Trace.TraceStart = Body.GetLocation() + Body.TransformVectorNoScale(Behind * 2.);
        Trace.ImpactPoint = Body.GetLocation();
        if (!TestTrue(TEXT("The trace takes precedence over the current source location"), Contact(Front, true, true, &Trace))) return false;
        if (!TestTrue(TEXT("A later item cannot change the launch. A range rune still checks each contact"),
            Contact(Front, false, true, &Trace, &Unarmed) && Contact(Front, true, true, &Trace, &Armed))) return false;
        Chances[0] = 1.f;
        if (!Contact(Front, true, true, &Trace, &Unarmed) || Results[0].bOverridden) return false;
        if (!TestTrue(TEXT("The ordinary roll can still succeed from the front"),
            Contact(Front * 2., true, true) && !Results[0].bOverridden)) return false;
        const auto Defense = Kit->Give(Target, Slots[1].Id, {}, Work);
        if (!TestTrue(TEXT("Protection beats the guarantee and the successful roll until removed"),
            Defense.IsValid() && Contact(Behind * 2., false, true) && Results[0].bOverridden
            && Contact(Front, false, true, &Trace, &Armed)
            && Contact(Front * 2., false, true) && Kit->Revoke(Defense, Target, {}, Work)
            && Contact(Behind * 2., true, true))) return false;
        const auto Follow = Kit->Give(Source, Slots[3].Id, {}, Work);
        const auto Protection = Kit->Give(Target, Slots[1].Id, {}, Work);
        if (!TestTrue(TEXT("The same protection that cancels a successful roll suppresses its follow-up"),
            Follow.IsValid() && Protection.IsValid() && Contact(Behind * .5, false, false)
            && Kit->Revoke(Protection, Target, {}, Work)
            && Contact(Front * .5, true, true) && !Results[0].bOverridden && Results[1].bOverridden)) return false;
        Chances[0] = 0.f;
        if (!TestTrue(TEXT("A separate item can react to the launch rule even at close range"),
            Contact(Behind * .5, true, true, nullptr, &Armed)
            && Contact(Front * .5, false, false)
            && Kit->Revoke(Follow, Source, {}, Work) && Contact(Behind * .5, true, false))) return false;
        Event.Action.Reset();
        Event.Action.AddTag(GAS_HIT_PERIODIC);
        if (!Contact(Behind * 2., false, false) || Rules.Decisions.Num()) return false;
        Event.Action.Reset();
        Event.Action.AddTag(GAS_HIT_NATURALATTACK);
        if (!Kit->Revoke(Item, Source, {}, Work)) return false;
        bWearingGear = false;
        if (!Contact(Behind * 2., false, true) || Results[0].bOverridden || !Contact(Front, true, true, &Trace, &Armed)
            || !Kit->Revoke(Extra, Source, {}, Work) || !Contact(Behind * 2., false, false)
            || !Contact(Front, true, false, &Trace, &Armed)) return false;
        Chances[0] = 1.f;
        if (!TestTrue(TEXT("Removing the item restores the original roll from behind"),
            Contact(Behind * 2., true, false) && !Results[0].bOverridden && !Rules.Decisions.Num())) return false;
        Chances[0] = 0.f;
    }
    AddInfo(FString::Printf(TEXT("OutcomeGear contacts=%d results=%d contested=%d"), Samples, Results.Num(), Contested));
    return TestEqual(TEXT("Choosing outcomes never borrowed an Actor for the guard"), Fixture.Living->NumActiveHusks(), 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNPCCommittedVitalityTest,
    "Mythic.Combat.NPCCommittedVitality",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNPCCommittedVitalityTest::RunTest(const FString &Parameters) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Living = Fixture.Living;
    const auto Entity = Fixture.Create(MythicTestIdentity::GuardRole());
    Fixture.Activate(Entity);
    auto* NPC = Fixture.Host(Entity);
    if (!TestNotNull(TEXT("The guard can use GAS"), NPC)) return false;
    auto* ASC = NPC->GetAbilitySystemComponent();
    auto* Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* View = Views ? Views->Find(Entity) : nullptr;
    if (!TestTrue(TEXT("GAS and presentation belong to the same Mass entity"),
        ASC && View && View->Frame.Instance.IsValid() && Views->Resolve(View->Frame.Instance) == Entity
        && NPC->GetMassSource() == Entity && Living->FindHusk(Entity) == NPC
        && NPC->GetEntityId() == Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId())) return false;
    const auto Instance = View->Frame.Instance;

    const float MaximumHealth = ASC->GetNumericAttribute(
        UMythicAttributeSet_Life::GetMaxHealthAttribute());
    const float Health = ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth();
    const float Armor = ASC->GetNumericAttribute(
        UMythicAttributeSet_Defense::GetArmorAttribute());

    FGameplayEffectQuery Scaling;
    Scaling.EffectDefinition = UMythicGE_CombatScaling::StaticClass();
    const auto Handles = ASC->GetActiveEffects(Scaling);
    if (!TestEqual(TEXT("a guard receives exactly one combat scaling effect"), Handles.Num(), 1)) return false;
    const auto* Effect = ASC->GetActiveGameplayEffect(Handles[0]);
    if (!TestNotNull(TEXT("the scaling effect remains on the active body"), Effect)) return false;
    const float HealthScale = Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_HEALTH);
    TestTrue(TEXT("the guard has an attack and a positive scaling factor"), NPC->GetAttackClass() && HealthScale > 0.f);
    TestEqual(TEXT("the combat multiplier compounds with the 650 health derived from 500 and 10 Strength"),
              MaximumHealth, 650.f * HealthScale, 0.01f);
    TestTrue(TEXT("a new guard starts at its resolved maximum"),
             FMath::IsNearlyEqual(Health, MaximumHealth, 0.01f));
    TestTrue(TEXT("the same derivation layer resolves 10 Armor to 11.5"),
             FMath::IsNearlyEqual(Armor, 11.5f, 0.01f));
    TestTrue(TEXT("Only the public frame supplies the guard's body"),
        NPC->IsHidden() && !NPC->GetActorEnableCollision() && View->Frame.Vitality);
    TestTrue(TEXT("The server owns the guard's life"), NPC->HasAuthority()
        && NPC->Health().IsInitialized() && NPC->Health().GetEntityId() == NPC->GetEntityId());

    auto* Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto* Life = ASC->GetSet<UMythicAttributeSet_Life>();
    if (!Clock || !Life || Living->ClaimHit(Entity, NPC->GetEntityId()) != NPC) return false;
    Clock->SetPaused(true);
    const float Start = UMythicEntityPresentationComponent::DequantizePublicHealthFraction(View->Frame.Vitality / 2);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetHealthRegenRateAttribute(), MaximumHealth * Start);
    UMythicAttributeSet_Life::SeedHealth(*ASC, MaximumHealth * Start);
    const float Rate = Life->GetHealthSample().PerSecond;
    if (!TestTrue(TEXT("The wounded guard regenerates"), Rate > 0.f)) return false;
    const auto BeforeRecovery = View->Frame.Vitality;
    const auto Revision = View->VitalityRevision;
    const double Step = MaximumHealth * UMythicEntityPresentationComponent::DequantizePublicHealthFraction(1) / Rate;
    Clock->Restore(Clock->GetWorldTime() + Step, true);
    Living->ServiceHusks(*Fixture.Manager, Clock->GetWorldTime());
    View = Views->Find(Entity);
    if (!TestTrue(TEXT("The public frame follows health between writes"),
        View && View->Frame.Vitality > BeforeRecovery && View->VitalityRevision == Revision + 1
        && View->Frame.Vitality == UMythicEntityPresentationComponent::QuantizePublicHealthFraction(Life->GetHealth() / MaximumHealth))) return false;
    Living->ServiceHusks(*Fixture.Manager, Clock->GetWorldTime());
    View = Views->Find(Entity);
    TestTrue(TEXT("An unchanged health sample stays clean"), View && View->VitalityRevision == Revision + 1);

    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Source = Fixture.Host(Rival);
    if (!TestTrue(TEXT("a second Mass combatant commits"), Source && Source->GetMassSource() == Rival)) return false;
    auto *Attacker = Source->GetAbilitySystemComponent();
    const auto Hit = Attacker->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Attacker->MakeEffectContext());
    if (!TestTrue(TEXT("the authored attack resolves a real damage application"), Hit.IsValid())) return false;
    const float LastHit = GetDefault<UMythicCombatSettings>()->MinChipDamage;
    if (!TestTrue(TEXT("the strike floor leaves one lethal hit"), LastHit > 0.f && LastHit < Health)) return false;
    UMythicAttributeSet_Life::SeedHealth(*ASC, LastHit);
    Attacker->ApplyGameplayEffectSpecToTarget(*Hit.Data, ASC);
    TestTrue(TEXT("lethal damage publishes the dead state"),
             ASC->HasMatchingGameplayTag(GAS_STATE_DEAD));
    TestTrue(TEXT("lethal damage consumes all health"),
             FMath::IsNearlyZero(ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth()));
    TestFalse(TEXT("Death immediately retires the living nameplate identity"), Views->Resolve(Instance).IsSet());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPoolAbilityKeyTest, "Mythic.Population.Pool.KeyedByAbilities",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPoolAbilityKeyTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    const auto& Roles = MythicNpcSpawner::GetRoles();
    const FMythicNpcAssignment* Job = nullptr;
    for (const auto& Post : Roles.Assignments) {
        const auto* Role = Roles.Find(Post.Role);
        if (Role && Role->CanFight() && (!Job || GetAITierInt(Post.Tier) > GetAITierInt(Job->Tier))) Job = &Post;
    }
    if (!TestNotNull(TEXT("The catalog assigns an armed role"), Job)) return false;
    const auto CreateFighter = [&] {
        const auto Entity = Fixture.Create(Job->Role);
        auto& Identity = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::Edit(Identity).Assignment = Job->Assignment;
        return Entity;
    };
    const auto Fighter = CreateFighter();
    const auto Civilian = Fixture.Create(MythicTestIdentity::CivilianRole(), EMythicEntityIdentityProvenance::Encounter);
    const auto Other = CreateFighter();

    auto *Body = Fixture.Host(Fighter);
    if (!TestTrue(TEXT("The armed assignment commits through GAS"), Body && Body->GetAttackClass())) return false;
    auto *ASC = Body->GetAbilitySystemComponent();
    const auto AttackClass = Body->GetAttackClass();
    const auto *Attack = ASC->FindAbilitySpecFromClass(AttackClass);
    if (!TestTrue(TEXT("the attack has a real body-owned instance"), Attack && Attack->SourceObject.Get() == Body
            && Attack->GetPrimaryInstance())) return false;
    const auto Handle = Attack->Handle;
    const TWeakObjectPtr<UGameplayAbility> Instance = Attack->GetPrimaryInstance();
    auto AffixSelection = [Job](const AMythicNpcHusk& Host) {
        FMythicNPCData Data;
        Data.EntityId = Host.GetEntityId();
        Data.Assignment = Job->Assignment;
        Data.Role = Job->Role;
        auto Spec = Host.GetProfile()->MakeCombatSpec(Data, false);
        TArray<FGameplayTag> Selected;
        for (const auto& Tier : GetDefault<UMythicCombatSettings>()->EnemyTierScaling) {
            Spec.Tier = Tier.Key;
            Selected.Append(Spec.SelectAffixes(*Host.GetWorld(), Host.GetActorLocation()));
        }
        return Selected;
    };
    const auto Affixes = AffixSelection(*Body);
    const float Reward = UMythicLifeComponent::FindHealthComponent(Body)->XPReward;
    const auto Effects = ASC->GetActiveEffects(FGameplayEffectQuery());
    const auto Temporary = ASC->GiveAbility(FGameplayAbilitySpec(Attack->Ability.Get(), Attack->Level, INDEX_NONE, Fixture.Game.Get()));
    if (!TestTrue(TEXT("the same ability can also have a transient grant"), Temporary.IsValid() && Temporary != Handle)) return false;

    const auto IsCivilian = [&](const AMythicNpcHusk *Host) {
        return Host && Host->GetMassSource() == Civilian && !Host->GetAttackClass() && !Host->GetResidentWeapon()
            && !Host->GetAbilitySystemComponent()->FindAbilitySpecFromClass(AttackClass);
    };
    auto *Unarmed = Fixture.Host(Civilian);
    if (!TestTrue(TEXT("A civilian beside an active fighter has no attack"), IsCivilian(Unarmed) && Unarmed != Body)) return false;
    if (!TestTrue(TEXT("release preserves the body"), Fixture.Release(Fighter) && IsValid(Body))) return false;
    TestFalse(TEXT("The parked grant has no active identity"), Body->GetActivation() != 0);
    TestFalse(TEXT("GAS cannot activate a retained grant while parked"), ASC->TryActivateAbility(Handle, false));
    TestTrue(TEXT("all occupant effects are removed"), !Effects.IsEmpty() && ASC->GetActiveEffects(FGameplayEffectQuery()).IsEmpty());
    TestTrue(TEXT("only the permanent spec survives"), ASC->GetActivatableAbilities().Num() == 1
        && ASC->FindAbilitySpecFromHandle(Handle) && !ASC->FindAbilitySpecFromHandle(Temporary));

    if (!Fixture.Release(Civilian)) return false;

    auto *Reused = Fixture.Host(Other);
    if (!TestTrue(TEXT("matching grants reuse the original body despite the more recent civilian"),
        Reused == Body && Reused->GetMassSource() == Other)) return false;
    const auto *Retained = ASC->FindAbilitySpecFromHandle(Handle);
    TestTrue(TEXT("the exact grant and object survive the next commit"), Instance.IsValid() && Retained
        && Retained->GetPrimaryInstance() == Instance.Get() && !Retained->IsActive() && !Retained->InputPressed);
    for (const auto Effect : Effects) {
        TestNull(TEXT("no prior effect handle returns"), ASC->GetActiveGameplayEffect(Effect));
    }

    auto *Replacement = Fixture.Host(Fighter);
    if (!TestTrue(TEXT("The fighter can use the parked civilian actor"),
        Replacement == Unarmed && Replacement->GetMassSource() == Fighter && Replacement->GetAttackClass() == AttackClass)) return false;
    TestEqual(TEXT("pool reuse applies tier XP once"), UMythicLifeComponent::FindHealthComponent(Reused)->XPReward, Reward);
    TestEqual(TEXT("Switching actors preserves XP"), UMythicLifeComponent::FindHealthComponent(Replacement)->XPReward, Reward);
    TestTrue(TEXT("The same fighter keeps its affixes after switching actors"),
        !Affixes.IsEmpty() && AffixSelection(*Replacement) == Affixes);
    if (!Fixture.Release(Fighter)) return false;
    const auto *Returned = Fixture.Host(Civilian);
    return TestTrue(TEXT("The civilian cannot inherit the previous fighter's attack"), Returned == Replacement && IsCivilian(Returned));
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldBoundaryDeathTest, "Mythic.Combat.KillZ.RecordsDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldBoundaryDeathTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    const auto *Rules = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(GAS_HIT_ENVIRONMENT_KILLZ);
    if (!TestTrue(TEXT("the boundary spends health through an unavoidable environmental hit"),
            Rules && !Rules->bInvincibility && !Rules->bTargetModifiers && !Rules->bArmor && !Rules->bShield
            && !Rules->bCountStrike && !Rules->bWearArmor && !Rules->bAllowDown)) return false;
    const auto *WorldSettings = Fixture.World->GetWorldSettings();
    if (!WorldSettings->AreWorldBoundsChecksEnabled() || !Fixture.SpawnPlayer()) return false;
    const auto Guard = Fixture.Create(MythicTestIdentity::GuardRole());
    auto *Husk = Fixture.Host(Guard, EMythicHuskDemand::Hit);
    if (!Husk) return false;
    const auto CrossBoundary = [&](auto &Body, FMythicEntityId Subject) {
        TWeakObjectPtr<UMythicLifeComponent> Life = UMythicLifeComponent::FindHealthComponent(&Body);
        if (!Life.IsValid() || !Life->IsInitialized() || !Subject.IsValid()) return false;
        const FVector Ground = Body.GetActorLocation();
        const bool bPlayer = Body.IsA(AMythicCharacter_Player::StaticClass());
        if (bPlayer) {
            Fixture.Pawn->GetCharacterMovement()->StopMovementImmediately();
            Fixture.Pawn->Landed(FHitResult());
        } else {
            Life->RememberGround(Ground);
        }
        Body.GetAbilitySystemComponent()->AddLooseGameplayTag(GAS_BUFF_INVINCIBLE);
        int32 Deaths = 0;
        const auto Handle = Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Death) {
            ++Deaths;
            TestTrue(TEXT("The same subject dies"), Death.VictimId == Subject);
            TestFalse(TEXT("No killer for a world boundary"), Death.KillerId.IsValid());
            TestTrue(TEXT("Settlement uses the last landing"), Death.Pose.GetLocation().Equals(Ground));
            if (!bPlayer) TestTrue(TEXT("NPC leaves a corpse"), Death.Corpse.IsValid());
            TestTrue(TEXT("Terminal environment cause"),
                Death.Origin == GAS_HIT_ENVIRONMENT_KILLZ && Death.KillContext.CauseTags.HasTagExact(Death.Origin));
        });
        ON_SCOPE_EXIT { if (Life.IsValid()) Life->OnDeathResolved.Remove(Handle); };
        FVector Outside = Ground;
        Outside.Z = static_cast<double>(WorldSettings->KillZ) - Fixture.Pawn->GetSimpleCollisionHalfHeight();
        if (!Body.SetActorLocation(Outside, false, nullptr, ETeleportType::TeleportPhysics)) return false;
        if (bPlayer) {
            if (!Deaths) TestFalse(TEXT("The engine detects the boundary"), Body.CheckStillInWorld());
        } else {
            // The server host has no movement component to check world bounds.
            Life->HandleWorldBoundary(Body);
        }
        return TestEqual(TEXT("One death per subject"), Deaths, 1);
    };
    return CrossBoundary(*Husk, Fixture.Read(Guard).Subject)
        && CrossBoundary(*Fixture.Pawn, Fixture.Player->GetPersistentEntityId());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFallCreditsShoverTest, "Mythic.Combat.Fall.CreditsShover",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFallCreditsShoverTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    UClass *Class = Settings.FallDamageEffect.Get();
    const auto *Effect = Class ? Class->GetDefaultObject<UGameplayEffect>() : nullptr;
    if (!TestTrue(TEXT("the shipped landing uses one recipient execution"), Effect && Effect->Modifiers.IsEmpty()
            && Effect->DurationPolicy == EGameplayEffectDurationType::Instant && Effect->Executions.Num() == 1
            && Effect->Executions[0].CalculationClass == UMythicFixedDamage::StaticClass())
        || Settings.FallCurve.Num() < 2) return false;
    if (!Fixture.SpawnPlayer()) return false;
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto* Target = Fixture.Pawn;
    auto* Source = Fixture.Host(Rival);
    if (!Source) return false;
    auto *ASC = Target->GetAbilitySystemComponent();
    auto *Attacker = Source->GetAbilitySystemComponent();
    auto *Body = UMythicLifeComponent::FindHealthComponent(Target);
    auto *Movement = Target->GetCharacterMovement();
    if (!Body || !ASC || !Attacker || !Movement) return false;
    auto Context = Attacker->MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    const auto Hit = Attacker->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Context);
    if (!Hit.IsValid()) return false;
    Attacker->ApplyGameplayEffectSpecToTarget(*Hit.Data, ASC);
    if (!TestTrue(TEXT("the active strike belongs to the bandit"), Body->ResolveFallSource() == Source)) return false;
    const auto &First = Settings.FallCurve[0];
    const auto &Second = Settings.FallCurve[1];
    const float Impact = FMath::Lerp(First.Speed, Second.Speed, 0.5f);
    TWeakObjectPtr<const AActor> Credited;
    const auto Handle = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddLambda(
        [&Credited](const FGameplayEventData *Event) {
            if (Event && Event->InstigatorTags.HasTagExact(GAS_HIT_FALL)) Credited = Event->Instigator.Get();
        });
    ON_SCOPE_EXIT {
        if (auto *Events = ASC->GenericGameplayEventCallbacks.Find(GAS_EVENT_DMG_RECEIVED)) Events->Remove(Handle);
    };
    const int32 Strikes = Body->GetStrikeCount();
    const float Before = Body->GetHealth();
    Movement->Velocity.Z = -Impact;
    Target->Landed(FHitResult());
    TestTrue(TEXT("the player paid the landing through GAS"), Body->GetHealth() < Before);
    TestTrue(TEXT("the last attacker receives fall credit"), Credited.Get() == Source);
    TestEqual(TEXT("the landing cannot extend the strike count"), Body->GetStrikeCount(), Strikes);
    if (!Fixture.Release(Rival)) return false;
    TestNull(TEXT("a released source body cannot inherit fall credit"), Body->ResolveFallSource());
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

    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Target = Fixture.Host(Fighter);
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    if (!TestTrue(TEXT("Both combatants have GAS"), Target && Source)) return false;
    auto *ASC = Target->GetAbilitySystemComponent();
    auto *Attacker = Source->GetAbilitySystemComponent();
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    const auto *Defense = ASC->GetSet<UMythicAttributeSet_Defense>();
    const auto *Utility = ASC->GetSet<UMythicAttributeSet_Utility>();
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Target);
    if (!Life || !Defense || !Utility || !Vitals || !Vitals->TrySpendStamina(Vitals->GetCurrentStamina() / 2.f)) return false;
    auto Context = Attacker->MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    const auto *Registry = Fixture.World->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto *PoisonStatus = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!TestNotNull(TEXT("the shipped poison buildup is bound"), PoisonStatus)) return false;
    UMythicGameplayEffectContextLibrary::SetStatusIntent(Context, PoisonStatus->StatusType, true);
    const auto Hit = Attacker->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Context);
    if (!Hit.IsValid()) return false;
    Attacker->ApplyGameplayEffectSpecToTarget(*Hit.Data, ASC);
    const float Health = Life->GetHealth();
    const float Stamina = Vitals->GetCurrentStamina();
    const float Poison = Defense->ReadBuildup(EMythicStatusMeter::Poison);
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
    if (!Fixture.Release(Fighter)) return false;
    TestTrue(TEXT("Mass alone retains the numbers"), !Living->FindHusk(Fighter)
        && Fixture.Read(Fighter).Health.Value == Health && Fixture.Read(Fighter).Stamina.Value == Stamina
        && Fixture.Read(Fighter).Strain == Strain);
    if (!TestTrue(TEXT("An identity mismatch does not consume a snapshot"),
        !Living->ClaimHit(Fighter, Source->GetEntityId()) && Fixture.Read(Fighter).Health.Value == Health)) return false;

    Clock->Restore(Clock->GetWorldTime() + Delay, true);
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
    auto* Restored = Fixture.Host(Fighter);
    if (!TestTrue(TEXT("The same host restores the fighter in one transaction"),
        Restored && Restored->GetAbilitySystemComponent() == ASC)) return false;
    TestEqual(TEXT("one condition effect restores the remaining GAS attributes"), Commits, 1);
    TestFalse(TEXT("the active actor now owns condition"), Fixture.Read(Fighter).IsSet());
    TestEqual(TEXT("health advances by the GAS rate"), ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(), ExpectedHealth, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("stamina advances without an offscreen tick"), Vitals->GetCurrentStamina(), ExpectedStamina, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("strain advances on Clock time"), Living->ReadRecentEncounterStrain(*Restored), ExpectedStrain, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("buildup decays without a second proc"), ASC->GetSet<UMythicAttributeSet_Defense>()->ReadBuildup(EMythicStatusMeter::Poison), ExpectedPoison, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("restoring a wound does not deal another hit"), Hits, 0);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicActiveVitalTest, "Mythic.Values.RateAttribute.ActiveGauges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActiveVitalTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return false;
    Clock->SetPaused(true);
    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole());
    auto *Target = Fixture.Host(Fighter);
    if (!Target) return false;
    auto *ASC = CastChecked<UMythicAbilitySystemComponent>(Target->GetAbilitySystemComponent());
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Target);
    const auto *Utility = ASC->GetSet<UMythicAttributeSet_Utility>();
    if (!Vitals || !Utility || !Vitals->TrySpendStamina(Vitals->GetCurrentStamina() / 2.f)) return false;

    TStrongObjectPtr<UMythicPlayerStatusViewModel> HUD(NewObject<UMythicPlayerStatusViewModel>());
    HUD->InitializeForASC(ASC);
    const float Sample = Vitals->GetCurrentStamina();
    const float Maximum = Utility->GetMaxStamina();
    const float Rate = Utility->GetStaminaRegenRate();
    if (!TestTrue(TEXT("a real cost starts recovery"), Rate > 0.f && Maximum > Sample && Sample > 0.f
            && Vitals->GetStaminaSample().PerSecond == Rate && ASC->HasActiveVitalRates())) return false;
    const double Start = Clock->GetWorldTime();
    const double Delay = (static_cast<double>(Maximum) - Sample) / Rate;
    int32 Commits = 0;
    const auto Handle = ASC->OnVitalRateChanged.AddLambda([&] {
        if (Vitals->GetStaminaSample().Value == Maximum) ++Commits;
    });
    ON_SCOPE_EXIT { ASC->OnVitalRateChanged.Remove(Handle); };
    const auto Advance = [&](double Time) {
        Clock->Restore(Time);
        Fixture.World->Tick(LEVELTICK_All, 0.f);
    };
    const float Halfway = (Maximum + Sample) / 2.f;
    const float Reduction = Utility->GetStaminaCostReduction();
    const float UnitCost = FMythicLifeRules::EffectiveStaminaCost(1.f, Reduction);
    if (UnitCost <= 0.f) return false;
    const float PendingCost = Halfway / UnitCost;
    const double CostDelay = Vitals->SecondsUntilStaminaCostChanges(PendingCost);
    if (!TestTrue(TEXT("an unaffordable cost has a wake before the cap"),
            !Vitals->CanSpendStamina(PendingCost) && CostDelay > 0. && CostDelay < Delay)) return false;
    Clock->Restore(Start + CostDelay, true);
    TestTrue(TEXT("the projected affordability edge matches the spending check"), Vitals->CanSpendStamina(PendingCost));
    TestEqual(TEXT("no more wakes for an affordable cost during recovery"), Vitals->SecondsUntilStaminaCostChanges(PendingCost), 0.);
    TestEqual(TEXT("typed reads include elapsed recovery"), Vitals->GetCurrentStamina(), Halfway, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("the HUD follows a moving resource"), HUD->ProjectVitals());
    TestEqual(TEXT("the HUD and gameplay agree"), HUD->GetCurrentStamina(), Vitals->GetCurrentStamina());
    TestEqual(TEXT("reads never settle the sample"), Vitals->GetStaminaSample().Value, Sample);
    TestEqual(TEXT("no halfway commit"), Commits, 0);
    const float Cost = Sample / 2.f;
    if (!Vitals->TrySpendStamina(Cost)) return false;
    const float After = Vitals->GetStaminaSample().Value;
    TestEqual(TEXT("a second spend settles the projection once"), After,
        Halfway - FMythicLifeRules::EffectiveStaminaCost(Cost, Reduction), UE_KINDA_SMALL_NUMBER);
    const double FullAt = Clock->GetWorldTime() + (static_cast<double>(Maximum) - After) / Rate;
    Advance(Start + Delay);
    TestEqual(TEXT("the abandoned deadline never writes"), Commits, 0);
    Advance(FullAt);
    TestEqual(TEXT("the reserve settled at capacity"), Vitals->GetStaminaSample().Value, Maximum);
    HUD->ProjectVitals();
    TestEqual(TEXT("the presentation stops at the same cap"), HUD->GetCurrentStamina(), Maximum);
    TestEqual(TEXT("the rate stops at the cap"), Vitals->GetStaminaSample().PerSecond, 0.f);
    Advance(FullAt + Delay);
    TestEqual(TEXT("the threshold committed exactly once"), Commits, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSurvivalCombatTest, "Mythic.Population.Handoff.SurvivalCombat",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivalCombatTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto &Values = UMythicValuesSettings::Get();
    const FSurvivalThresholds Thresholds(Values);
    if (!Clock || !Values.bSurvivalNeedsEnabled) return false;
    Clock->SetPaused(true);
    if (!Fixture.SpawnPlayer()) return false;
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    const auto Count = [&](const TSoftClassPtr<UGameplayEffect> &Effect) {
        return CountEngineEffects(*ASC, Effect.Get()) ? INDEX_NONE : CountHeldEffects(*ASC, Effect.Get());
    };
    const auto *Utility = ASC->GetSet<UMythicAttributeSet_Utility>();
    const auto *Offense = ASC->GetSet<UMythicAttributeSet_Offense>();
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    if (!TestTrue(TEXT("a player joins Mass with the shipped Well Fed effect once"),
            Utility && Offense && Life && Vitals && Count(Values.SurvivalWellFedEffect) == 1
            && Vitals->TrySpendStamina(Vitals->GetCurrentStamina() / 2.f))) return false;

    const float Speed = Offense->GetAttackSpeed();
    FMythicCondition Meal;
    if (!Meal.Capture(*ASC) || Meal.Stamina.PerSecond <= 0.f) return false;
    // Keep both changes observable before the normal recovery reaches the cap.
    const float RecoveryTime = (Utility->GetMaxStamina() - Meal.Stamina.Value) / Meal.Stamina.PerSecond;
    const double Elapsed = RecoveryTime / 2.;
    const float Step = static_cast<float>(Elapsed / 3.);
    auto &Needs = Meal.Needs;
    Needs.Nourishment.Value = Thresholds.WellFedEnd(Needs.MaxNourishment) - Needs.Nourishment.PerSecond * Step;
    Needs.Hydration.Value = Thresholds.LowEntry(Thresholds.DehydratedEnter, Needs.MaxHydration) - Needs.Hydration.PerSecond * Step * 2.f;
    Meal.Health.Value = Meal.MaxHealth / 2.f;
    if (!TestTrue(TEXT("the authored recovery spans both need changes"),
        Step > 0.f && Meal.Stamina.Read(Elapsed, Utility->GetMaxStamina()) < Utility->GetMaxStamina()
        && Meal.Restore(*ASC) && Count(Values.SurvivalWellFedEffect) == 1)) return false;

    FMythicCondition Saved;
    if (!Saved.Capture(*ASC) || !TestTrue(TEXT("the saved condition retains the two upcoming changes to recovery"),
        Saved.Recovery.Changes.Num() >= 2 && Saved.Recovery.Changes[0].At > 0. && Saved.Recovery.Changes[1].At < Elapsed)) return false;
    Fixture.Pawn->GetEntityPresentationComponent_Implementation()->AuthorityDeactivateEmbodiment();
    if (!TestTrue(TEXT("leaving Mass ends the effect"), UMythicAbilitySystemComponent::PlayerStats(*ASC)->GetModifiers().IsEmpty()
        && Offense->GetAttackSpeed() == Speed && Count(Values.SurvivalWellFedEffect) == 0)) return false;
    Fixture.Controller->UnPossess();
    Fixture.Controller->Possess(Fixture.Pawn);
    if (!TestTrue(TEXT("Well Fed survives a new body inside the hysteresis band"),
        Saved.Restore(*ASC) && Count(Values.SurvivalWellFedEffect) == 1)) return false;

    Clock->Restore(Saved.WrittenAt + Elapsed);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Clock->SetPaused(true);
    const float ActiveHealth = Life->GetHealth();
    const float ActiveStamina = Vitals->GetCurrentStamina();
    const float Slower = Offense->GetAttackSpeed();
    if (!TestTrue(TEXT("water and food cross on Clock and the real penalties reach the player"),
        Count(Values.SurvivalWellFedEffect) == 0 && Count(Values.SurvivalDehydratedEffect) == 1 && Slower < Speed
        && ActiveStamina < Saved.Stamina.Read(Elapsed, Utility->GetMaxStamina()))) return false;

    // Reuse the saved condition on the same character to compare a late Clock dispatch with no body at all.
    if (!Saved.Restore(*ASC)) return false;
    TestEqual(TEXT("health recovery matches the bodiless integral"), Life->GetHealth(), ActiveHealth, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("stamina recovery matches the bodiless integral"), Vitals->GetCurrentStamina(), ActiveStamina, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("restoring cannot double the attack-speed penalty"), Offense->GetAttackSpeed(), Slower);
    TestEqual(TEXT("only one effect owns the penalty"), Count(Values.SurvivalDehydratedEffect), 1);

    const TSubclassOf<UGameplayEffect> Starving = Values.SurvivalStarvingEffect.Get();
    if (!Starving) return false;
    const auto Independent = ASC->ApplyGameplayEffectToSelf(Starving.GetDefaultObject(), 1.f, ASC->MakeEffectContext());
    const float Weaker = Offense->GetOutgoingDamageMultiplier();
    const auto Feed = [&](float Food) {
        auto Levels = ASC->GetSet<UMythicAttributeSet_Survival>()->GetLevels();
        Levels.Nourishment = Food;
        return Vitals->CommitNeeds(Levels);
    };
    if (!Independent.IsValid() || !Feed(0.f)) return false;
    TestEqual(TEXT("a matching independent effect is not applied twice"), CountHeldEffects(*ASC, Starving), 0);
    TestEqual(TEXT("independent damage contribution is unchanged"), Offense->GetOutgoingDamageMultiplier(), Weaker);
    if (!Feed(Needs.MaxNourishment)) return false;
    TestNotNull(TEXT("a meal never removes another source's effect"), ASC->GetActiveGameplayEffect(Independent));
    if (!ASC->RemoveActiveGameplayEffect(Independent)) return false;
    const float Fed = Offense->GetOutgoingDamageMultiplier();
    TestTrue(TEXT("the authored penalty modifies the actual combat multiplier"), Fed > Weaker);
    TestTrue(TEXT("hunger alone applies the same penalty"), Feed(0.f) && Count(Values.SurvivalStarvingEffect) == 1
        && Offense->GetOutgoingDamageMultiplier() == Weaker);
    TestTrue(TEXT("eating restores the number"), Feed(Needs.MaxNourishment) && Offense->GetOutgoingDamageMultiplier() == Fed);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerEffectStatsTest, "Mythic.GAS.PlayerEffects.MassOwnsStatChanges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerEffectStatsTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Disease = Registry ? Registry->FindStatus(GetDefault<UMythicWorldSimulationSettings>()->DiseaseStatus) : nullptr;
    if (!Clock || !Disease || !Fixture.SpawnPlayer()) return false;
    Clock->SetPaused(true);
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    const auto &Config = GetDefault<UMythicWorldSimulationSettings>()->CorpseHazards;
    // Out of its own reach, so only this test exposes the player.
    auto *Corpse = Fixture.World->SpawnActor<AMythicCorpse>(FVector::ForwardVector * Config.DiseaseRadius * 2.f, FRotator::ZeroRotator);
    const auto &Power = UMythicAttributeSet_Offense::GetPowerAttribute();
    const auto &Regen = UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
    const auto Read = [&](const FGameplayAttribute &Attribute) { return ASC->GetNumericAttribute(Attribute); };
    // Leave room under Power for the worst authored severity.
    float Drain = 0.f;
    const float Severity = FMythicCorpseHazardRules::DiseaseSeverity(FMythicCorpseHazardRules::MaxStageInt, Config);
    const auto *Effect = Disease->EffectToApply.GetDefaultObject();
    const auto *Weakness = Effect->Modifiers.FindByPredicate([&](const auto &Mod) { return Mod.Attribute == Power; });
    if (!TestTrue(TEXT("Disease takes Power"), Corpse && Weakness
        && Weakness->ModifierMagnitude.GetStaticMagnitudeIfPossible(Severity, Drain) && Drain < 0.f)) return false;
    ASC->SetNumericAttributeBase(Power, Read(Power) - Drain * 2.f);
    ASC->SetNumericAttributeBase(Regen, 100.f);
    const float Before[] = {Read(Power), Read(Regen)};

    const double Duration = GetDefault<UMythicCombatSettings>()->MinStatusDurationSeconds;
    const double Applied = Clock->GetWorldTime();
    if (!TestTrue(TEXT("a corpse exposes the player"), Registry->ApplyWorldExposure(*ASC, Disease, *Corpse, Severity, Duration)
        && CountHeldEffects(*ASC, Disease->EffectToApply) == 1)) return false;
    TestEqual(TEXT("the engine holds no copy"), CountEngineEffects(*ASC, Disease->EffectToApply), 0);
    TestEqual(TEXT("Power drops by the authored amount"), Read(Power), Before[0] + Drain, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("the player heals slower"), Read(Regen) < Before[1]);
    TestEqual(TEXT("the base stays free of the effect"), ASC->GetNumericAttributeBase(Power), Before[0]);
    float Resolved = 0.f;
    TestTrue(TEXT("a hit reads the same Power"), UMythicAttributeSet::ReadCombatStat(*ASC, Power, {}, {}, Resolved) && Resolved == Read(Power));

    FMythicAttributeBreakdown Breakdown;
    if (!TestTrue(TEXT("the stat explains itself"), ASC->ReadAttribute(Power, Breakdown))) return false;
    const auto *Term = Breakdown.Terms.FindByPredicate([&](const auto &Row) { return Row.Definition == Effect; });
    TestTrue(TEXT("the breakdown names Disease, its amount and its time left"), Term && Term->bCounts && Term->Magnitude == Drain
        && Term->Level == Severity && Term->ModifierIndex == int32(Weakness - Effect->Modifiers.GetData())
        && Term->TimeRemaining > 0.f && Term->TimeRemaining <= Duration && Term->Context.GetEffectCauser() == Corpse);
    TestTrue(TEXT("the listed terms add up to the live value"), Breakdown.Base == Before[0] && Breakdown.Evaluated == Read(Power)
        && Breakdown.Stored == Read(Power));

    ASC->SetNumericAttributeBase(Power, Before[0] + 1.f);
    TestEqual(TEXT("new gear stacks with the penalty"), Read(Power), Before[0] + 1.f + Drain, UE_KINDA_SMALL_NUMBER);
    ASC->SetNumericAttributeBase(Power, Before[0]);

    // A client holds no effect to work the number out from, so its screens read the one the server sent.
    const float Sick = Read(Power);
    TestEqual(TEXT("the player is sent the number with the penalty"), UMythicStatComponent::Read(ASC, Power), Sick);
    Fixture.Player->SetRole(ROLE_AutonomousProxy);
    ASC->CacheIsNetSimulated();
    TestTrue(TEXT("a client's breakdown shows that number"), ASC->ReadAttribute(Power, Breakdown) && Breakdown.Stored == Sick);
    Fixture.Player->SetRole(ROLE_Authority);
    ASC->CacheIsNetSimulated();

    Clock->Restore(Applied + Duration * 2.);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Clock->SetPaused(true);
    TestEqual(TEXT("the penalty ends on time"), CountHeldEffects(*ASC, Disease->EffectToApply), 0);
    TestEqual(TEXT("Power returns"), Read(Power), Before[0]);
    TestEqual(TEXT("healing returns"), Read(Regen), Before[1]);

    const auto Derivation = LoadClass<UGameplayEffect>(nullptr, TEXT("/Game/Mythic/GAS/Derivation/GE_StatDerivation.GE_StatDerivation_C"));
    const auto Schedule = FMythicVitalSchedule::ForStatus(*ASC, true);
    if (!Derivation || !Schedule || !ASC->ApplyGameplayEffectToSelf(Derivation->GetDefaultObject<UGameplayEffect>(), 1.f,
            ASC->MakeEffectContext()).IsValid()) return false;
    const auto &Strength = UMythicAttributeSet_Defense::GetStrengthAttribute();
    const auto &MaxHealth = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    ASC->SetNumericAttributeBase(Strength, 20.f);
    auto *Frailty = NewObject<UGameplayEffect>(GetTransientPackage());
    Frailty->DurationPolicy = EGameplayEffectDurationType::Infinite;
    auto &Mod = Frailty->Modifiers.AddDefaulted_GetRef();
    Mod.Attribute = Strength;
    Mod.ModifierOp = EGameplayModOp::AddBase;
    Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(-Read(Strength) / 2.f));
    const float Hale[] = {Read(Strength), Read(MaxHealth)};
    auto Held = Schedule->Hold(*ASC, FMythicHeldEffect(*Frailty));
    TestEqual(TEXT("Strength drops by half"), Read(Strength), Hale[0] / 2.f);
    TestTrue(TEXT("Max Health derived from Strength follows it"), Read(MaxHealth) < Hale[1]);
    FMythicVitalSchedule::Drop(Fixture.World, Held);
    TestTrue(TEXT("both return together"), !Held.IsValid() && Read(Strength) == Hale[0] && Read(MaxHealth) == Hale[1]);

    if (!Registry->ApplyWorldExposure(*ASC, Disease, *Corpse, Severity, Duration) || Read(Power) == Before[0]) return false;
    Fixture.Pawn->GetEntityPresentationComponent_Implementation()->AuthorityDeactivateEmbodiment();
    TestEqual(TEXT("a player who leaves Mass leaves its changes behind"), Read(Power), Before[0]);
    return true;
}

namespace {
TSubclassOf<UGameplayEffect> LoadHeldEffect(const TCHAR *Path) {
    return LoadClass<UGameplayEffect>(nullptr, *FString::Printf(TEXT("/Game/Mythic/GAS/Effects/%s_C"), Path));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicKeptEffectsTest, "Mythic.GAS.PlayerEffects.KeptAcrossBodies",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicKeptEffectsTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    const auto Stride = LoadHeldEffect(TEXT("Runes/GE_Rune_WolfsStride.GE_Rune_WolfsStride"));
    const auto NoRegen = LoadHeldEffect(TEXT("Runes/GE_Rune_RedTithe_NoRegen.GE_Rune_RedTithe_NoRegen"));
    const auto Planted = LoadHeldEffect(TEXT("Runes/GE_Rune_Planted.GE_Rune_Planted"));
    const auto Ember = LoadHeldEffect(TEXT("Runes/GE_Rune_Ember.GE_Rune_Ember"));
    const auto Stamina = LoadHeldEffect(TEXT("Buffs/GE_Buff_StaminaCostReduction.GE_Buff_StaminaCostReduction"));
    if (!TestTrue(TEXT("the shipped rune effects load"), Clock && Stride && NoRegen && Planted && Ember && Stamina)) return false;
    Clock->SetPaused(true);
    const auto &Critical = UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute();
    const auto &Regen = UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
    const auto Read = [&](const FGameplayAttribute &Attribute) { return ASC->GetNumericAttribute(Attribute); };
    ASC->SetNumericAttributeBase(Regen, 5.f);
    const float Before = Read(Critical);
    const float Rested = Read(Regen);
    constexpr float Gain = .25f;

    auto *Rune = UMythicRuneTestSeamAbility::Equip(ASC);
    if (!TestTrue(TEXT("a rune bonus is held on Mass"), Rune && Rune->SetRuneBonus(Stride, Gain) && CountHeldEffects(*ASC, Stride) == 1)) return false;
    TestEqual(TEXT("the engine holds no copy"), CountEngineEffects(*ASC, Stride), 0);
    TestEqual(TEXT("the stat gains what the rune asked for"), Read(Critical), Before + Gain);
    TestTrue(TEXT("a larger amount replaces the first"), Rune->SetRuneBonus(Stride, Gain * 2.f) && CountHeldEffects(*ASC, Stride) == 1
        && Read(Critical) == Before + Gain * 2.f);
    TestTrue(TEXT("an effect with no set amount applies its own"), Rune->SetRuneBonus(NoRegen) && Read(Regen) == 0.f);
    TestTrue(TEXT("an effect timed by its caller can also last until cleared"), Rune->SetRuneBonus(Stamina, .1f) && CountHeldEffects(*ASC, Stamina) == 1);

    constexpr float Seconds = 30.f;
    if (!TestTrue(TEXT("a timed bonus is held on Mass"), Rune->SetRuneBonus(Ember, 0.f, Seconds) && CountHeldEffects(*ASC, Ember) == 1)) return false;
    auto *Display = Fixture.Pawn->GetEntityPresentationComponent_Implementation();
    const auto Statuses = Fixture.Game->GetSubsystem<UMythicStatusRegistry>()->GetAllStatuses();
    const auto *Badge = Statuses.FindByPredicate([&](const auto *Status) {
        return Status && Status->GrantedStateTag.IsValid() && Ember.GetDefaultObject()->GetGrantedTags().HasTag(Status->GrantedStateTag);
    });
    if (!TestTrue(TEXT("the bonus has a status badge"), Display && Badge)) return false;
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    const auto Shown = Display->GetPublicStatuses();
    const auto *Item = Shown.FindByPredicate([&](const auto &Row) { return Row.StatusType == (*Badge)->StatusType; });
    TestTrue(TEXT("the badge counts down the bonus"), Item && (!(*Badge)->bShowRemainingDuration
        || FMath::IsNearlyEqual(Item->ServerEndTimeSeconds - Fixture.World->GetGameState()->GetServerWorldTimeSeconds(), double(Seconds), .5)));

    // The character is away from Mass between bodies.
    Display->AuthorityDeactivateEmbodiment();
    TestEqual(TEXT("bonuses pause with the body"), Read(Critical), Before);
    TestEqual(TEXT("so does an override"), Read(Regen), 5.f);
    TestFalse(TEXT("its tags leave too"), ASC->HasAnyMatchingGameplayTags(Stride.GetDefaultObject()->GetGrantedTags()));
    TestFalse(TEXT("a timed bonus needs a body"), Rune->SetRuneBonus(Ember, 0.f, Seconds));
    TestTrue(TEXT("a lasting one can start and stop without a body"), Rune->SetRuneBonus(Planted, 10.f));
    Rune->ClearRuneBonus(NoRegen);

    auto *Next = Fixture.World->SpawnActor<AMythicCharacter_Player>();
    if (!Next) return false;
    Fixture.Controller->Possess(Next);
    TestTrue(TEXT("the next body gets the same bonus"), ASC->GetAvatarActor() == Next && Read(Critical) == Before + Gain * 2.f
        && CountHeldEffects(*ASC, Stride) == 1);
    TestEqual(TEXT("one started between bodies applies"), CountHeldEffects(*ASC, Planted), 1);
    TestTrue(TEXT("one cleared between bodies stays gone"), CountHeldEffects(*ASC, NoRegen) == 0 && Read(Regen) == Rested);
    TestEqual(TEXT("the timed bonus ended with its body"), CountHeldEffects(*ASC, Ember), 0);

    const double Saved = Clock->GetWorldTime();
    Clock->Restore(Saved + Seconds * 2., true);
    if (!Rune->SetRuneBonus(Ember, 0.f, Seconds)) return false;
    Fixture.Living->VitalEffects()->CancelBodies();
    TestTrue(TEXT("a restored world ends timed effects and keeps what the character owns"),
        CountHeldEffects(*ASC, Ember) == 0 && Read(Critical) == Before + Gain * 2.f);
    Clock->Restore(Saved, true);
    TestTrue(TEXT("a timed effect starts from the older save's clock"), Rune->SetRuneBonus(Ember, 0.f, Seconds));
    Clock->Restore(Saved + Seconds + 1.);
    // World simulation steps due before then take several frames.
    for (int32 Frame = 0; Frame < 200 && CountHeldEffects(*ASC, Ember); ++Frame) Fixture.World->Tick(LEVELTICK_All, 0.f);
    TestEqual(TEXT("and still ends"), CountHeldEffects(*ASC, Ember), 0);

    Rune->Detach();
    TestTrue(TEXT("removing the rune ends every bonus"), Read(Critical) == Before && CountHeldEffects(*ASC, Stride) == 0
        && CountHeldEffects(*ASC, Planted) == 0 && CountHeldEffects(*ASC, Stamina) == 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHeldSourcesTest, "Mythic.GAS.PlayerEffects.HazardsAndAllies",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHeldSourcesTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *ASC = Fixture.Player->GetMythicAbilitySystemComponent();
    const auto NoRegen = LoadHeldEffect(TEXT("Runes/GE_Rune_RedTithe_NoRegen.GE_Rune_RedTithe_NoRegen"));
    const auto Power = LoadHeldEffect(TEXT("Buffs/GE_Buff_Power.GE_Buff_Power"));
    if (!NoRegen || !Power) return false;
    const auto &Regen = UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
    const auto &Strength = UMythicAttributeSet_Offense::GetPowerAttribute();
    ASC->SetNumericAttributeBase(Regen, 5.f);
    const float Rested = ASC->GetNumericAttribute(Regen);
    TestFalse(TEXT("a hazard has no amount to give a Set By Caller effect"),
        FMythicHeldEffect::Bind(*Power.GetDefaultObject(), 1.f, [](FGameplayTag) -> const float * { return nullptr; }, true).IsSet());

    auto *Hazard = NewObject<UMythicEnvironmentHazardComponent>(Fixture.Controller);
    auto &Rule = Hazard->Conditions.AddDefaulted_GetRef();
    Rule.HazardEffect = NoRegen;
    Rule.SuppressionTags.Add(GAS_BUFF_FORTIFY);
    Fixture.Controller->DispatchBeginPlay();
    Hazard->RegisterComponent();
    TestTrue(TEXT("a hazard is held on Mass"), CountHeldEffects(*ASC, NoRegen) == 1 && !CountEngineEffects(*ASC, NoRegen)
        && ASC->GetNumericAttribute(Regen) == 0.f);
    ASC->AddLooseGameplayTag(GAS_BUFF_FORTIFY);
    TestEqual(TEXT("protection ends it"), ASC->GetNumericAttribute(Regen), Rested);
    ASC->RemoveLooseGameplayTag(GAS_BUFF_FORTIFY);
    TestEqual(TEXT("losing protection brings it back"), ASC->GetNumericAttribute(Regen), 0.f);
    Hazard->DestroyComponent();
    TestTrue(TEXT("nothing outlives the hazard component"), ASC->GetNumericAttribute(Regen) == Rested && !CountHeldEffects(*ASC, NoRegen));

    auto &Settings = *GetMutableDefault<UMythicValuesSettings>();
    TGuardValue<TSoftClassPtr<UGameplayEffect>> Effect(Settings.CamaraderieEffect, TSoftClassPtr<UGameplayEffect>(Power.Get()));
    TGuardValue<float> PerAlly(Settings.PerAllyBonus, 3.f);
    TGuardValue<bool> Enabled(Settings.bCamaraderieEnabled, true);
    const float Alone = ASC->GetNumericAttribute(Strength);
    auto *Camaraderie = NewObject<UMythicCamaraderieComponent>(Fixture.Player);
    Fixture.Player->DispatchBeginPlay();
    Camaraderie->RegisterComponent();
    const auto Self = std::exchange(Fixture.Player, nullptr);
    const auto Seat = std::exchange(Fixture.Controller, nullptr);
    const auto Body = std::exchange(Fixture.Pawn, nullptr);
    if (!Fixture.SpawnPlayer()) return false;
    auto *Friend = Fixture.Pawn;
    const auto Wait = [&](int32 Allies) {
        for (int32 I = 0; I < 200 && Camaraderie->GetCamaraderieStacks() != Allies; ++I) Fixture.World->Tick(LEVELTICK_All, .1f);
        return Camaraderie->GetCamaraderieStacks() == Allies;
    };
    Friend->SetActorLocation(Body->GetActorLocation(), false, nullptr, ETeleportType::TeleportPhysics);
    TestTrue(TEXT("a nearby ally grants the authored effect"), Wait(1) && CountHeldEffects(*ASC, Power) == 1 && !CountEngineEffects(*ASC, Power));
    TestEqual(TEXT("each ally adds the configured amount"), ASC->GetNumericAttribute(Strength), Alone + 3.f);
    Friend->SetActorLocation(Body->GetActorLocation() + FVector(Settings.CamaraderieRadius * 4.f, 0., 0.), false, nullptr, ETeleportType::TeleportPhysics);
    TestTrue(TEXT("it ends when the ally leaves"), Wait(0) && ASC->GetNumericAttribute(Strength) == Alone);
    Camaraderie->DestroyComponent();
    return Self && Seat;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPackWoundTest, "Mythic.LivingWorld.Encounter.PackWound",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPackWoundTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    if (!Living.GetTerritoryGrid()) return false;
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    Request.PackId = Living.AllocatePackId();
    for (const auto& Kind : Living.GetKindDefinitions()) {
        if (Kind->Profile.bFormsPacks && Kind->Profile.Habitat == EMythicNpcHabitat::Wild) {
            Request.Kind = Kind->Profile.KindTag;
            break;
        }
    }
    FMythicNpcSpawn Member;
    if (!TestTrue(TEXT("A wild pack member comes from the shipped catalog"),
            Request.Kind.IsValid() && MythicNpcSpawner::PrepareSpawn(Living, Request, Member))) return false;
    const auto Pack = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Member, 1));
    if (Pack.Num() != 1) return false;
    const auto Entity = Pack[0];
    Fixture.Entities.Add(Entity);
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Target = Fixture.Host(Entity, EMythicHuskDemand::Hit);
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    if (!TestTrue(TEXT("Both Mass entities have a live GAS host"), Source && Target)) return false;

    const float Before = Target->Health().GetHealth();
    const float Pressure = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entity).EncounterPressure();
    auto &Attacker = Source->Abilities();
    auto Context = Attacker.MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    const auto Hit = Attacker.MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Context);
    if (!Hit.IsValid()) return false;
    Attacker.ApplyGameplayEffectSpecToTarget(*Hit.Data, &Target->Abilities());
    TestTrue(TEXT("The attack wounds its target"), Target->Health().GetHealth() < Before);
    TestTrue(TEXT("Both participants accumulate strain"),
        Living.ReadRecentEncounterStrain(*Target) > 0.f && Living.ReadRecentEncounterStrain(*Source) > 0.f);
    const auto &Injured = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entity);
    TestTrue(TEXT("The wounded member raises the alarm in Mass"), Injured.PackId == Request.PackId && Injured.EncounterPressure() > Pressure);
    const auto &Tuning = MythicEncounter::GetTuning();
    TestTrue(TEXT("The wound raises the risk of a second encounter"),
        MythicEncounter::Assess(0.f, Injured.EncounterPressure(), 1.f, 1.f, Tuning).Risk
        > MythicEncounter::Assess(0.f, Pressure, 1.f, 1.f, Tuning).Risk);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHunterHandoffTest, "Mythic.Population.Handoff.HunterNeeds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHunterHandoffTest::RunTest(const FString &) {
    const auto Session = MakeShared<FMythicPoolTestWorld>();
    auto& Fixture = *Session;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Living = Fixture.Living;
    const auto &Values = UMythicValuesSettings::Get();
    if (!Clock || !Living->GetTerritoryGrid() || !Values.bSurvivalNeedsEnabled || Values.HunterHungerPerSecond <= 0.f) return false;
    const double Interval = GetDefault<UMythicClockSettings>()->NpcEcologyInterval();
    Clock->Restore(Clock->GetWorldTime() + Interval, true);
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    Request.Kind = MythicTestIdentity::WildHunter();
    FMythicNpcSpawn Hunter;
    if (!TestTrue(TEXT("the shipped catalog can produce a hunting agent"),
                  MythicNpcSpawner::PrepareSpawn(*Living, Request, Hunter))) return false;
    const auto Id = Hunter.Identity.GetEntityId();
    auto& Manager = *Fixture.Manager;
    const auto Batch = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Hunter, 1));
    if (!TestEqual(TEXT("One identity creates one record"), Batch.Num(), 1)) return false;
    const auto Entity = Batch[0];
    Fixture.Entities.Add(Entity);
    const auto Initial = FMythicMetabolism::Initial(Id, true);
    float Hunger, Thirst;
    if (!Living->ReadNpcNeeds(Entity, Id, Hunger, Thirst)) return false;
    TestEqual(TEXT("Clock before birth costs no food"), Hunger, Initial.Hunger(0.), UE_KINDA_SMALL_NUMBER);
    Clock->Restore(Clock->GetWorldTime() + Interval, true);
    const MythicNpcSpawner::FAgentSite Site{Entity, FVector::ZeroVector};
    MythicNpcSpawner::ActivateAgents(Manager, *Living, MakeArrayView(&Site, 1));
    auto* Body = Living->ClaimHit(Entity, Id);
    if (!Body || !Living->ReadNpcNeeds(Entity, Id, Hunger, Thirst)) return false;
    TestTrue(TEXT("Ecology and combat share the Mass identity"), Body->GetMassSource() == Entity && Body->GetKind() == Request.Kind);
    TestEqual(TEXT("Appetite accrues before the first borrow"), Hunger, Initial.Hunger(Interval), UE_KINDA_SMALL_NUMBER);
    const auto& Relations = Living->GetKindRelations();
    const auto HunterKind = Relations.Find(Request.Kind);
    const auto* Prey = Relations.GetTags().FindByPredicate([&](FGameplayTag Tag) {
        return Relations.Get(HunterKind, Relations.Find(Tag)).Predation > 0.f;
    });
    if (!TestNotNull(TEXT("The hunter has prey in the live matrix"), Prey)) return false;
    const auto Other = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto WrongId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Other).GetEntityId();
    TestFalse(TEXT("A different killer gets no meal"), Living->RecordPredation(*Body, WrongId, *Prey));
    TestFalse(TEXT("A rival of the same kind is not prey"), Living->RecordPredation(*Body, Id, Request.Kind));
    Clock->Restore(Clock->GetWorldTime() + Interval, true);
    if (!Living->ReadNpcNeeds(Entity, Id, Hunger, Thirst)) return false;
    TestEqual(TEXT("Only Clock advances the active body"), Hunger, Initial.Hunger(Interval + Interval), UE_KINDA_SMALL_NUMBER);
    const float Fed = FMath::Max(0.f, Hunger - Values.PredationMealFraction);
    if (!Living->RecordPredation(*Body, Id, *Prey) || !Living->ReadNpcNeeds(Entity, Id, Hunger, Thirst)) return false;
    TestEqual(TEXT("The meal applies the authored fraction of capacity once"), Hunger, Fed, UE_KINDA_SMALL_NUMBER);
    Living->CancelHuskRequest(Entity);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Session, Entity, Id, Fed, Interval, Claimed = GFrameCounter]() {
        if (Claimed == GFrameCounter) return false;
        auto* Time = Session->World->GetSubsystem<UMythicClockSubsystem>();
        auto& World = *Session->Living;
        World.ServiceHusks(*Session->Manager, Time->GetWorldTime());
        TestNull(TEXT("A fed hunter needs no idle GAS host"), World.FindHusk(Entity));
        MythicNpcSpawner::ReleaseAgents(*Session->Manager, MakeArrayView(&Entity, 1));
        Time->Restore(Time->GetWorldTime() + Interval, true);
        float Food, Water;
        if (TestTrue(TEXT("The travelling record retains its needs"), World.ReadNpcNeeds(Entity, Id, Food, Water))) {
            const auto Rate = UMythicValuesSettings::Get().HunterHungerPerSecond;
            TestEqual(TEXT("The meal survives release and travel"), Food,
                FMath::Min(1.f, Fed + static_cast<float>(Interval) * Rate), UE_KINDA_SMALL_NUMBER);
        }
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusClockTest, "Mythic.Values.Status.ClockExecutesGAS",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusClockTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!Clock || !Poison || !Poison->EffectToApply) return false;
    const auto *Effect = Poison->EffectToApply.GetDefaultObject();
    const double Period = Effect->Period.GetValueAtLevel(1.f);
    if (!TestTrue(TEXT("the shipped poison can stack before its first tick"), Period > 0. && Effect->StackLimitCount > 1)) return false;
    Clock->SetPaused(true);
    const double Start = Clock->GetWorldTime();
    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Target = Fixture.Host(Fighter);
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    if (!Target || !Source) return false;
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
            if (Other == Attacker && Handle == Group && Spec.GetContext().GetSourceObject() == Poison) {
                ++Received;
                FMythicCondition DuringPulse;
                TestFalse(TEXT("GAS callbacks cannot capture a partially settled hit"), DuringPulse.Capture(*ASC));
            }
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
    Clock->Restore(Start + Period, true);
    if (!TestTrue(TEXT("a due pulse retains the original Mass body until Clock dispatches"),
        !Fixture.Release(Fighter) && Fixture.Living->FindHusk(Fighter) == Target)) return false;
    Advance(Period);
    TestEqual(TEXT("the original phase applies the exact aggregate once"), Life->GetHealth(), Before - Damage, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("target GAS callback"), Received, 1);
    TestEqual(TEXT("source GAS callback"), Sent, 1);
    FMythicCondition AfterPulse;
    TestTrue(TEXT("immediately after dispatch the settled state is available"), AfterPulse.Capture(*ASC));
    if (!ASC->RemoveActiveGameplayEffect(Group)) return false;
    Advance(Period * 2.);
    TestEqual(TEXT("removing the group cancels its pulse"), Received, 1);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusCheckpointBoundaryTest, "Mythic.Persistence.World.ConditionBoundary",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusCheckpointBoundaryTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Living = Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!Clock || !Poison || !Poison->EffectToApply) return false;
    const double Period = Poison->EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f);
    if (!TestTrue(TEXT("shipped poison has a scheduled pulse"), Period > 0.)) return false;
    Clock->SetPaused(true);
    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole(), EMythicEntityIdentityProvenance::AuthoredNPC);
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Target = Fixture.Host(Fighter);
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    if (!Target || !Source) return false;
    auto *ASC = CastChecked<UMythicAbilitySystemComponent>(Target->GetAbilitySystemComponent());
    if (!Registry->ApplyStatusEffect(ASC, Poison, Source, Source)) return false;
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer());
    const auto Groups = ASC->GetActiveEffects(Query);
    if (!TestEqual(TEXT("one active poison group"), Groups.Num(), 1)) return false;
    const auto Group = Groups[0];
    int32 Dispatches = 0;
    const auto OnPulse = ASC->OnPeriodicGameplayEffectExecuteDelegateOnSelf.AddLambda(
        [&](UAbilitySystemComponent *Other, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle Handle) {
            if (Other == Source->GetAbilitySystemComponent() && Handle == Group && Spec.GetContext().GetSourceObject() == Poison) {
                ++Dispatches;
            }
        });
    ON_SCOPE_EXIT { ASC->OnPeriodicGameplayEffectExecuteDelegateOnSelf.Remove(OnPulse); };
    FMythicCondition Before;
    if (!Before.Capture(*ASC) || !TestEqual(TEXT("one real poison group"), Before.Statuses.Num(), 1)) return false;
    const double Due = Before.WrittenAt + Before.Statuses[0].FirstPulse;
    Clock->Restore(Due, true);
    FName Reason;
    FMythicCondition Pending;
    if (!TestFalse(TEXT("a due hit cannot be forgotten"), Pending.Capture(*ASC, &Reason))
        || !TestEqual(TEXT("Values names the unsettled group"), Reason, FName(TEXT("StatusPhaseUnavailable")))) return false;

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    FMythicCondition Saved;
    if (!TestTrue(TEXT("one coherent save at the boundary"), !Writer.IsError() && !Bytes.IsEmpty())
        || !Saved.Capture(*ASC, &Reason) || !TestTrue(TEXT("the capture is settled"), Reason.IsNone())) return false;
    TestEqual(TEXT("save settlement dispatches the due poison hit once"), Dispatches, 1);
    TestTrue(TEXT("the authored poison hit reached GAS"), Saved.Health.Value < Before.Health.Value);
    TestEqual(TEXT("settlement preserves the sampled instant"), Saved.WrittenAt, Due);
    Clock->Restore(Due);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    FMythicCondition After;
    if (!After.Capture(*ASC)) return false;
    TestEqual(TEXT("Clock cannot dispatch the captured hit again"), Dispatches, 1);
    const float ExpectedHealth = FMath::Min(
        Saved.MaxHealth,
        Saved.Health.Value + static_cast<float>(Saved.Health.PerSecond * FMath::Max(0., After.WrittenAt - Saved.WrittenAt)));
    TestEqual(TEXT("only continuous recovery changes Health after settlement"), After.Health.Value, ExpectedHealth, UE_KINDA_SMALL_NUMBER);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusHandoffTest, "Mythic.Population.Handoff.KeepsCondition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusHandoffTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!Clock || !Poison || !Poison->EffectToApply) return false;
    Clock->SetPaused(true);
    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    const auto Other = Fixture.Create(MythicTestIdentity::GuardRole());
    Fixture.Activate(Fighter);
    auto* Target = Fixture.Host(Fighter);
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    auto *Living = Fixture.Living;
    if (!Target || !Source) return false;
    auto *ASC = Target->GetAbilitySystemComponent();
    auto *Attacker = Source->GetAbilitySystemComponent();
    const auto Strike = Attacker->MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Strike)->DamageOrigin = GAS_HIT_NATURALATTACK;
    const auto Hit = Attacker->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Strike);
    if (!Hit.IsValid()) return false;
    Attacker->ApplyGameplayEffectSpecToTarget(*Hit.Data, ASC);
    if (!Registry->ApplyStatusEffect(ASC, Poison, Source, Source) || !Registry->ApplyStatusEffect(ASC, Poison, Source, Source)) return false;
    const double Period = Poison->EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f);
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer());
    const auto Before = ASC->GetActiveEffects(Query);
    if (!TestEqual(TEXT("the attacker owns one poison group"), Before.Num(), 1)) return false;
    const auto *Original = ASC->GetActiveGameplayEffect(Before[0]);
    const int32 Stacks = Original->Spec.GetStackCount();
    const float Damage = Original->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    const double Start = Clock->GetWorldTime();
    Clock->Restore(Start + Period / 2., true);
    if (!Fixture.Release(Fighter)) return false;
    const auto Saved = Fixture.Read(Fighter);
    const auto *Row = Saved.Statuses.FindByPredicate([&](const FMythicStatusSpill &Group) { return Group.Status == Poison->StatusType; });
    if (!TestTrue(TEXT("the wound and status snapshot belong to Mass"), Saved.Health.Value > 0.f
            && Saved.Health.Value < Saved.MaxHealth && Row && Row->Stacks == Stacks && Row->Damage == Damage
            && Row->Source == Source->GetEntityId() && Row->Rolls.IsValid())) return false;
    if (!TestTrue(TEXT("release carries the individual's appetite"), Saved.Needs.Hunger(0.) > 0.f
            && Saved.Needs.Thirst(0.) > 0.f && Saved.Subject == Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Fighter).GetEntityId())) return false;
    TestEqual(TEXT("half a period remains"), Row->FirstPulse, Period / 2., UE_DOUBLE_KINDA_SMALL_NUMBER);
    auto *Borrower = Fixture.Host(Other);
    if (!Borrower) return false;
    TestTrue(TEXT("the same pooled body carries no old poison"), Borrower == Target
        && Borrower->GetAbilitySystemComponent()->GetActiveEffects(Query).IsEmpty());
    auto *BorrowedASC = CastChecked<UMythicAbilitySystemComponent>(Borrower->GetAbilitySystemComponent());
    TestFalse(TEXT("a stale restore cannot target the new occupant"), Saved.Restore(*BorrowedASC));
    auto Stale = Saved;
    TestFalse(TEXT("a stale capture cannot claim the new occupant"), Stale.Capture(*BorrowedASC));
    TestTrue(TEXT("A stale cancellation leaves the borrower's lease intact"),
        Fixture.Release(Fighter) && Living->FindHusk(Other) == Borrower);
    if (!Fixture.Release(Other)) return false;

    const double Elapsed = Period;
    Clock->Restore(Saved.WrittenAt + Elapsed, true);
    int32 Onsets = 0;
    const auto OnApply = ASC->GenericGameplayEventCallbacks.FindOrAdd(TAG_Event_ApplyStatus).AddLambda(
        [&Onsets](const FGameplayEventData *) { ++Onsets; });
    ON_SCOPE_EXIT {
        if (auto *Events = ASC->GenericGameplayEventCallbacks.Find(TAG_Event_ApplyStatus)) Events->Remove(OnApply);
    };
    auto* Restored = Fixture.Host(Fighter, EMythicHuskDemand::Hit);
    if (!Restored || Restored->GetAbilitySystemComponent() != ASC) return false;
    const auto *Survival = ASC->GetSet<UMythicAttributeSet_Survival>();
    if (!Survival) return false;
    TestEqual(TEXT("time outside the body also consumes food"), Survival->GetHunger(), Saved.Needs.Hunger(Elapsed), UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("time outside the body also consumes water"), Survival->GetThirst(), Saved.Needs.Thirst(Elapsed), UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("resume never reapplies onset events"), Onsets, 0);
    const auto After = ASC->GetActiveEffects(Query);
    if (!TestEqual(TEXT("one source group survives"), After.Num(), 1)) return false;
    const auto *Active = ASC->GetActiveGameplayEffect(After[0]);
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Active->Spec.GetContext());
    if (!TestTrue(TEXT("the new handle keeps its source, roll, stack total and branch"), After[0] != Before[0]
            && Active->Spec.GetStackCount() == Stacks && Active->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f) == Damage
            && Context && Context->SourceRolls == Row->Rolls && Context->RollBranch == Row->Branch
            && Context->GetOriginalInstigatorAbilitySystemComponent() == Attacker)) return false;
    TestEqual(TEXT("only the unspent duration resumes"), Active->GetDuration(), static_cast<float>(Row->Remaining - Elapsed), UE_KINDA_SMALL_NUMBER);
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    const float AtFirstPulse = Saved.Health.Read(Row->FirstPulse, Saved.MaxHealth);
    const float Expected = FMath::Min(Saved.MaxHealth, AtFirstPulse - Damage + Saved.Health.PerSecond * static_cast<float>(Elapsed - Row->FirstPulse));
    TestEqual(TEXT("one bodiless pulse changes projected health"), Life->GetHealth(), Expected, UE_KINDA_SMALL_NUMBER);
    const double ResumedAt = Clock->GetWorldTime();
    Clock->Restore(ResumedAt + Row->FirstPulse / 2.);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Living->ServiceHusks(*Fixture.Manager, Clock->GetWorldTime());
    const auto* Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* View = Views ? Views->Find(Fighter) : nullptr;
    if (!TestNotNull(TEXT("The fighter has a public Mass frame"), View)) return false;
    TestEqual(TEXT("Public health agrees to the transport precision"), View->Frame.Vitality,
        UMythicEntityPresentationComponent::QuantizePublicHealthFraction(Life->GetHealth() / Life->GetMaxHealth()));
    const FMythicRateAttribute Recovery{Expected, Saved.Health.PerSecond};
    // The engine can advance a zero-delta tick by the minimum frame time.
    const double SecondsBeforePulse = Clock->GetWorldTime() - ResumedAt;
    TestTrue(TEXT("the sample precedes the next pulse"), SecondsBeforePulse < Row->FirstPulse);
    TestEqual(TEXT("resume never pulses early"), Life->GetHealth(), Recovery.Read(SecondsBeforePulse, Saved.MaxHealth), UE_KINDA_SMALL_NUMBER);
    const auto *BodyLife = UMythicLifeComponent::FindHealthComponent(Restored);
    if (!TestNotNull(TEXT("a resumed body has life"), BodyLife)) return false;
    const int32 BeforePulse = BodyLife->GetStrikeCount();
    TestEqual(TEXT("the earlier strike belongs to the original NPC after swapping bodies"), BeforePulse, 1);
    TestEqual(TEXT("the hit tally passed through Mass"), Saved.StrikesTaken, BeforePulse);
    Clock->Restore(ResumedAt + Row->FirstPulse);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    TestEqual(TEXT("resuming a status cannot count as another strike"), BodyLife->GetStrikeCount(), BeforePulse);
    const double SecondsAfterPulse = Clock->GetWorldTime() - ResumedAt;
    TestTrue(TEXT("the sample spans one pulse"), SecondsAfterPulse >= Row->FirstPulse && SecondsAfterPulse < Row->FirstPulse + Period);
    TestEqual(TEXT("the original phase resumes once"), Life->GetHealth(), Recovery.Read(SecondsAfterPulse, Saved.MaxHealth) - Damage, UE_KINDA_SMALL_NUMBER);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusShieldTest, "Mythic.Combat.Origins.TickShieldParity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusShieldTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!Clock || !Poison || !Poison->EffectToApply) return false;
    Clock->SetPaused(true);
    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    auto *Target = Fixture.Host(Fighter, EMythicHuskDemand::Effect);
    if (!Source || !Target) return false;
    auto *ASC = &Target->Abilities();
    if (!Registry->ApplyStatusEffect(ASC, Poison, Source, Source)) return false;
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer());
    const auto Groups = ASC->GetActiveEffects(Query);
    if (!TestEqual(TEXT("one live poison group"), Groups.Num(), 1)) return false;
    for (const auto *Status : Registry->GetAllStatuses()) {
        const auto *Definition = Status->EffectToApply.GetDefaultObject();
        if (Definition && Definition->Period.GetValueAtLevel(1.f) > 0.f) {
            TestTrue(*FString::Printf(TEXT("%s supports direct damage"), *Status->GetName()), Registry->PaysDamageDirectly(Definition));
        }
    }
    const auto *Effect = ASC->GetActiveGameplayEffect(Groups[0]);
    const float Aggregate = Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    if (!TestTrue(TEXT("a rolled poison tick damages the guard"), Aggregate > 0.f)) return false;

    using Defense = UMythicAttributeSet_Defense;
    ASC->SetNumericAttributeBase(Defense::GetIncomingDamageMultiplierAttribute(), 0.5f);
    ASC->SetNumericAttributeBase(Defense::GetMaxShieldAttribute(), Aggregate);
    ASC->SetNumericAttributeBase(Defense::GetShieldRegenRateAttribute(), 0.f);
    Defense::SeedShield(*ASC, Aggregate / 4.f);
    FMythicCondition Saved;
    if (!Saved.Capture(*ASC) || !TestEqual(TEXT("one saved source"), Saved.Statuses.Num(), 1)) return false;
    const auto &Group = Saved.Statuses[0];
    if (!TestTrue(TEXT("the live target capture reflects the change after application"),
            Group.Incoming == 0.5f && Group.Damage == Aggregate && Group.FirstPulse > 0.)) return false;
    const FMythicStatusProjection Projected(Saved, Group.FirstPulse);
    TestEqual(TEXT("the tick consumes the shield first"), Projected.Shield, 0.f, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("only the remainder reaches health"), Projected.Health,
        Saved.Health.Read(Group.FirstPulse, Saved.MaxHealth) - Aggregate / 4.f, UE_KINDA_SMALL_NUMBER);

    Clock->Restore(Saved.WrittenAt + Group.FirstPulse);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    const auto *Paid = ASC->GetActiveGameplayEffect(Groups[0]);
    TestTrue(TEXT("the live tick bypasses GAS damage and shield modifiers"), Paid && Paid->Spec.ModifiedAttributes.IsEmpty());
    TestEqual(TEXT("the live shield matches the projected balance"), ASC->GetSet<Defense>()->GetShield(), Projected.Shield, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("live health matches the projected balance"), ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(),
              Projected.Health, UE_KINDA_SMALL_NUMBER);

    // Replay the shipped cadence with a full, partial and replenishing shield. Compare the independent
    // pulse-by-pulse result to the batched transfer up to the first lethal event.
    for (const float Regenerated : {0.f, Aggregate / 4.f, Aggregate}) {
        Saved.Shield.Value = Aggregate;
        Saved.Shield.PerSecond = static_cast<float>(Regenerated / Group.Period);
        const FMythicStatusProjection Batched(Saved, Group.Remaining);
        float ExpectedHealth = Saved.Health.Value;
        float ExpectedShield = Saved.Shield.Value;
        double At = 0.;
        int32 Fatal = INDEX_NONE;
        for (double Pulse = Group.FirstPulse; Pulse <= Group.Remaining; Pulse += Group.Period) {
            ExpectedHealth = FMythicRateAttribute{ExpectedHealth, Saved.Health.PerSecond}.Read(Pulse - At, Saved.MaxHealth);
            ExpectedShield = FMythicRateAttribute{ExpectedShield, Saved.Shield.PerSecond}.Read(Pulse - At, Saved.MaxShield);
            At = Pulse;
            const float Cost = Aggregate / 2.f;
            const float Absorbed = FMath::Min(ExpectedShield, Cost);
            if (ExpectedHealth <= Cost - Absorbed) {
                Fatal = 0;
                break;
            }
            ExpectedHealth -= Cost - Absorbed;
            ExpectedShield -= Absorbed;
        }
        if (Fatal == INDEX_NONE) {
            ExpectedHealth = FMythicRateAttribute{ExpectedHealth, Saved.Health.PerSecond}.Read(Group.Remaining - At, Saved.MaxHealth);
            ExpectedShield = FMythicRateAttribute{ExpectedShield, Saved.Shield.PerSecond}.Read(Group.Remaining - At, Saved.MaxShield);
        }
        TestEqual(TEXT("same fatal source"), Batched.LethalGroup, Fatal);
        TestEqual(TEXT("same health at the boundary"), Batched.Health, ExpectedHealth, UE_KINDA_SMALL_NUMBER);
        TestEqual(TEXT("same shield at the boundary"), Batched.Shield, ExpectedShield, UE_KINDA_SMALL_NUMBER);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusLinkTest, "Mythic.Population.Handoff.CachedCaster",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusLinkTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    const auto Other = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Caster = Fixture.Host(Rival);
    if (!Poison || !Caster) return false;
    const auto SourceId = Caster->GetEntityId();
    const auto Guard = Fixture.Create(MythicTestIdentity::GuardRole(), EMythicEntityIdentityProvenance::AuthoredNPC);
    auto* Body = Fixture.Host(Guard);
    if (!Body || !Registry->ApplyStatusEffect(&Body->Abilities(), Poison, Caster, Caster)) return false;
    FMythicCondition Applied;
    if (!Applied.Capture(Body->Abilities()) || Applied.Statuses.Num() != 1) return false;
    // Only the original caster's slot may be free when the other NPC arrives.
    if (!Fixture.Release(Rival)) return false;
    auto* Borrower = Fixture.Host(Other);
    if (!TestTrue(TEXT("The original caster's host now belongs to a different identity"),
        Caster == Borrower && Borrower->GetEntityId() != SourceId)) return false;
    if (!Fixture.Release(Guard)) return false;
    auto* Restored = Fixture.Host(Guard);
    if (!TestTrue(TEXT("The guard retains one Mass identity through a host change"),
        Restored && Restored->GetEntityId() == Applied.Subject && Restored->GetMassSource() == Guard)) return false;
    auto* ASC = &Restored->Abilities();
    FMythicCondition Rebound;
    if (!Rebound.Capture(*ASC) || !TestEqual(TEXT("one status survives link teardown"), Rebound.Statuses.Num(), 1)) return false;
    TestTrue(TEXT("the original typed caster, incident and phase survived without its ASC"),
             Rebound.Statuses[0].Source == SourceId && Rebound.Statuses[0].Rolls.IncidentId == Applied.Statuses[0].Rolls.IncidentId
             && Rebound.Statuses[0].FirstPulse == Applied.Statuses[0].FirstPulse);
    auto *Returned = Fixture.Host(Rival);
    if (!Returned || !Registry->ApplyStatusEffect(ASC, Poison, Returned, Returned)) return false;
    if (!Rebound.Capture(*ASC) || !TestEqual(TEXT("the same caster refreshed its existing group"), Rebound.Statuses.Num(), 1)) return false;
    TestEqual(TEXT("the same source owns both stacks"), Rebound.Statuses[0].Stacks, 2);
    if (!Fixture.Release(Guard)) return false;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusSourcePoolTest, "Mythic.Values.Status.SourceFollowsEntity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusSourcePoolTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!Poison || !Poison->EffectToApply || Poison->EffectToApply.GetDefaultObject()->StackLimitCount < 2) return false;
    const auto Guard = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    const auto Other = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Target = Fixture.Host(Guard);
    auto *Source = Fixture.Host(Rival);
    auto *Living = Fixture.Living;
    if (!Target || !Source) return false;
    auto *ASC = Target->GetAbilitySystemComponent();
    const auto Apply = [&](AMythicNpcHusk *Attacker) { return Registry->ApplyStatusEffect(ASC, Poison, Attacker, Attacker); };
    if (!Apply(Source)) return false;
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Poison->GrantedStateTag.GetSingleTagContainer());
    const auto Before = ASC->GetActiveEffects(Query);
    if (!TestEqual(TEXT("the first NPC owns one group"), Before.Num(), 1)) return false;
    if (!Fixture.Release(Rival)) return false;
    auto *Borrower = Fixture.Host(Other);
    if (!TestTrue(TEXT("A different NPC uses the same ASC"), Borrower == Source && Borrower->GetMassSource() == Other)) return false;
    if (!Apply(Borrower)) return false;
    TestEqual(TEXT("the new occupant owns a separate group"), ASC->GetActiveEffects(Query).Num(), 2);
    const auto *Original = ASC->GetActiveGameplayEffect(Before[0]);
    TestTrue(TEXT("the first group no longer points to the recycled body"), Original
        && !Original->Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent());
    auto *Returned = Fixture.Host(Rival);
    if (!Returned || !Apply(Returned)) return false;
    Original = ASC->GetActiveGameplayEffect(Before[0]);
    TestTrue(TEXT("the first NPC refreshes the original stack on a different body"), Original && Returned != Source
        && Original->Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent() == Returned->GetAbilitySystemComponent()
        && Original->Spec.GetStackCount() == 2 && ASC->GetActiveEffects(Query).Num() == 2);

    const int32 Baseline = Living->GetBodyStatusSpillCount();
    if (!Fixture.Release(Guard)) return false;
    TestEqual(TEXT("the inactive NPC owns one compact spill"), Living->GetBodyStatusSpillCount(), Baseline + 1);
    Fixture.Manager->DestroyEntity(Guard);
    TestEqual(TEXT("permanent removal reclaims its slot without another activation"), Living->GetBodyStatusSpillCount(), Baseline);
    return true;
}

namespace {
enum class EDeadlineCase { Visible, Bleed, Offscreen, Reload, Pinned, World };

bool ExerciseStatusDeadline(FAutomationTestBase &Test, FMythicPoolTestWorld &Fixture, EDeadlineCase Scenario) {
    const bool bReload = Scenario == EDeadlineCase::Reload;
    const bool bFillPool = Scenario == EDeadlineCase::Pinned;
    const bool bWorld = Scenario == EDeadlineCase::World;
    const bool bOffscreen = Scenario == EDeadlineCase::Offscreen || bReload || bFillPool || bWorld;
    const bool bBleed = Scenario == EDeadlineCase::Bleed;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto Meter = bBleed ? EMythicStatusMeter::Bleed : EMythicStatusMeter::Poison;
    const auto *Status = Registry ? Registry->FindStatusByMeter(Meter) : nullptr;
    if (!Clock || !Status || !Status->EffectToApply) return false;
    Clock->SetPaused(true);
    const auto Provenance = EMythicEntityIdentityProvenance::AuthoredNPC;
    auto Guard = Fixture.Create(MythicTestIdentity::GuardRole(), Provenance);
    auto Rival = Fixture.Create(MythicTestIdentity::BanditRole(), Provenance);
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    auto *Target = Fixture.Host(Guard, EMythicHuskDemand::Effect);
    if (!Source || !Target) return false;
    auto *Living = Fixture.Living;
    auto *ASC = &Target->Abilities();
    FMythicCondition Wound;
    auto *Origin = bWorld ? nullptr : Source;
    const auto SourceId = Origin ? Origin->GetEntityId() : FMythicEntityId{};
    if (!Wound.Capture(*ASC) || !Registry->ApplyStatusEffect(ASC, Status, Origin, Origin)) return false;
    const auto Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Status->GrantedStateTag.GetSingleTagContainer());
    const auto Groups = ASC->GetActiveEffects(Query);
    if (!Test.TestEqual(TEXT("one active status group"), Groups.Num(), 1)) return false;
    const auto *Original = ASC->GetActiveGameplayEffect(Groups[0]);
    const float Damage = Original->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    const double Period = Original->Spec.Def->Period.GetValueAtLevel(Original->Spec.GetLevel());
    if (!Test.TestTrue(TEXT("the real effect can cross the death threshold"), Damage > 0.f && Damage < Wound.MaxHealth && Period > 0.)) return false;
    const double Tail = Wound.Health.PerSecond > 0.f ? FMath::Min(Period / 2., Damage / (4. * Wound.Health.PerSecond)) : Period / 2.;
    Clock->Restore(Wound.WrittenAt + Period - Tail, true);
    Wound.WrittenAt = Clock->GetWorldTime();
    Wound.Health.Value = Damage / 2.f;
    if (!Wound.Restore(*ASC)) return false;
    Living->CancelHuskRequest(Guard);
    Living->ServiceHusks(*Fixture.Manager, Clock->GetWorldTime());
    if (!Test.TestNull(TEXT("Mass now owns the wound"), Living->FindHusk(Guard))) return false;
    const auto Saved = Fixture.Read(Guard);
    const auto Deadline = Saved.LethalDeadline();
    if (!Test.TestTrue(TEXT("the pending pulse has one exact lethal deadline"), Deadline.IsSet()
            && FMath::IsNearlyEqual(Deadline.GetValue(), Saved.WrittenAt + Tail, UE_DOUBLE_KINDA_SMALL_NUMBER))) return false;
    const FMythicStatusProjection Projected(Saved, Period);
    if (!Test.TestTrue(TEXT("The projection stops before the killing pulse and keeps its source"),
            Saved.Statuses.IsValidIndex(Projected.LethalGroup) && Projected.Health > 0.f && Projected.Health <= Damage
            && Saved.Statuses[Projected.LethalGroup].Source == SourceId
            && Saved.Statuses[Projected.LethalGroup].bWorldSource == bWorld)) return false;

    Test.TestEqual(TEXT("one pending lethal threshold after release"), Living->GetConditionDeadlineCount(), 1);
    if (bReload) {
        FMythicCondition Attacker;
        if (!Attacker.Capture(Source->Abilities())) return false;
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        Living->SaveLivingWorld(Writer);
        FName Diagnostic;
        auto Frame = Living->PrepareLivingWorld(Bytes, Diagnostic);
        if (!Test.TestTrue(TEXT("preflight and install the live source and released target"), !Writer.IsError()
                && Frame.IsValid() && Living->InstallLivingWorld(*Frame))) return false;
        Fixture.Entities.Reset();
        Test.TestEqual(TEXT("restore replaces the old timer"), Living->GetConditionDeadlineCount(), 1);
        Guard = Fixture.Create(MythicTestIdentity::GuardRole(), Provenance, Saved.Subject);
        Rival = Fixture.Create(MythicTestIdentity::BanditRole(), Provenance, SourceId);
        const auto CheckPressure = [&](FMassEntityHandle Entity, const FMythicCondition &Prior) {
            const auto &Row = Fixture.Manager->GetFragmentDataChecked<FMythicConditionFragment>(Entity);
            const auto Vitals = Living->ReadBodyVitals(Entity, Row, Clock->GetWorldTime());
            const auto &Tuning = MythicEncounter::GetTuning();
            const auto Fight = MythicEncounter::MakeCondition(Vitals, Tuning.Utility.CapabilityExponent, Tuning);
            Test.TestTrue(TEXT("Mass restored the same fighter before the next hit"),
                          !Living->HasHuskDemand(Entity) && Row.Values.Subject == Prior.Subject && Prior.EffectivePressure > 0.f);
            Test.TestEqual(TEXT("Mass keeps combat pressure through a world reload"),
                           Vitals.EffectivePressure, static_cast<double>(Prior.EffectivePressure));
            Test.TestTrue(TEXT("The NPC still contributes strength to the encounter"), Fight.Strength > 0.f);
        };
        CheckPressure(Guard, Saved);
        CheckPressure(Rival, Attacker);
        Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
        if (!Source) return false;
        const auto& Grid = *Living->GetTerritoryGrid();
        auto& Identity = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Guard);
        Identity.bHasSpawnOverride = true;
        Identity.SpawnOverridePos = FVector::ZeroVector;
        Identity.Cell = Grid.WorldToCell(FVector::ForwardVector * Grid.GetCellSize());
        if (!Test.TestTrue(TEXT("The released target left its starting cell"), Identity.Cell != Grid.WorldToCell(Identity.SpawnOverridePos))) return false;
        const auto Rebound = Fixture.Read(Guard);
        if (!Test.TestTrue(TEXT("the new Mass handle owns the wound, needs, attribution and phase"),
                Rebound.Subject == Saved.Subject && Rebound.Health.Value == Saved.Health.Value
                && Rebound.Needs.Hydration.Value == Saved.Needs.Hydration.Value
                && Rebound.Needs.Nourishment.Value == Saved.Needs.Nourishment.Value
                && Rebound.Statuses.Num() == Saved.Statuses.Num() && Rebound.LethalDeadline() == Deadline
                && Rebound.Statuses[Projected.LethalGroup].Source == SourceId)) return false;
    }
    if (bOffscreen && Fixture.Manager->DoesEntityHaveElement<FTransformFragment>(Guard)) {
        Fixture.Manager->RemoveFragmentFromEntity(Guard, FTransformFragment::StaticStruct());
    }
    const auto Cell = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Guard).Cell;
    if (bFillPool) {
        const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Fixture.World->GetNetMode());
        if (!Test.TestEqual(TEXT("The source holds the first hit lease"), Living->NumActiveHusks(), 1)) return false;
        for (int32 Index = 1; Index < Slots; ++Index) {
            if (!Fixture.Host(Fixture.Create(MythicTestIdentity::GuardRole()), EMythicHuskDemand::Hit)) return false;
        }
        if (!Test.TestEqual(TEXT("All slots pinned before the lethal deadline"), Living->NumActiveHusks(), Slots)) return false;
    }
    Clock->Restore(Deadline.GetValue() + (bFillPool ? 0. : Period), true);
    AMythicNpcHusk *Restored = nullptr;
    if (!bOffscreen) {
        Restored = Fixture.Host(Guard, EMythicHuskDemand::Hit);
        if (!Restored) return false;
        ASC = &Restored->Abilities();
        Test.TestEqual(TEXT("applying the restore GE does not kill"), ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(),
                       Projected.Health, UE_KINDA_SMALL_NUMBER);
        Test.TestEqual(TEXT("the live ASC replaced the Mass deadline"), Living->GetConditionDeadlineCount(), 0);
    }
    TWeakObjectPtr<UMythicLifeComponent> VictimLife = UMythicLifeComponent::FindHealthComponent(Restored);
    FDelegateHandle DeathListener;
    int32 DeathCount = 0;
    if (bBleed) {
        if (!Test.TestTrue(TEXT("the resumed NPC has a life owner"), VictimLife.IsValid())) return false;
        DeathListener = VictimLife->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Death) {
            ++DeathCount;
            const auto &Kill = Death.KillContext;
            Test.TestTrue(TEXT("the settled bleed group supplies the cause"),
                Death.Origin == GAS_HIT_PERIODIC && Death.Status == Status->StatusType
                && Kill.CauseTags.HasTagExact(Status->StatusType) && Kill.CauseTags.HasTagExact(Status->GrantedStateTag));
            const auto &Config = GetDefault<UMythicLootSettings>()->PeltQuality;
            Test.TestTrue(TEXT("the bleed state reaches the shipped torn-hide rule"),
                Kill.CauseTags.HasAny(Config.TornCauses)
                && FMythicSkinningRules::BaseTierForKill(Kill, Config) != EMythicYieldQuality::Fine);
            Test.TestEqual(TEXT("the lethal pulse did not count as a strike"), Kill.HitsTaken, 0);
        });
    }
    ON_SCOPE_EXIT {
        if (VictimLife.IsValid() && DeathListener.IsValid()) VictimLife->OnDeathResolved.Remove(DeathListener);
    };
    auto *Attacker = bWorld ? UMythicStatusRegistry::ResolveStatusEffectSourceASC(nullptr, &Source->Abilities()) : &Source->Abilities();
    if (!Attacker) return false;
    int32 Count = 0;
    const auto Event = Attacker->OnPeriodicGameplayEffectExecuteDelegateOnTarget.AddLambda(
        [&](UAbilitySystemComponent *OtherASC, const FGameplayEffectSpec &Spec, FActiveGameplayEffectHandle) {
            if (!OtherASC || Spec.GetContext().GetSourceObject() != Status) return;
            ++Count;
            Test.TestTrue(TEXT("The pulse reached the restored target"), !bOffscreen && OtherASC == ASC);
        });
    ON_SCOPE_EXIT { Attacker->OnPeriodicGameplayEffectExecuteDelegateOnTarget.Remove(Event); };
    Clock->SetPaused(false);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Test.TestEqual(TEXT("Only a target that resumed GAS spends its pulse there"), Count, bOffscreen ? 0 : 1);
    if (bBleed) Test.TestEqual(TEXT("the bleed-out creates one death record"), DeathCount, 1);
    Test.TestEqual(TEXT("no stale deadline can replay it"), Living->GetConditionDeadlineCount(), 0);
    if (bOffscreen) {
        Test.TestNull(TEXT("The off-screen NPC stayed on Mass"), Living->FindHusk(Guard));
        Test.TestEqual(TEXT("The expired group released its spill"), Living->GetBodyStatusSpillCount(), 0);
        if (!Test.TestTrue(TEXT("The world can save the settled death"), Living->CaptureLivingWorld().IsValid())) return false;
        const auto &Record = *Living->GetCausalFabric();
        TArray<FMythicWorldEvent> Events;
        Record.QueryEventsBySubject(Saved.Subject, 0., MAX_dbl, Record.GetCapacity(), Events);
        int32 Deaths = 0;
        for (const auto &EventRow : Events) {
            if (EventRow.EventTag != TAG_WORLD_EVENT_DEATH_PERMANENT || EventRow.VictimEntityId != Saved.Subject) continue;
            ++Deaths;
            Test.TestTrue(TEXT("The final pulse follows the character and retains the original attacker"),
                EventRow.Cell == Cell && EventRow.PerpEntityId == SourceId && EventRow.IncidentId.IsValid());
        }
        const auto *Hazards = Fixture.World->GetSubsystem<UMythicCorpseHazardSubsystem>();
        const AMythicCorpse *Corpse = nullptr;
        if (Hazards) {
            for (const auto &Body : Hazards->GetRegisteredCorpses()) {
                if (Body.IsValid() && Body->GetSourceEntityId() == Saved.Subject) Corpse = Body.Get();
            }
        }
        Test.AddInfo(FString::Printf(TEXT("Offscreen death records %d, GAS pulses %d, ability actors %d, observed %.6f s after deadline"),
            Deaths, Count, Living->NumHusks(), Clock->GetWorldTime() - Deadline.GetValue()));
        Test.TestEqual(TEXT("Exactly one death reached World Record"), Deaths, 1);
        Test.TestTrue(TEXT("The final status determines the harvest without adding an extra strike"),
            Corpse && Corpse->GetKillContext().CauseTags.HasTagExact(Status->StatusType)
            && Corpse->GetKillContext().CauseTags.HasTagExact(Status->GrantedStateTag) && !Corpse->GetKillContext().HitsTaken);
    } else {
        Test.TestTrue(TEXT("the damage execution settles death"), !IsValid(Restored) || Living->FindHusk(Guard) != Restored
            || ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth() <= 0.f);
    }
    return true;
}

bool CheckStatusDeadline(FAutomationTestBase &Test, EDeadlineCase Scenario) {
    const auto Fixture = MakeShared<FMythicPoolTestWorld>();
    if (!Fixture->Open(Test)) return false;
    Fixture->World->BeginPlay();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Fixture, Scenario, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(Test, *Fixture->Game, [&] {
            Test.TestTrue(TEXT("The saved condition settles on its original deadline"), ExerciseStatusDeadline(Test, *Fixture, Scenario));
        });
    }));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBleedOutTest, "Mythic.Combat.KillCause.BleedOut",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBleedOutTest::RunTest(const FString &) {
    return CheckStatusDeadline(*this, EDeadlineCase::Bleed);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusTerminalTest, "Mythic.Population.Handoff.LethalResume",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusTerminalTest::RunTest(const FString &) {
    return CheckStatusDeadline(*this, EDeadlineCase::Visible);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusOffscreenTest, "Mythic.Population.Handoff.LethalOffscreen",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusOffscreenTest::RunTest(const FString &) {
    return CheckStatusDeadline(*this, EDeadlineCase::Offscreen);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldPulseTest, "Mythic.Population.Handoff.LethalWorld",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldPulseTest::RunTest(const FString &) {
    return CheckStatusDeadline(*this, EDeadlineCase::World);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusPoolStudy, "Mythic.GAS.MassExperiment.OffscreenDeadline",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusPoolStudy::RunTest(const FString &) {
    return CheckStatusDeadline(*this, EDeadlineCase::Pinned);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusCheckpointTest, "Mythic.Population.Handoff.LethalAfterLoad",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusCheckpointTest::RunTest(const FString &) {
    return CheckStatusDeadline(*this, EDeadlineCase::Reload);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerConditionCheckpointTest, "Mythic.Persistence.World.PlayerCondition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerConditionCheckpointTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *World = Fixture.World;
    auto *Living = Fixture.Living;
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!Clock || !Registry) return false;
    Clock->SetPaused(true);
    if (!Fixture.SpawnPlayer()) return false;
    auto *Player = Fixture.Player;
    auto *Controller = Fixture.Controller;
    auto *Pawn = Fixture.Pawn;
    auto *ASC = Player->GetMythicAbilitySystemComponent();
    if (!ASC) return false;
    ASC->InitAbilityActorInfo(Player, Pawn);
    using Defense = UMythicAttributeSet_Defense;
    const auto *Life = ASC->GetSet<UMythicAttributeSet_Life>();
    if (!Life) return false;
    ASC->SetNumericAttributeBase(Defense::GetMaxShieldAttribute(), Life->GetMaxHealth());
    FMythicCondition Fresh;
    if (!Fresh.Capture(*ASC) || !Fresh.IsSet() || Fresh.MaxStamina <= 0.f || Fresh.MaxShield <= 0.f) return false;
    auto Wound = Fresh;
    Wound.Health.Value /= 2.f;
    Wound.Stamina.Value = Wound.MaxStamina / 2.f;
    Wound.Shield.Value = Wound.MaxShield / 2.f;
    Wound.Needs.Nourishment.Value /= 2.f;
    Wound.Needs.Hydration.Value /= 2.f;
    const auto *Poison = Registry->FindStatusByMeter(EMythicStatusMeter::Poison);
    const auto Rival = Fixture.Create(MythicTestIdentity::BanditRole());
    auto *Source = Fixture.Host(Rival, EMythicHuskDemand::Hit);
    if (!Poison || !Source || !Wound.Restore(*ASC)) return false;
    auto Cast = Source->GetAbilitySystemComponent()->MakeEffectContext();
    auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Cast);
    const FMythicReactionStep Grant{Source->GetEntityId(), Player->GetPersistentEntityId(),
        {FGuid::NewGuid(), Poison->GetFName(), 0}, GAS_EVENT_DMG_DELIVERED.GetTag().GetTagName()};
    auto SecondItem = Grant;
    SecondItem.Id.Source = FGuid::NewGuid();
    FMythicReactionPath Path;
    if (!Context || !Path.TryAppend(Grant) || !Path.TryAppend(SecondItem)) return false;
    Context->SetReactions(Path);
    if (!Registry->ApplyStatusEffect(ASC, Poison, Source, Source, 0.f, Cast)) return false;
    auto *ControlState = const_cast<Defense *>(ASC->GetSet<Defense>());
    const auto *Freeze = Registry->FindStatusByMeter(EMythicStatusMeter::Freeze);
    const auto *Stun = Registry->FindStatusByMeter(EMythicStatusMeter::Stun);
    if (!TestTrue(TEXT("The status library declares two hard controls"),
        ControlState && Freeze && Stun && Freeze->bHardCrowdControl && Stun->bHardCrowdControl)) return false;
    const auto Controls = FMythicCrowdControlRules::ConfigForTier(GetDefault<UMythicCombatSettings>()->CcEscalationByTier, INDEX_NONE);
    if (Controls.ImmunityTriggerCount > 1 && !ControlState->TryAdmitHardCrowdControl(Freeze->StatusType)) return false;
    for (int32 Index = 0; Index < Controls.ImmunityTriggerCount; ++Index) {
        const bool bAdmitted = ControlState->TryAdmitHardCrowdControl(Stun->StatusType);
        TestEqual(TEXT("The authored trigger grants immunity"), bAdmitted, Index + 1 < Controls.ImmunityTriggerCount);
    }
    FMythicCondition Before;
    if (!Before.Capture(*ASC) || !TestEqual(TEXT("one credited status before departure"), Before.Statuses.Num(), 1)
        || !Living->DetachPlayerCondition(*Player)) return false;
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    if (Writer.IsError() || !Fresh.Restore(*ASC)) return false;
    FName Diagnostic;
    auto Frame = Living->PrepareLivingWorld(Bytes, Diagnostic);
    if (!Frame || !Living->InstallLivingWorld(*Frame)) return false;
    Controller->UnPossess();
    ASC->InitAbilityActorInfo(Player, Player);
    if (!TestTrue(TEXT("login accepts the initial PlayerState avatar"), Living->RestorePlayerCondition(*Player))
        || !TestEqual(TEXT("the saved wound waits for possession"), Life->GetHealth(), Fresh.Health.Value)) return false;
    Controller->Possess(Pawn);
    if (!Living->RestorePlayerCondition(*Player)) return false;
    FMythicCondition After;
    if (!After.Capture(*ASC) || !TestEqual(TEXT("one status survived a world reload"), After.Statuses.Num(), 1)) return false;
    auto ResumedPath = After.Statuses[0].Reactions;
    if (!TestTrue(TEXT("Poison remembers each contributing item after a world reload"),
            ResumedPath.Num() == 2 && !ResumedPath.TryAppend(Grant) && !ResumedPath.TryAppend(SecondItem))) return false;
    auto NextVictim = Grant;
    NextVictim.Other = Source->GetEntityId();
    TestTrue(TEXT("The same item can react to a different target"), ResumedPath.TryAppend(NextVictim));
    TestEqual(TEXT("the world kept health"), After.Health.Value, Before.Health.Value);
    if (Controls.ImmunityTriggerCount > 1) {
        if (!TestEqual(TEXT("The unrelated freeze window survives the reload"), After.Recovery.Controls.Num(), 1)) return false;
        const auto &Window = After.Recovery.Controls[0];
        TestTrue(TEXT("The next freeze builds on the existing window"), Window.Status == Freeze->StatusType
            && Window.Track.TriggersInWindow == 1 && Window.Track.WindowStartTime == Before.WrittenAt);
    }
    if (Controls.ImmuneSeconds > 0.f) {
        TestTrue(TEXT("Temporary immunity survives without resetting its duration"),
            ASC->HasMatchingGameplayTag(GAS_IMMUNE_HARDCC) && After.Recovery.ImmuneUntil > After.WrittenAt
            && After.Recovery.ImmuneUntil <= Before.Recovery.ImmuneUntil + UE_KINDA_SMALL_NUMBER);
    }
    TestEqual(TEXT("the world kept the depleted shield"), After.Shield.Value, Wound.Shield.Value);
    TestEqual(TEXT("the world kept depleted stamina"), After.Stamina.Value, Wound.Stamina.Value);
    TestEqual(TEXT("shield recovery kept its limit"), After.MaxShield, Before.MaxShield);
    TestEqual(TEXT("stamina recovery kept its limit"), After.MaxStamina, Before.MaxStamina);
    auto Corrupt = Before;
    Corrupt.EffectivePressure = 0.f;
    TestTrue(TEXT("A character can have no combat pressure"),
             FMythicConditionCheckpoint::Prepare(Corrupt, Registry, Before.WrittenAt));
    for (const float Value : {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        Corrupt.EffectivePressure = Value;
        TestFalse(TEXT("Invalid combat pressure cannot enter the world"),
                  FMythicConditionCheckpoint::Prepare(Corrupt, Registry, Before.WrittenAt));
    }
    Corrupt.EffectivePressure = Before.EffectivePressure;
    Corrupt.MaxShield = 0.f;
    TestFalse(TEXT("preflight rejects shield above the saved maximum"),
              FMythicConditionCheckpoint::Prepare(Corrupt, Registry, Before.WrittenAt));
    Corrupt.MaxShield = Before.MaxShield;
    Corrupt.MaxStamina = 0.f;
    TestFalse(TEXT("preflight rejects stamina above the saved maximum"),
              FMythicConditionCheckpoint::Prepare(Corrupt, Registry, Before.WrittenAt));
    TestEqual(TEXT("the world kept food"), After.Needs.Nourishment.Value, Before.Needs.Nourishment.Value);
    TestEqual(TEXT("the world kept water"), After.Needs.Hydration.Value, Before.Needs.Hydration.Value);
    const auto &Saved = Before.Statuses[0];
    const auto &Restored = After.Statuses[0];
    TestTrue(TEXT("the source and incident survive the reload"), Saved.Source == Restored.Source
        && Saved.SourceTags == Restored.SourceTags && Saved.Rolls.IncidentId == Restored.Rolls.IncidentId
        && Saved.Rolls.HitIndex == Restored.Rolls.HitIndex && Saved.Activation == Restored.Activation
        && Saved.Branch == Restored.Branch && Saved.Reactions.Num() == Restored.Reactions.Num());
    TestTrue(TEXT("the paid status resumes in the same phase"), Saved.Status == Restored.Status
        && Saved.GrantedState == Restored.GrantedState && Saved.GrantedTags == Restored.GrantedTags
        && Saved.Damage == Restored.Damage
        && Saved.Stacks == Restored.Stacks && Saved.FirstPulse == Restored.FirstPulse
        && Saved.Period == Restored.Period && Saved.Control == Restored.Control);
    if (!Living->RestorePlayerCondition(*Player) || !After.Capture(*ASC)) return false;
    TestEqual(TEXT("a repeated possession cannot duplicate the group"), After.Statuses.Num(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCombatTagDeadlineTest, "Mythic.Population.Handoff.CombatTagDeadline",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatTagDeadlineTest::RunTest(const FString &) {
    FMythicPoolTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Living = Fixture.Living;
    if (!TestNotNull(TEXT("clock and living world exist"), Clock) || !Living) return false;

    const auto *Step = GetDefault<UMythicClockSettings>()->SimulationCadence();
    if (!TestTrue(TEXT("clock has a simulation cadence"),
                  Step && Step->IntervalSeconds > 0.0 && Step->BudgetFor(Fixture.World->GetNetMode()) > 0)) {
        return false;
    }
    const auto DrainClock = [&](double Elapsed) {
        const int32 Frames = FMath::CeilToInt(
            FMath::Max(0.0, Elapsed) / (Step->IntervalSeconds * Step->BudgetFor(Fixture.World->GetNetMode())));
        for (int32 Index = 0; Index <= Frames; ++Index) {
            Fixture.World->Tick(LEVELTICK_All, 0.f);
            if (Living->SimThread) {
                Living->SimThread->FinishDispatchedWork();
            }
        }
    };

    const auto Fighter = Fixture.Create(MythicTestIdentity::GuardRole());
    const auto Other = Fixture.Create(MythicTestIdentity::GuardRole());
    auto *Target = Fixture.Host(Fighter);
    if (!Target) return false;

    auto *Life = UMythicLifeComponent::FindHealthComponent(Target);
    auto *ASC = Target->GetAbilitySystemComponent();
    if (!TestTrue(TEXT("host has life component and ASC"), Life && ASC && Life->CombatTagDuration > 0.f)) {
        return false;
    }

    const double Duration = static_cast<double>(Life->CombatTagDuration);
    Life->MarkInCombat();
    TestTrue(TEXT("MarkInCombat sets GAS.State.InCombat"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    Clock->SetPaused(true);
    const double PausedStart = Clock->GetWorldTime();
    Clock->Restore(PausedStart + Duration + 1.0, true);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    TestTrue(TEXT("paused Clock keeps GAS.State.InCombat active"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    Clock->SetPaused(false);
    DrainClock(Duration + 1.0);
    TestFalse(TEXT("unpausing past the Clock deadline clears GAS.State.InCombat"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    Clock->SetPaused(true);
    const double T0 = Clock->GetWorldTime();
    Life->MarkInCombat();
    TestTrue(TEXT("re-entering combat restores GAS.State.InCombat"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    if (!TestTrue(TEXT("fighter releases back to pool"), Fixture.Release(Fighter))) return false;
    TestFalse(TEXT("pool release clears GAS.State.InCombat immediately"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    const double T1 = T0 + Duration * 0.5;
    Clock->Restore(T1, true);
    auto *Borrower = Fixture.Host(Other);
    if (!TestTrue(TEXT("pool reuses the same body for the matching archetype"),
        Borrower == Target && Borrower->GetMassSource() == Other)) {
        return false;
    }
    auto *BorrowerLife = UMythicLifeComponent::FindHealthComponent(Borrower);
    if (!TestNotNull(TEXT("reused body keeps its life component"), BorrowerLife)) return false;
    BorrowerLife->MarkInCombat();
    TestTrue(TEXT("new occupant enters combat cleanly"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    const double CheckAt = T0 + Duration + 0.5;
    const double ElapsedToCheck = CheckAt - Clock->GetWorldTime();
    Clock->Restore(CheckAt, false);
    DrainClock(ElapsedToCheck);
    TestTrue(TEXT("previous occupant's cancelled deadline cannot clear the borrower's combat state"),
             ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));

    const double ExpireAt = T1 + Duration + 0.5;
    const double ElapsedToExpire = ExpireAt - Clock->GetWorldTime();
    Clock->Restore(ExpireAt, false);
    DrainClock(ElapsedToExpire);
    TestFalse(TEXT("borrower leaves combat once its own Clock deadline elapses"),
              ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));
    return true;
}
#endif
