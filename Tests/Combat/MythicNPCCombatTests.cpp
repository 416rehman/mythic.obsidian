#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"

#include "GAS/MythicCombatComponent.h"
#include "AI/MythicTags_AI.h"
#include "Replication/MythicNpcReplication.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/WorldSettings.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "World/Death/MythicCorpses.h"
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
#include "GAS/MythicEventComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include <limits>
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/NPCs/MythicNPCData.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "Animation/AnimMontage.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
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
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Survival/SurvivalCore.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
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
#include "GAS/Effects/MythicVitalEffect.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicAttributeProvenance.h"
#include "GAS/MythicEffectProjection.h"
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
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "Settings/MythicClockSettings.h"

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
// Worked out by hand, so a mistake in the shipped projection cannot hide in the expected value.
float HealthAfterFirstPulse(const FMythicCondition &Saved, const FMythicStatusSpill &Group, double Elapsed) {
    const float Cost = Group.Damage * Group.Incoming * (1.f - Group.ArmorMitigation);
    const float Shield = Saved.Shield.Read(Group.FirstPulse, Saved.MaxShield);
    const FMythicRateAttribute Struck{Saved.Health.Read(Group.FirstPulse, Saved.MaxHealth) - FMath::Max(0.f, Cost - Shield),
        Saved.Health.PerSecond};
    return Struck.Read(Elapsed - Group.FirstPulse, Saved.MaxHealth);
}

bool ExerciseMovementEffects(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Manager = *Fixture.Manager;
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Slow = Fixture.FindStatus(EMythicStatusMeter::Slow);
    const auto *Stun = Fixture.FindStatus(EMythicStatusMeter::Stun);
    if (!Clock || !Slow || !Stun) return false;
    const auto Entity = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto Speed = [&] { return Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).TopSpeed(); };
    const float FullSpeed = Speed();
    const auto *Combat = GetDefault<UMythicCombatSettings>();
    if (!Test.TestTrue(TEXT("A slow lowers the guard's speed"), MythicMassHit::NpcGivesNpcStatus(Living, Rival, Entity,
            Slow->StatusType, Combat->MaxStatusDurationSeconds) && Speed() > 0.f && Speed() < FullSpeed)) return false;
    const float SlowSpeed = Speed();
    if (!Test.TestTrue(TEXT("Stun stops a slowed guard"), MythicMassHit::NpcGivesNpcStatus(Living, Rival, Entity,
            Stun->StatusType, Combat->MinStatusDurationSeconds) && Speed() == 0.f)) return false;
    const auto Saved = Fixture.Read(Entity);
    const auto *Stop = Saved.Statuses.FindByPredicate([&](const auto &Group) { return Group.GrantedState == Stun->GrantedStateTag; });
    const auto *Walk = Saved.Statuses.FindByPredicate([&](const auto &Group) { return Group.GrantedState == Slow->GrantedStateTag; });
    if (!Test.TestTrue(TEXT("Stun ends before the slow"), Stop && Walk && Stop->Remaining < Walk->Remaining)) return false;
    const auto Boundary = [&] { return Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Entity).SpeedValidUntil; };
    const double Resume = Saved.WrittenAt + Stop->Remaining;
    const double Recover = Saved.WrittenAt + Walk->Remaining;
    Test.TestEqual(TEXT("The first boundary is the end of stun"), Boundary(), Resume);
    MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
    Clock->Restore(Resume);
    Fixture.Activate(Entity);
    Test.TestEqual(TEXT("An NPC that returns during the slow keeps the slowed speed"), Speed(), SlowSpeed);
    Test.TestEqual(TEXT("The remaining slow owns the next speed change"), Boundary(), Recover);
    Clock->Restore(Recover);
    Living.RefreshAgentMovement(Entity, Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity), Clock->GetWorldTime());
    Test.TestEqual(TEXT("The guard recovers without another hit"), Speed(), FullSpeed);
    Test.TestEqual(TEXT("No further check is due"), Boundary(), MAX_dbl);
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMovementEffectsTest, "Mythic.Population.Handoff.MovementEffects",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMovementEffectsTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseMovementEffects);
}

namespace {
struct FMassCombatWorld : FMythicNpcTestWorld {
    FMythicStrikeTarget First;
    FMythicStrikeTarget Bandit;
    float PerHit = 0.f;
    float PerKill = 0.f;
    TWeakObjectPtr<UMythicGA_AbilityWindow> CastWindow;
    uint64 Started = 0;
};

bool BeginEquippedSkill(FAutomationTestBase &Test, FMassCombatWorld &Fixture, const FMythicStrikeTarget &Target) {
    auto *Skills = Fixture.Player->GetSkillComponent();
    auto *ASC = Fixture.Player->GetCombatComponent();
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
    Fixture.IndexTargets();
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
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_DEBUFF_STUNNED));
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_DEBUFF_STUNNED));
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
    auto *ASC = Fixture.Player->GetCombatComponent();
    const auto &Target = Fixture.Bandit;
    const auto &Pose = Fixture.Manager->GetFragmentDataChecked<FTransformFragment>(Target.Entity).GetTransform();
    int32 Openings = 0;
    FGameplayEffectContextHandle Opening;
    bool bSelected = false;
    const auto OnBegin = UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_BEGIN).AddLambda([&](const FGameplayEventData *Event) {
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
    const auto BeforeHit = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_PRE).AddLambda([&](const FGameplayEventData *Event) {
        const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (Hit && Hit->MassParticipant && Hit->MassParticipant->Entity == Target.Entity && Hit->MassTarget == Target.Id
            && Event->TargetTags == Hit->MassParticipant->Tags && Event->TargetData.Num() == 1) {
            ++PreHits;
            if (Interrupt.IsValid() && Hit->ActionGroupId == Interrupt) Window->EndAbilityAction(Interrupt);
        }
    });
    int32 Delivered = 0;
    FName Action;
    FGameplayTagContainer DeliveredTags;
    FMythicCondition AtImpact;
    auto &Events = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED);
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
    UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_BEGIN).Remove(OnBegin);
    UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED).Remove(Listener);
    Test.TestEqual(TEXT("A damage listener sees the chosen NPC before impact"), PreHits, 1);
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
    UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_PRE).Remove(BeforeHit);
    Test.TestTrue(TEXT("A pre-hit reaction that ends the action prevents its damage"),
        Interrupt.IsValid() && PreHits == 2 && !Cancelled.bAccepted && Fixture.Read(Target.Entity).Health.Value == After.Health.Value);
    const auto *Stored = FMythicGameplayEffectContext::ExtractEffectContext(Opening);
    if (!Test.TestTrue(TEXT("One paid cast exposes the wounded bandit only during its opening event"),
        Openings == 1 && bSelected && Stored && !Stored->MassParticipant && Window->IsWindowAuthority()
        && Vitals->GetCurrentStamina() < Stamina && Skills->GetCooldownRemaining(Skills->GetSkillInSlot(0)) > 0.f)) return false;
    Test.AddInfo(FString::Printf(TEXT("Equipped Winterbite %s on Mass %.2f -> %.2f, events %d"),
        *Action.ToString(), Before.Health.Value, After.Health.Value, Delivered));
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
    if (!Test.TestTrue(TEXT("Equipping the gear makes Sunder Chant listen"),
            Slot != INDEX_NONE && Inventory.TryTransferToSlot(Item, Slot) && Source->CountListeners(*ASC) == 1)) return false;
    Window->EndAbilityWindow(EMythicAbilityWindowEnd::Completed);
    if (!Test.TestEqual(TEXT("Ending a skill leaves the worn talent listening"), Source->CountListeners(*ASC), 1)) return false;
    const int32 Pack = MythicNpcPossessionTests::FindSlot(Inventory, *Item, EMythicInventorySlotDomain::Carried);
    if (!Test.TestTrue(TEXT("Stowing the gear stops Sunder Chant"),
            Pack != INDEX_NONE && Inventory.TryTransferToSlot(Item, Pack) && Source->CountListeners(*ASC) == 0)) return false;
    if (!Test.TestTrue(TEXT("Sunder Chant stays on the stowed item"), Rolls.Num() == 1 && Rolls[0].TalentDef.Get() == Talent)) return false;
    const auto &Grant = Rolls[0];
    if (!Test.TestTrue(TEXT("Sunder Chant sees the same Mass target once at the end of the skill"),
        Grant.Progress.Num() == 1 && Grant.Progress[0].Event == GAS_EVENT_SKILL_END && Grant.Progress[0].Count == 1)) return false;
    return Test.TestTrue(TEXT("The equipped Blueprint spends one cold hit on the same Mass row"),
        Action == TEXT("BiteSlow") && Delivered == 1 && After.Health.Value < Before.Health.Value);
}

bool ExerciseMassAreaSkill(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture, const FMythicStrikeTarget &Near,
        const FMythicStrikeTarget &Far) {
    Fixture.IndexTargets();

    auto *ASC = Fixture.Player->GetCombatComponent();
    auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Poison) : nullptr;
    if (!ASC || !Poison) return false;
    constexpr int32 Slot = 1;
    auto *Definition = MakeAbilityWindowTestDefinition(Fixture.Game.Get(), FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash")));
    auto *Skill = EquipAbilityTestWindow<UMythicGA_Skill>(*Fixture.Player, *Definition, Slot);
    if (!Test.TestNotNull(TEXT("The area skill is equipped"), Skill)) return false;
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
    auto &Events = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED);
    const auto Listener = Events.AddLambda([&](const FGameplayEventData *Event) {
        const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (!Hit || !Hit->MassParticipant || Hit->DamageOrigin != GAS_HIT_SKILL) return;
        Order.Add(Hit->MassTarget);
        Keys.Add(Hit->HitRolls);
    });
    const auto BeforeNear = Fixture.Read(Near.Entity);
    const auto BeforeFar = Fixture.Read(Far.Entity);
    // Far remembers the player's weapon. Near has to join the fight for an area skill to reach it.
    const auto OpponentOf = [&](const FMythicStrikeTarget &Target) -> FMythicEntityId & {
        return Fixture.Manager->GetFragmentDataChecked<FMythicNpcFightFragment>(Target.Entity).Opponent;
    };
    const auto Earlier = OpponentOf(Near);
    OpponentOf(Near) = Caster;
    const bool bActivated = Fixture.Player->GetSkillComponent()->PressSkill(Slot);
    OpponentOf(Near) = Earlier;
    Events.Remove(Listener);
    Fixture.Player->GetSkillComponent()->ServerEquipSkill(Slot, nullptr);
    Test.AddInfo(FString::Printf(TEXT("Mass skill recipients %d"), Order.Num()));
    if (!Test.TestTrue(TEXT("The area skill activated"), bActivated)
        || !Test.TestTrue(TEXT("Both targets confirm once, nearest first"), Order.Num() == 2 && Order[0] == Near.Id && Order[1] == Far.Id)
        || !Test.TestTrue(TEXT("Each contact has a distinct roll"), Keys[0].IsValid() && Keys[1].IsValid() && Keys[0] != Keys[1])) return false;
    const auto Paid = [&](const FMythicStrikeTarget &Target, const FMythicCondition &Before, int32 Index) {
        const auto After = Fixture.Read(Target.Entity);
        const auto *Group = After.Statuses.FindByPredicate([&](const auto &Row) {
            return Row.Status == Poison->StatusType && Row.Source == Caster;
        });
        Test.AddInfo(FString::Printf(TEXT("Mass skill target %d health %.2f -> %.2f, poison %d"), Index,
            Before.Health.Value, After.Health.Value, Group ? Group->Stacks : 0));
        return Test.TestTrue(TEXT("The NPC took damage"), After.Health.Value < Before.Health.Value)
            && Test.TestTrue(TEXT("The follow-up status belongs to this hit"), Group && Group->Rolls == Keys[Index]);
    };
    return Paid(Near, BeforeNear, 0) && Paid(Far, BeforeFar, 1);
}

bool EquipResidentWeapon(FMythicNpcTestWorld &Fixture, const FMythicStrikeTarget &Bandit, const FMythicCreateItemRequest &Request) {
    const auto *Resident = Fixture.Living->GetPersistentNPCRegistry()->FindNpcInventory(Bandit.Id);
    if (!Resident || !Resident->Gear) return false;
    const FGuid Current = Resident->Gear->WeaponId;
    const auto Result = Fixture.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
    if (!Result.IsSuccess()) return false;
    const bool bReplaced = FMythicResidentInventoryEdit::Apply(*Fixture.Living, Bandit.Id, [&](auto Layout) {
        auto *Slot = Layout.FindByPredicate([&](const auto &Row) {
            return Row.SlottedItemInstance && Row.SlottedItemInstance->GetItemInstanceGuid() == Current;
        });
        if (!Slot || !Slot->AcceptsType(*Result.Item)) return false;
        Slot->SlottedItemInstance = Result.Item.Get();
        return true;
    });
    return bReplaced && Fixture.Living->MassCombat().CanReceive(*Fixture.Manager, Bandit)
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
    auto *ASC = Fixture.Player->GetCombatComponent();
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
        auto &Callbacks = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED);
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
        UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED).Remove(Listener);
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
    UMythicEventComponent::Send(*ASC, Report);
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
    if (!Test.TestTrue(TEXT("The same items survive a reload"),
        !Condition.IsEmpty() || Original == Resident->InventorySnapshot)) return false;

    Fixture.First = First;
    return BeginEquippedSkill(Test, Fixture, Bandit);
}

UMythicRuneDefinition *SocketCombatRune(AMythicPlayerState &Player, FName Name) {
    auto *Runes = Player.GetRuneComponent();
    auto *Rune = FindRuneAbilityTestDefinition(Name);
    if (!Rune || !Runes) return nullptr;
    if (Rune->RequiredTag.IsValid()) UMythicTagComponent::Add(*Player.GetCombatComponent(), FGameplayTagContainer(Rune->RequiredTag));
    Runes->ServerEquipRune(0, Rune);
    return Runes->GetRuneInSlot(0) == Rune && Runes->GetActiveRune(0) ? Rune : nullptr;
}

UMythicItemInstance *EquipGuardWeapon(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture, FMythicCreateItemRequest &Request) {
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

bool ExerciseLandingRune(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture, bool bEquipped) {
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
    Fixture.IndexTargets();

    auto *ASC = Player.GetCombatComponent();
    int32 Hits = 0;
    MythicCombat::FHitRollKey Roll;
    const auto Listener = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED).AddLambda(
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
    UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED).Remove(Listener);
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
            Protected.HealthFraction == Safe.HealthFraction && !Protected.Tags.HasTag(GAS_DEBUFF_STUNNED));
}

bool ExerciseResidentStrike(FAutomationTestBase &Test, FMassCombatWorld &Fixture) {
    auto &Manager = *Fixture.Manager;
    auto &Living = *Fixture.Living;
    auto *ASC = Fixture.Player->GetCombatComponent();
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
    if (!Test.TestTrue(TEXT("focus shows the returning fighter's recorded pressure"),
        Public.AssessmentInputs.bAssessmentPermitted && Recorded.EffectivePressure > 0.f
        && Public.AssessmentInputs.SubjectEffectivePressure == Recorded.EffectivePressure)) return false;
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
    Fixture.IndexTargets();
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
            && Test.TestTrue(TEXT("The Mass attack releases its turn"), !Brain->GetEngagements().Holds(Bandit.Id));
    };
    if (!Strike(Other)) return false;
    const auto Result = Fixture.Read(Rival);
    Test.AddInfo(FString::Printf(TEXT("Mass weapon %s against resident %.2f/%.2f, contacts %d"),
        *GetNameSafe(Blade->AttackConfig.AttackMontage.Get()), Result.Health.Value, Result.MaxHealth, Result.StrikesTaken));
    if (!Test.TestTrue(TEXT("The axe hit the guard once"), Result.StrikesTaken == 1
        && Result.Health.Value < Result.MaxHealth)) return false;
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
    const auto OnStatus = UMythicEventComponent::On(*ASC, TAG_Event_ApplyStatus).AddLambda(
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
    UMythicEventComponent::On(*ASC, TAG_Event_ApplyStatus).Remove(OnStatus);
    if (!Test.TestTrue(TEXT("Another NPC's poison leaves the selected group removable"), bOther)
        || !Test.TestTrue(TEXT("Refreshing the selected group invalidates the old cleanse"), bApplied && !Choice->Consume().bRemoved)) return false;
    if (!Test.TestTrue(TEXT("Each player status event identifies the NPC that applied that stack"),
        bApplied && Sources == TArray<FMythicEntityId>{Bandit.Id, First.Id, Bandit.Id})) return false;
    const auto Store = FMythicVitalSchedule::ForStatus(*ASC);
    if (!Test.TestTrue(TEXT("Poison lives on the player's Mass generation"),
        Store && UMythicTagComponent::Has(ASC, Poison->GrantedStateTag))) return false;
    const auto ReadStatus = [&](const UMythicStatusEffectDefinition &Definition, const FMythicEntityId &Applier) {
        FMythicTimedStatus Match;
        Store->VisitStatuses(*ASC, [&](const FMythicTimedStatus &Status) {
            const auto &Spec = *Status.Spec.Data;
            const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
            if (!Context || Context->GetSourceObject() != &Definition || Context->StatusSource != Applier) return;
            Test.TestTrue(TEXT("A source has exactly one group with no borrowed component"),
                !Match.Handle.IsValid() && !Context->GetSource()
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
        && ReadPoison(First.Id).Handle == OtherPoison.Handle && UMythicTagComponent::Count(*ASC, Poison->GrantedStateTag) == 1)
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
        && ReadPoison(First.Id).Handle == OtherPoison.Handle)) return false;
    UMythicStatusRegistry::RemoveGrantedStatuses(*ASC, Poison->GrantedStateTag);
    if (!Test.TestTrue(TEXT("A single cleanse by tag releases both sources and the last tag"),
        !UMythicTagComponent::Has(ASC, Poison->GrantedStateTag) && !ReadPoison(Bandit.Id).Handle.IsValid()
        && !ReadPoison(First.Id).Handle.IsValid())) return false;

    const auto *Slow = Statuses->FindStatusByMeter(EMythicStatusMeter::Slow);
    const auto *Weaken = Statuses->FindStatusByMeter(EMythicStatusMeter::Weaken);
    const auto *Movement = Fixture.Pawn->GetCharacterMovement();
    if (!Slow || !Weaken || !Movement) return false;
    const auto Speed = Movement->MaxWalkSpeed;
    const auto CheckSpeed = [&] {
        const float Factor = Statuses->GetControlReductionMultiplier(ASC, Slow->GrantedStateTag, 0.f);
        return Test.TestTrue(TEXT("Walking speed follows the remaining Slow groups"),
            FMath::IsNearlyEqual(Movement->MaxWalkSpeed, Speed * Factor, UE_KINDA_SMALL_NUMBER));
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
        && UMythicTagComponent::Count(*ASC, Weaken->GrantedStateTag) == 1 && Store->RemoveStatus(*ASC, BothWeak.Handle)
        && !UMythicTagComponent::Has(ASC, Weaken->GrantedStateTag))) return false;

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
    auto &Events = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_RECEIVED);
    const auto Listener = Events.AddLambda([&](const FGameplayEventData *Event) {
        if (!Event) return;
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        if (Context && Context->StatusSource == Bandit.Id && Context->MassTarget == Bandit.Id
            && Context->MassParticipant && Context->MassParticipant->Entity == Entity && Context->HitRolls.IsValid()
            && !Context->GetSource()) {
            Test.TestTrue(TEXT("The hit keeps its authored weapon and attack tags for reactions"),
                Context->MassSource && Event->InstigatorTags.HasAllExact(Context->MassSource->Weapon)
                && Event->InstigatorTags.HasAllExact(Context->ActionFacets)
                && Event->OptionalObject == MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject());
            ++Received;
            Receipt = Event->ContextHandle;
        }
    });
    const bool bResolved = Strike(PlayerTarget);
    UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_RECEIVED).Remove(Listener);
    const auto *After = FMythicGameplayEffectContext::ExtractEffectContext(Receipt);
    Test.AddInfo(FString::Printf(TEXT("Mass weapon against player %.2f -> %.2f, events %d"),
        Health, Life->GetHealth(), Received));
    if (!bResolved || !Test.TestTrue(TEXT("The player received a hit from the same resident"),
        Received == 1 && After && !After->MassParticipant && !After->MassSource && After->StatusSource == Bandit.Id
        && (Life->GetHealth() < Health || After->ResolvedDamage.ShieldAbsorbed > 0.f))) return false;

    Life->ServerSetHealthFraction(1.f);
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    const auto *Counter = SocketCombatRune(*Fixture.Player, TEXT("Rune_Riposte"));
    if (!Test.TestNotNull(TEXT("The character sockets a counterattack"), Counter)) return false;
    auto *Runes = Fixture.Player->GetRuneComponent();
    const auto State = [&] { return Runes->GetRuneHudState(0); };
    if (!Test.TestTrue(TEXT("The new rune sees Fortify already held"), State() == EMythicRuneHudState::Active)) return false;
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    Test.TestTrue(TEXT("One remaining source keeps the guard"), State() == EMythicRuneHudState::Active);
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    Test.TestTrue(TEXT("The last source ends the guard"), State() == EMythicRuneHudState::Hidden);
    const float Guarded = Life->GetHealth();
    int32 Replies = 0;
    const auto Reply = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED).AddLambda(
        [&](const FGameplayEventData *Event) {
            const auto *Hit = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
            if (Hit && Hit->DamageOrigin == GAS_HIT_RUNE && Hit->GetSourceObject() == Counter && Hit->MassTarget == Bandit.Id
                && Hit->MassParticipant && Hit->MassParticipant->Entity == Entity && Hit->GetReactions().Num() == 1) {
                CounterLoss += Hit->ResolvedDamage.HealthLost;
                ++Replies;
            }
        });
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    const bool bBlocked = Strike(PlayerTarget);
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_DELIVERED).Remove(Reply);
    Runes->ServerUnequipRune(0);
    Test.AddInfo(FString::Printf(TEXT("Riposte responses %d, counter loss %.2f, player %.2f -> %.2f"), Replies, CounterLoss, Guarded, Life->GetHealth()));
    if (!Test.TestTrue(TEXT("The parry protects the wearer and hits the same Mass attacker once"),
        bBlocked && Replies == 1 && CounterLoss > 0.f && Guarded == Life->GetHealth())) return false;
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
    Test.AddInfo(FString::Printf(TEXT("Poison kill recovery %.3f, roll %.3f"), Restored, PerKill));
    return Test.TestEqual(TEXT("The delayed kill earns life once without another hit"), Restored, PerKill, UE_KINDA_SMALL_NUMBER);
}

bool ExerciseMassStrike(FAutomationTestBase &Test, FMassCombatWorld &Fixture) {
    UWorld &World = *Fixture.World;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    auto *Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Clock || !Brain || !Living.GetTerritoryGrid()) return false;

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
        || !Test.TestTrue(TEXT("The hunter commits"), Combat.Start(Manager, Source, Victim))) return false;

    Clock->Restore(Start + (*Hunter)->Body.StrikeDuration() + GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds);
    Combat.Advance(Manager, *Brain, Clock->GetWorldTime());
    const auto Wounded = Fixture.Read(Target);
    Test.AddInfo(FString::Printf(TEXT("Mass combat %s -> %s health %.2f/%.2f shield %.2f/%.2f"),
        *(*Hunter)->Profile.KindTag.ToString(), *(*Prey)->Profile.KindTag.ToString(), Wounded.Health.Value, Wounded.MaxHealth,
        Wounded.Shield.Value, Wounded.MaxShield));
    return Test.TestTrue(TEXT("Health or shield spent belongs to the struck Mass identity"),
            Wounded.Subject == Victim.Id && Wounded.MaxHealth > 0.f
            && (Wounded.Health.Value < Wounded.MaxHealth || Wounded.Shield.Value < Wounded.MaxShield))
        && Test.TestTrue(TEXT("Recovery releases the attack turn"), !Brain->GetEngagements().Holds(Id, Victim.Id))
        && ExerciseMassWeaponHit(Test, Fixture, {Source, Id}, Victim, Wounded);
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
            TestTrue(TEXT("The Mass strike resolves"), ExerciseMassStrike(*this, *Fixture));
        });
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture] {
        if (!Fixture->CastWindow.IsValid()) return true;
        if (GFrameCounter == Fixture->Started) return false;
        if (!TestTrue(TEXT("Winterbite reaches the bandit after windup"), FinishEquippedSkill(*this, *Fixture))) return true;
        TestTrue(TEXT("The returning bandit fights"), ExerciseResidentStrike(*this, *Fixture));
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
    const auto Fixture = MakeShared<FMythicNpcTestWorld>();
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
            auto &System = *Fixture->Player->GetCombatComponent();
            Player.ServerSetWeaponDefense(Resident->Gear->WeaponId);
            TestFalse(TEXT("A player cannot borrow the NPC weapon"), UMythicTagComponent::Has(&System, GAS_STATE_GUARDING));
            Player.ServerSetWeaponDefense(Id);
            Combat.Defend(Manager, Npc, true);
            MythicMassCombat::FEventTarget Target;
            TestTrue(TEXT("Both defend with the same buffs"),
                Combat.HasAction(Entity) && Combat.Describe(Manager, Npc, Target)
                && Target.Tags.HasTagExact(GAS_STATE_GUARDING) && Target.Tags.HasAllExact(Guard->GrantedTags)
                && UMythicTagComponent::Has(&System, GAS_STATE_GUARDING) && UMythicTagComponent::Read(&System).HasAll(Guard->GrantedTags));
            Player.ServerSetWeaponDefense({});
            TestTrue(TEXT("Releasing one weapon leaves the other defending"),
                !UMythicTagComponent::Has(&System, GAS_STATE_GUARDING) && Combat.HasAction(Entity));
            Player.ServerSetWeaponDefense(Id);
            const int32 Pack = MythicNpcPossessionTests::FindSlot(Inventory, *Item, EMythicInventorySlotDomain::Carried);
            TestTrue(TEXT("Putting the weapon away ends the hold"),
                UMythicTagComponent::Has(&System, GAS_STATE_GUARDING) && Pack != INDEX_NONE && Inventory.TryTransferToSlot(Item, Pack)
                && !UMythicTagComponent::Has(&System, GAS_STATE_GUARDING));
            Combat.Defend(Manager, Npc, false);
            TestTrue(TEXT("Leaving support releases the NPC guard"), !Combat.HasAction(Entity)
                && Combat.Describe(Manager, Npc, Target) && !Target.Tags.HasTagExact(GAS_STATE_GUARDING));
            Player.ServerSetWeaponDefense(Id);
            TestFalse(TEXT("A stale press cannot guard with the stowed weapon"), UMythicTagComponent::Has(&System, GAS_STATE_GUARDING));
        });
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassExposureTest, "Mythic.Arch.Combat.Status.MassWorldExposure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicMassExposureTest::RunTest(const FString &) {
    const auto Fixture = MakeShared<FMythicNpcTestWorld>();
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
            auto *ASC = Fixture->Player->GetCombatComponent();
            const auto Entity = Fixture->Create(MythicTestIdentity::BanditRole());
            Manager.AddTagToEntity(Entity, FMythicDebugNpcTag::StaticStruct());
            Fixture->Activate(Entity);
            Fixture->IndexTargets();
            const FMythicStrikeTarget Npc{Entity, Fixture->Read(Entity).Subject};
            const auto &Ages = FMythicCorpseConfig::Get().StageAges;
            const double Early = Ages[static_cast<int32>(Config.DiseaseStartStage) - 1];
            const auto Strong = Fixture->LayBody();
            Clock->Restore(Clock->GetWorldTime() + Ages.Last() - Early);
            const auto Weak = Fixture->LayBody();
            Clock->Restore(Clock->GetWorldTime() + Early);
            const auto *Disease = Hazards->Disease.Get();
            if (!TestTrue(TEXT("Both bodies start the disease"), Strong.IsValid() && Weak.IsValid() && Disease)) return;
            FMythicCombatQueryFilter Filter;
            Filter.bRequireAbilityTarget = true;
            TArray<FMythicCombatQueryHit> Nearby;
            FMythicCombatQueryResolver::QuerySphere(World, Living.GetCorpses()->Find(Strong)->GetLocation(), Config.DiseaseRadius, Filter, Nearby);
            const auto *Player = Nearby.FindByPredicate([&](const auto &Hit) { return Hit.Actor.Get() == Fixture->Pawn; });
            const auto *Bandit = Nearby.FindByPredicate([&](const auto &Hit) { return Hit.MassEntity == Entity; });
            if (!TestTrue(TEXT("The player's grid and collision hits share one pawn while the bandit stays in Mass"),
                    Nearby.Num() == 2 && Player && Player->Kind == EMythicCombatQueryHitKind::Actor
                    && Bandit && Bandit->Kind == EMythicCombatQueryHitKind::MassEntity)) return;
            const auto Sample = [&](const FMythicEntityId &Expected) {
                const auto &Bodies = *Living.GetCorpses();
                const auto Level = FMythicCorpseHazardRules::DiseaseSeverity(static_cast<int32>(Bodies.GetStage(*Bodies.Find(Expected))), Config);
                Hazards->TickHazards();
                TArray<FMythicPlayerEffect> Held;
                if (const auto Effects = FMythicVitalSchedule::ForStatus(*ASC)) {
                    Effects->VisitEffects(*ASC, [&](const FMythicPlayerEffect &Effect) {
                        if (Effect.Definition == Disease->EffectToApply.GetDefaultObject()) Held.Add(Effect);
                    });
                }
                const auto *Active = Held.Num() == 1 ? &Held[0] : nullptr;
                const auto Saved = Fixture->Read(Entity);
                AddInfo(FString::Printf(TEXT("Exposure severity %.2f, player %.2f, NPC groups %d, healing %.3f"),
                    Level, Active ? Active->Level : 0.f, Saved.Statuses.Num(), Saved.Health.PerSecond));
                if (!TestTrue(TEXT("One player penalty from the strongest nearby source"), Active && Active->Level == Level)
                    || !TestEqual(TEXT("One Mass penalty in the overlapping fields"), Saved.Statuses.Num(), 1)) return false;
                const auto &Group = Saved.Statuses[0];
                return TestTrue(TEXT("The world owns one renewable status"), Group.bWorldSource
                    && !Group.Source.IsValid() && Group.Status == Disease->StatusType && Group.Level == Level
                    && Group.Stacks == 1 && Group.Remaining == Hazards->DiseaseDurationSeconds && Group.Rolls.IsValid()
                    && Living.MassCombat().CanReceive(Manager, Npc));
            };
            if (!Sample(Strong)) return;
            const float StrongRate = Fixture->Read(Entity).Health.PerSecond;
            Living.GetCorpses()->Remove(Strong);
            if (!Sample(Weak)) return;
            Living.GetCorpses()->Remove(Weak);
            const auto Saved = Fixture->Read(Entity);
            TestTrue(TEXT("Lower severity restores part of the NPC's healing rate"), Saved.Health.PerSecond > StrongRate);
            MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
            Fixture->Activate(Entity);
            MythicMassCombat::FEventTarget Snapshot;
            TestTrue(TEXT("The penalty follows the NPC across cells after the corpse is gone"),
                Living.MassCombat().Describe(Manager, Npc, Snapshot) && Snapshot.Tags.HasTagExact(Disease->GrantedStateTag));
            Clock->Restore(Saved.WrittenAt + Saved.Statuses[0].Remaining);
            TestTrue(TEXT("Expiry clears the penalty"),
                Living.MassCombat().Describe(Manager, Npc, Snapshot) && !Snapshot.Tags.HasTagExact(Disease->GrantedStateTag));
        });
    }));
    return true;
}

namespace {
using namespace UE::MassAbilities;

struct FNaturalStrikeStudy {
    FMythicNpcTestWorld &Fixture;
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
        const FMassAbilityStat Parameters[]{{GAS_SETBYCALLER_RANGE, Reach}};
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
    FMythicNpcTestWorld Fixture;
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
    return TestTrue(TEXT("The same action samples the live Mass target"), Study.Project(GuardTarget, GuardHits));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOutcomeGearTest, "Mythic.GAS.MassExperiment.OutcomeGear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOutcomeGearTest::RunTest(const FString &) {
    using namespace UE::MassAbilities;
    FMythicNpcTestWorld Fixture;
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
    return true;
}

namespace {
bool ExerciseVitality(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Clock || !Views) return false;
    const auto Entity = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto *View = Views->Find(Entity);
    if (!Test.TestTrue(TEXT("The public frame belongs to the guard"),
        View && View->Frame.Instance.IsValid() && Views->Resolve(View->Frame.Instance) == Entity)) return false;
    const auto Instance = View->Frame.Instance;

    const auto &Identity = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto *Origin = MythicNpcSpawner::ResolveOrigin(Living, Identity);
    const auto *Kind = Living.FindKind(Identity.GetKindTag());
    if (!Origin || !Kind) return false;
    const float HealthScale = Kind->MakeCombatSpec(FMythicNPCData::ForCombat(Identity, Origin->CombatLevel), false)
        .ScalingFor(*Fixture.World).HealthMult;
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Hit = MythicMassHit::NpcHitsNpc(Living, Rival, Entity, 100.f);
    const auto Wounded = Fixture.Read(Entity);
    Test.AddInfo(FString::Printf(TEXT("Guard %.2f/%.2f health at scale %.3f, hit %.2f of %.2f"), Wounded.Health.Value,
        Wounded.MaxHealth, HealthScale, Hit.Dealt, Hit.Attempted));
    if (!Test.TestTrue(TEXT("The guard survives a real hit"), Hit.Lost > 0.f && !Hit.bKilled)) return false;
    Test.TestTrue(TEXT("Scaling multiplies the 650 health that 500 and 10 Strength give before gear"),
        HealthScale > 0.f && Wounded.MaxHealth >= 650.f * HealthScale - .01f);
    Test.TestEqual(TEXT("A new guard starts at its full health"), Wounded.Health.Value, Wounded.MaxHealth - Hit.Lost, .01f);
    Test.TestTrue(TEXT("Armor reduces the hit"), Hit.Dealt < Hit.Attempted);

    auto &Row = Fixture.Manager->GetFragmentDataChecked<FMythicConditionFragment>(Entity);
    Row.Values.Health.Value = Wounded.MaxHealth / 2.f;
    const float Rate = Row.Values.Health.PerSecond;
    if (!Test.TestTrue(TEXT("The wounded guard regenerates"), Rate > 0.f)) return false;
    const double Step = Wounded.MaxHealth * UMythicEntityPresentationComponent::DequantizePublicHealthFraction(1) * 2. / Rate;
    const auto Later = Living.ReadBodyVitals(Entity, Row, Row.Values.WrittenAt + Step);
    Test.TestEqual(TEXT("Health keeps recovering between writes"), Later.HealthFraction,
        .5f + static_cast<float>(Rate * Step / Wounded.MaxHealth), UE_KINDA_SMALL_NUMBER);

    const float LastHit = GetDefault<UMythicCombatSettings>()->MinChipDamage;
    if (!Test.TestTrue(TEXT("The smallest hit can finish the guard"), LastHit > 0.f && LastHit < Wounded.MaxHealth)) return false;
    Row.Values.Health.Value = LastHit;
    Row.Values.Shield.Value = 0.f;
    const auto Kill = MythicMassHit::NpcHitsNpc(Living, Rival, Entity, 100.f);
    Test.TestTrue(TEXT("The last hit kills the guard"), Kill.bKilled && Fixture.Manager->DoesEntityHaveElement<FMythicDeadTag>(Entity));
    const auto *Body = Views->FindView(Instance);
    Test.TestTrue(TEXT("Death immediately turns the living row into a body"), Body && Body->Frame.IsBody() && !Body->Frame.Vitality);
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNPCCommittedVitalityTest, "Mythic.Combat.NPCCommittedVitality",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNPCCommittedVitalityTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseVitality);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldBoundaryDeathTest, "Mythic.Combat.KillZ.RecordsDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldBoundaryDeathTest::RunTest(const FString &) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    const auto *Rules = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(GAS_HIT_ENVIRONMENT_KILLZ);
    if (!TestTrue(TEXT("the boundary spends health through an unavoidable environmental hit"),
            Rules && !Rules->bInvincibility && !Rules->bTargetModifiers && !Rules->bArmor && !Rules->bShield
            && !Rules->bCountStrike && !Rules->bWearArmor && !Rules->bAllowDown)) return false;
    const auto *WorldSettings = Fixture.World->GetWorldSettings();
    if (!WorldSettings->AreWorldBoundsChecksEnabled() || !Fixture.SpawnPlayer()) return false;
    auto &Body = *Fixture.Pawn;
    const auto Subject = Fixture.Player->GetPersistentEntityId();
    auto *Life = UMythicLifeComponent::FindHealthComponent(&Body);
    if (!Life || !Life->IsInitialized() || !Subject.IsValid()) return false;
    const FVector Ground = Body.GetActorLocation();
    Body.GetCharacterMovement()->StopMovementImmediately();
    Body.Landed(FHitResult());
    UMythicTagComponent::Add(*Body.GetCombatComponent(), FGameplayTagContainer(GAS_BUFF_INVINCIBLE));
    int32 Deaths = 0;
    Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Death) {
        ++Deaths;
        TestTrue(TEXT("The same subject dies"), Death.VictimId == Subject);
        TestFalse(TEXT("No killer for a world boundary"), Death.KillerId.IsValid());
        TestTrue(TEXT("Settlement uses the last landing"), Death.Pose.GetLocation().Equals(Ground));
        TestTrue(TEXT("Terminal environment cause"),
            Death.Origin == GAS_HIT_ENVIRONMENT_KILLZ && Death.KillContext.CauseTags.HasTagExact(Death.Origin));
    });
    FVector Outside = Ground;
    Outside.Z = static_cast<double>(WorldSettings->KillZ) - Body.GetSimpleCollisionHalfHeight();
    if (!Body.SetActorLocation(Outside, false, nullptr, ETeleportType::TeleportPhysics)) return false;
    if (!Deaths) TestFalse(TEXT("The engine detects the boundary"), Body.CheckStillInWorld());
    return TestEqual(TEXT("One death"), Deaths, 1);
}

namespace {
bool ExerciseShove(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    const auto &Settings = *GetDefault<UMythicCombatSettings>();
    UClass *Class = Settings.FallDamageEffect.Get();
    const auto *Effect = Class ? Class->GetDefaultObject<UGameplayEffect>() : nullptr;
    if (!Test.TestTrue(TEXT("the shipped landing uses one recipient execution"), Effect && Effect->Modifiers.IsEmpty()
            && Effect->DurationPolicy == EGameplayEffectDurationType::Instant && Effect->Executions.Num() == 1
            && Effect->Executions[0].CalculationClass == UMythicFixedDamage::StaticClass())
        || Settings.FallCurve.Num() < 2 || !Fixture.SpawnPlayer()) return false;
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto &Target = *Fixture.Pawn;
    auto *ASC = Target.GetCombatComponent();
    auto *Body = UMythicLifeComponent::FindHealthComponent(&Target);
    if (!Clock || !Body || !ASC) return false;
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto Bandit = MythicMassHit::Subject(Living, Rival).Id;
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Shove = [&] {
        const float Before = Body->GetHealth();
        MythicMassHit::NpcHitsPlayer(Living, Rival, Target, 5.f);
        return Body->GetHealth() < Before && Body->ResolveFallSource() == Bandit;
    };
    if (!Test.TestTrue(TEXT("the active strike belongs to the bandit"), Shove())) return false;

    FMythicEntityId Credited;
    const auto Handle = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_RECEIVED).AddLambda([&](const FGameplayEventData *Event) {
        const auto *Context = Event ? FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle) : nullptr;
        if (Context && Context->DamageOrigin == GAS_HIT_FALL) Credited = Context->StatusSource;
    });
    ON_SCOPE_EXIT { UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_RECEIVED).Remove(Handle); };
    const auto Land = [&](float Speed) {
        Target.GetCharacterMovement()->Velocity.Z = -Speed;
        Target.Landed(FHitResult());
    };
    const float Impact = FMath::Lerp(Settings.FallCurve[0].Speed, Settings.FallCurve[1].Speed, .5f);
    const int32 Strikes = Body->GetStrikeCount();
    const float Before = Body->GetHealth();
    Land(Impact);
    Test.TestTrue(TEXT("the player paid for the landing"), Body->GetHealth() < Before);
    Test.TestTrue(TEXT("the last attacker receives fall credit without an actor"), Credited == Bandit);
    Test.TestEqual(TEXT("the landing cannot extend the strike count"), Body->GetStrikeCount(), Strikes);

    Clock->Restore(Clock->GetWorldTime() + Settings.FallCreditSeconds + 1.);
    Test.TestFalse(TEXT("an old strike earns no credit"), Body->ResolveFallSource().IsValid());
    if (!Test.TestTrue(TEXT("a fresh strike earns credit again"), Shove())) return false;
    Body->ServerSetHealthFraction(1.f / Body->GetMaxHealth());
    Land(Settings.FallCurve.Last().Speed);
    return Test.TestTrue(TEXT("a player who falls to their end knows who pushed them"),
        (Body->IsDowned() || Body->IsDead()) && Body->GetLifeState().DownedBy == Bandit);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFallCreditsShoverTest, "Mythic.Combat.Fall.CreditsShover",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFallCreditsShoverTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseShove);
}

namespace {
bool ExerciseGauges(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return false;
    const auto Fighter = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Hit = MythicMassHit::NpcHitsNpc(Living, Rival, Fighter, 100.f);
    auto &Values = Fixture.Manager->GetFragmentDataChecked<FMythicConditionFragment>(Fighter).Values;
    if (!Test.TestTrue(TEXT("a real hit creates a wound and strain for both participants"),
        Hit.Lost > 0.f && !Hit.bKilled && Values.Strain > 0.f && Hit.Strain > 0.f)) return false;
    constexpr int32 Poison = static_cast<int32>(EMythicStatusMeter::Poison);
    const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    Values.Stamina.Value = Values.MaxStamina / 2.f;
    if (!Test.TestTrue(TEXT("spent stamina recovers"), Values.Stamina.PerSecond > 0.f && Decay > 0.f)) return false;
    const double Delay = Values.MaxStamina / (4. * Values.Stamina.PerSecond);
    // Half of the buildup is left when the next hit lands.
    Values.Buildups[Poison] = static_cast<float>(Decay * Delay * 2.);
    const auto Saved = Fixture.Read(Fighter);

    MythicNpcSpawner::ReleaseAgents(*Fixture.Manager, MakeArrayView(&Fighter, 1));
    Clock->Restore(Saved.WrittenAt + Delay);
    const auto &Row = Fixture.Manager->GetFragmentDataChecked<FMythicConditionFragment>(Fighter);
    const auto Rested = Living.ReadBodyVitals(Fighter, Row, Clock->GetWorldTime());
    Test.TestEqual(TEXT("health advances at its own rate"), Rested.HealthFraction,
        Saved.Health.Read(Delay, Saved.MaxHealth) / Saved.MaxHealth, UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("stamina advances without a tick"), Rested.StaminaFraction, .75f, UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("strain fades with world time"), Rested.Strain,
        MythicEncounter::DecayStrain(Saved.Strain, Delay, MythicEncounter::GetTuning()), UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("reading never writes the wound"), Fixture.Read(Fighter).WrittenAt, Saved.WrittenAt);

    Fixture.Activate(Fighter);
    const auto Next = MythicMassHit::NpcHitsNpc(Living, Rival, Fighter, 100.f);
    const auto After = Fixture.Read(Fighter);
    Test.TestEqual(TEXT("the next hit starts from the recovered health"), After.Health.Value,
        Saved.Health.Read(Delay, Saved.MaxHealth) - Next.Lost, UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("buildup decays without a second proc"), After.Buildups[Poison], static_cast<float>(Decay * Delay), .01f);
    return Test.TestEqual(TEXT("both strikes are counted once"), After.StrikesTaken, 2);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicConditionHandoffTest, "Mythic.Population.Handoff.KeepsGauges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicConditionHandoffTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseGauges);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicActiveVitalTest, "Mythic.Values.RateAttribute.ActiveGauges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActiveVitalTest::RunTest(const FString &) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return false;
    Clock->SetPaused(true);
    if (!Fixture.SpawnPlayer()) return false;
    auto *ASC = Fixture.Player->GetCombatComponent();
    auto *Vitals = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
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
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto &Values = UMythicValuesSettings::Get();
    const FSurvivalThresholds Thresholds(Values);
    if (!Clock || !Values.bSurvivalNeedsEnabled) return false;
    Clock->SetPaused(true);
    if (!Fixture.SpawnPlayer()) return false;
    auto *ASC = Fixture.Player->GetCombatComponent();
    const auto Count = [&](const TSoftClassPtr<UGameplayEffect> &Effect) {
        return CountHeldEffects(*ASC, Effect.Get());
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
    if (!TestTrue(TEXT("leaving Mass ends the effect"), ASC->GetStats()->GetModifiers().IsEmpty()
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

    const auto Feed = [&](float Food) {
        auto Levels = ASC->GetSet<UMythicAttributeSet_Survival>()->GetLevels();
        Levels.Nourishment = Food;
        return Vitals->CommitNeeds(Levels);
    };
    const float Fed = Offense->GetOutgoingDamageMultiplier();
    TestTrue(TEXT("hunger lowers the damage dealt"), Feed(0.f) && Count(Values.SurvivalStarvingEffect) == 1
        && Offense->GetOutgoingDamageMultiplier() < Fed);
    TestTrue(TEXT("eating restores the number"), Feed(Needs.MaxNourishment) && Offense->GetOutgoingDamageMultiplier() == Fed);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerEffectStatsTest, "Mythic.GAS.PlayerEffects.MassOwnsStatChanges",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerEffectStatsTest::RunTest(const FString &) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Disease = Registry ? Registry->FindStatus(GetDefault<UMythicWorldSimulationSettings>()->DiseaseStatus) : nullptr;
    if (!Clock || !Disease || !Fixture.SpawnPlayer()) return false;
    Clock->SetPaused(true);
    auto *ASC = Fixture.Player->GetCombatComponent();
    const auto &Config = GetDefault<UMythicWorldSimulationSettings>()->CorpseHazards;
    const auto &Power = UMythicAttributeSet_Offense::GetPowerAttribute();
    const auto &Regen = UMythicAttributeSet_Defense::GetHealthRegenRateAttribute();
    const auto Read = [&](const FGameplayAttribute &Attribute) { return ASC->GetNumericAttribute(Attribute); };
    // Leave room under Power for the worst authored severity.
    float Drain = 0.f;
    const float Severity = FMythicCorpseHazardRules::DiseaseSeverity(FMythicCorpseHazardRules::MaxStageInt, Config);
    const auto *Effect = Disease->EffectToApply.GetDefaultObject();
    const auto *Weakness = Effect->Modifiers.FindByPredicate([&](const auto &Mod) { return Mod.Attribute == Power; });
    if (!TestTrue(TEXT("Disease takes Power"), Weakness
        && Weakness->ModifierMagnitude.GetStaticMagnitudeIfPossible(Severity, Drain) && Drain < 0.f)) return false;
    ASC->SetNumericAttributeBase(Power, Read(Power) - Drain * 2.f);
    ASC->SetNumericAttributeBase(Regen, 100.f);
    const float Before[] = {Read(Power), Read(Regen)};

    const double Duration = GetDefault<UMythicCombatSettings>()->MinStatusDurationSeconds;
    const double Applied = Clock->GetWorldTime();
    FMythicCombatQueryHit Exposed;
    Exposed.Kind = EMythicCombatQueryHitKind::Actor;
    Exposed.Actor = Fixture.Pawn;
    const auto Expose = [&] { return UMythicStatusRegistry::ApplyWorldExposure(*Fixture.World, Exposed, Disease, Severity, Duration); };
    if (!TestTrue(TEXT("a body exposes the player"), Expose()
        && CountHeldEffects(*ASC, Disease->EffectToApply) == 1)) return false;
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
        && Term->TimeRemaining > 0.f && Term->TimeRemaining <= Duration && Term->Context.GetOriginalInstigator() == Fixture.World->GetGameState());
    TestTrue(TEXT("the listed terms add up to the live value"), Breakdown.Base == Before[0] && Breakdown.Evaluated == Read(Power)
        && Breakdown.Stored == Read(Power));

    ASC->SetNumericAttributeBase(Power, Before[0] + 1.f);
    TestEqual(TEXT("new gear stacks with the penalty"), Read(Power), Before[0] + 1.f + Drain, UE_KINDA_SMALL_NUMBER);
    ASC->SetNumericAttributeBase(Power, Before[0]);

    // A client holds no effect to work the number out from, so its screens read the one the server sent.
    const float Sick = Read(Power);
    TestEqual(TEXT("the player is sent the number with the penalty"), UMythicStatComponent::Read(ASC, Power), Sick);
    Fixture.Player->SetRole(ROLE_AutonomousProxy);
    TestTrue(TEXT("a client's breakdown shows that number"), ASC->ReadAttribute(Power, Breakdown) && Breakdown.Stored == Sick);
    Fixture.Player->SetRole(ROLE_Authority);

    Clock->Restore(Applied + Duration * 2.);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    Clock->SetPaused(true);
    TestEqual(TEXT("the penalty ends on time"), CountHeldEffects(*ASC, Disease->EffectToApply), 0);
    TestEqual(TEXT("Power returns"), Read(Power), Before[0]);
    TestEqual(TEXT("healing returns"), Read(Regen), Before[1]);

    const TSubclassOf<UGameplayEffect> Derivation = LoadClass<UGameplayEffect>(nullptr, TEXT("/Game/Mythic/GAS/Derivation/GE_StatDerivation.GE_StatDerivation_C"));
    const auto Schedule = FMythicVitalSchedule::ForStatus(*ASC, true);
    if (!Derivation || !Schedule) return false;
    ASC->SetStartingStats({Derivation});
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

    if (!Expose() || Read(Power) == Before[0]) return false;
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
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *ASC = Fixture.Player->GetCombatComponent();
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
    TestFalse(TEXT("its tags leave too"), UMythicTagComponent::Read(ASC).HasAny(Stride.GetDefaultObject()->GetGrantedTags()));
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
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *ASC = Fixture.Player->GetCombatComponent();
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
    TestTrue(TEXT("a hazard is held on Mass"), CountHeldEffects(*ASC, NoRegen) == 1
        && ASC->GetNumericAttribute(Regen) == 0.f);
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
    TestEqual(TEXT("protection ends it"), ASC->GetNumericAttribute(Regen), Rested);
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_BUFF_FORTIFY));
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
    TestTrue(TEXT("a nearby ally grants the authored effect"), Wait(1) && CountHeldEffects(*ASC, Power) == 1);
    TestEqual(TEXT("each ally adds the configured amount"), ASC->GetNumericAttribute(Strength), Alone + 3.f);
    Friend->SetActorLocation(Body->GetActorLocation() + FVector(Settings.CamaraderieRadius * 4.f, 0., 0.), false, nullptr, ETeleportType::TeleportPhysics);
    TestTrue(TEXT("it ends when the ally leaves"), Wait(0) && ASC->GetNumericAttribute(Strength) == Alone);
    Camaraderie->DestroyComponent();
    return Self && Seat;
}

namespace {
bool ExercisePackWound(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    if (!Living.GetTerritoryGrid()) return false;
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    Request.PackId = Living.AllocatePackId();
    for (const auto &Kind : Living.GetKindDefinitions()) {
        if (Kind->Profile.bFormsPacks && Kind->Profile.Habitat == EMythicNpcHabitat::Wild) {
            Request.Kind = Kind->Profile.KindTag;
            break;
        }
    }
    FMythicNpcSpawn Member;
    if (!Test.TestTrue(TEXT("A wild pack member comes from the shipped catalog"),
            Request.Kind.IsValid() && MythicNpcSpawner::PrepareSpawn(Living, Request, Member))) return false;
    const auto Pack = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(&Member, 1));
    if (Pack.Num() != 1) return false;
    const auto Entity = Pack[0];
    Fixture.Entities.Add(Entity);
    Fixture.Activate(Entity);
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());

    const float Pressure = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entity).EncounterPressure();
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Hit = MythicMassHit::NpcHitsNpc(Living, Rival, Entity, GetDefault<UMythicCombatSettings>()->MinChipDamage);
    if (!Test.TestTrue(TEXT("The attack wounds its target"), Hit.Lost > 0.f && !Hit.bKilled)) return false;
    Test.TestTrue(TEXT("Both participants accumulate strain"), Fixture.Read(Entity).Strain > 0.f && Hit.Strain > 0.f);
    const auto &Injured = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entity);
    Test.TestTrue(TEXT("The wounded member raises the alarm in Mass"),
        Injured.PackId == Request.PackId && Injured.EncounterPressure() > Pressure);
    const auto &Tuning = MythicEncounter::GetTuning();
    return Test.TestTrue(TEXT("The wound raises the risk of a second encounter"),
        MythicEncounter::Assess(0.f, Injured.EncounterPressure(), 1.f, 1.f, Tuning).Risk
        > MythicEncounter::Assess(0.f, Pressure, 1.f, 1.f, Tuning).Risk);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPackWoundTest, "Mythic.LivingWorld.Encounter.PackWound",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPackWoundTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExercisePackWound);
}

namespace {
bool ExerciseHunterNeeds(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Brain = Fixture.World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const auto &Values = UMythicValuesSettings::Get();
    if (!Clock || !Brain || !Living.GetTerritoryGrid() || !Values.bSurvivalNeedsEnabled || Values.HunterHungerPerSecond <= 0.f) return false;
    const auto &Relations = Living.GetKindRelations();
    const auto &Kinds = Living.GetKindDefinitions();
    const auto *Hunter = Kinds.FindByPredicate([&](const auto &Kind) {
        return Kind->Profile.Habitat == EMythicNpcHabitat::Wild && Kind->Body.Strike
            && Relations.Hunts(Relations.Find(Kind->Profile.KindTag));
    });
    const auto *Prey = Hunter ? Kinds.FindByPredicate([&](const auto &Kind) {
        return Kind->Profile.Habitat == EMythicNpcHabitat::Wild
            && Relations.Get(Relations.Find((*Hunter)->Profile.KindTag), Relations.Find(Kind->Profile.KindTag)).Predation > 0.f;
    }) : nullptr;
    if (!Test.TestTrue(TEXT("The catalog has a hunter and its prey"), Hunter && Prey)) return false;

    const double Interval = GetDefault<UMythicClockSettings>()->NpcEcologyInterval();
    Clock->Restore(Clock->GetWorldTime() + Interval);
    const double Birth = Clock->GetWorldTime();
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    FMythicNpcSpawn Spawns[3];
    Request.Kind = (*Hunter)->Profile.KindTag;
    if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Spawns[0])) return false;
    Request.Kind = (*Prey)->Profile.KindTag;
    if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Spawns[1])
        || !MythicNpcSpawner::PrepareSpawn(Living, Request, Spawns[2])) return false;
    const auto Group = MythicNpcSpawner::CreateNpcs(Manager, MakeArrayView(Spawns));
    if (Group.Num() != UE_ARRAY_COUNT(Spawns)) return false;
    Fixture.Entities.Append(Group);
    const auto Entity = Group[0];
    const auto Id = Spawns[0].Identity.GetEntityId();
    const auto Initial = FMythicMetabolism::Initial(Id, true);
    const auto Hunger = [&] {
        float Food = -1.f, Water;
        return Living.ReadNpcNeeds(Entity, Id, Food, Water) ? Food : -1.f;
    };
    Test.TestEqual(TEXT("Time before birth costs no food"), Hunger(), Initial.Hunger(0.), UE_KINDA_SMALL_NUMBER);
    Clock->Restore(Clock->GetWorldTime() + Interval);
    for (const auto Member : Group) Fixture.Activate(Member);
    Test.TestEqual(TEXT("Appetite grows with time alone"), Hunger(), Initial.Hunger(Interval), UE_KINDA_SMALL_NUMBER);
    Fixture.ReloadBody(Entity);
    Test.TestEqual(TEXT("A healthy body from a save still gets hungry"), Hunger(), Initial.Hunger(Interval), UE_KINDA_SMALL_NUMBER);

    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const float Tap = GetDefault<UMythicCombatSettings>()->MinChipDamage;
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto Weaken = [&](FMassEntityHandle Victim) {
        if (MythicMassHit::NpcHitsNpc(Living, Rival, Victim, Tap).Lost <= 0.f) return false;
        auto &State = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Victim).Values;
        State.Shield.Value = 0.f;
        State.Health = {Tap / 2.f, 0.f};
        return true;
    };
    if (!Weaken(Group[2]) || !Test.TestTrue(TEXT("The bandit kills one of the prey"),
        MythicMassHit::NpcHitsNpc(Living, Rival, Group[2], Tap).bKilled)) return false;
    Test.TestEqual(TEXT("Another killer's prey feeds nobody else"), Hunger(), Initial.Hunger(Interval), UE_KINDA_SMALL_NUMBER);

    if (!Weaken(Group[1])) return false;
    const auto Victim = MythicMassHit::Subject(Living, Group[1]);
    FMythicCombatCapsule Bounds;
    if (!Victim.Resolve(*Fixture.World, Bounds)) return false;
    Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform() = FTransform::Identity;
    Manager.GetFragmentDataChecked<FTransformFragment>(Group[1]).GetMutableTransform().SetLocation(
        FVector::ForwardVector * (Bounds.Radius + Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity).Reach * .5));
    auto &Combat = Living.MassCombat();
    Combat.Advance(Manager, *Brain, Clock->GetWorldTime());
    if (!Test.TestTrue(TEXT("The hunter attacks its prey"), Combat.CanStrike(Manager, Entity, Victim)
        && Brain->RequestStrike(Id, Victim.Id, EMythicStrikeRole::Melee, {}) == EMythicEngagementAction::Strike
        && Combat.Start(Manager, Entity, Victim))) return false;
    Fixture.AdvanceTo(Clock->GetWorldTime() + (*Hunter)->Body.StrikeDuration()
        + GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds);
    if (!Test.TestTrue(TEXT("The prey dies"), Manager.DoesEntityHaveElement<FMythicDeadTag>(Group[1]))) return false;
    const float Fed = FMath::Max(0.f, Initial.Hunger(Clock->GetWorldTime() - Birth) - Values.PredationMealFraction);
    Test.TestEqual(TEXT("The kill feeds the hunter one meal"), Hunger(), Fed, UE_KINDA_SMALL_NUMBER);

    MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
    Clock->Restore(Clock->GetWorldTime() + Interval);
    return Test.TestEqual(TEXT("The meal survives travel away from players"), Hunger(),
        FMath::Min(1.f, Fed + static_cast<float>(Interval) * Values.HunterHungerPerSecond), UE_KINDA_SMALL_NUMBER);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHunterHandoffTest, "Mythic.Population.Handoff.HunterNeeds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHunterHandoffTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseHunterNeeds);
}

namespace {
bool ExercisePulses(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Poison = Fixture.FindStatus(EMythicStatusMeter::Poison);
    if (!Clock || !Poison || !Poison->EffectToApply) return false;
    const auto *Effect = Poison->EffectToApply.GetDefaultObject();
    const double Period = Effect->Period.GetValueAtLevel(1.f);
    if (!Test.TestTrue(TEXT("the shipped poison can stack before its first tick"), Period > 0. && Effect->StackLimitCount > 1)) return false;
    const auto Fighter = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto Apply = [&] {
        return MythicMassHit::NpcGivesNpcStatus(Living, Rival, Fighter, Poison->StatusType,
            GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds);
    };
    const double Start = Clock->GetWorldTime();
    if (!Apply()) return false;
    const float Full = Fixture.Read(Fighter).Health.Value;
    Fixture.AdvanceTo(Start + Period / 2.);
    if (!Apply()) return false;
    const auto Stacked = Fixture.Read(Fighter);
    if (!Test.TestTrue(TEXT("both applications share one group"), Stacked.Statuses.Num() == 1 && Stacked.Statuses[0].Stacks == 2)) return false;
    Test.TestEqual(TEXT("neither application damages immediately"), Stacked.Health.Value, Full, UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("a refresh keeps the first pulse on time"), Stacked.WrittenAt + Stacked.Statuses[0].FirstPulse,
        Start + Period, UE_DOUBLE_KINDA_SMALL_NUMBER);
    Fixture.AdvanceTo(Start + Period + .001);
    const auto Once = Fixture.Read(Fighter);
    Test.TestTrue(TEXT("the pulse hurts"), Once.Health.Value < Full);
    Test.TestEqual(TEXT("the pulse pays both stacks once"), Once.Health.Value,
        HealthAfterFirstPulse(Stacked, Stacked.Statuses[0], Once.WrittenAt - Stacked.WrittenAt), .01f);
    Fixture.AdvanceTo(Start + Period + .002);
    Test.TestEqual(TEXT("the same pulse cannot pay twice"), Fixture.Read(Fighter).WrittenAt, Once.WrittenAt);
    Fixture.AdvanceTo(Start + Period * 2. + .001);
    const auto Twice = Fixture.Read(Fighter);
    return Test.TestEqual(TEXT("the next pulse comes one period later"), Twice.Health.Value,
        HealthAfterFirstPulse(Once, Once.Statuses[0], Twice.WrittenAt - Once.WrittenAt), .01f);
}

bool ExercisePulseOnSave(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Poison = Fixture.FindStatus(EMythicStatusMeter::Poison);
    if (!Clock || !Poison) return false;
    constexpr auto Authored = EMythicEntityIdentityProvenance::AuthoredNPC;
    const auto Fighter = Fixture.Place(MythicTestIdentity::GuardRole(), Authored);
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    if (!MythicMassHit::NpcGivesNpcStatus(Living, Rival, Fighter, Poison->StatusType,
        GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds)) return false;
    const auto Before = Fixture.Read(Fighter);
    if (!Test.TestEqual(TEXT("one real poison group"), Before.Statuses.Num(), 1)) return false;
    const double Due = Before.WrittenAt + Before.Statuses[0].FirstPulse;
    Clock->Restore(Due);
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living.SaveLivingWorld(Writer);
    if (!Test.TestTrue(TEXT("the world saves on the pulse"), !Writer.IsError() && !Bytes.IsEmpty())) return false;
    Fixture.AdvanceTo(Due + .001);
    const auto Paid = Fixture.Read(Fighter);
    Test.TestTrue(TEXT("saving leaves the due pulse to the live NPC"), Paid.Health.Value < Before.Health.Value);

    FName Diagnostic;
    auto Frame = Living.PrepareLivingWorld(Bytes, Diagnostic);
    if (!Test.TestTrue(TEXT("the save loads"), Frame.IsValid() && Living.InstallLivingWorld(*Frame))) return false;
    Fixture.Entities.Reset();
    const auto Loaded = Fixture.Create(MythicTestIdentity::GuardRole(), Authored, Before.Subject);
    const auto &Row = Fixture.Manager->GetFragmentDataChecked<FMythicConditionFragment>(Loaded);
    const auto Vitals = Living.ReadBodyVitals(Loaded, Row, Paid.WrittenAt);
    return Test.TestEqual(TEXT("the loaded NPC pays the same pulse once"), Vitals.HealthFraction,
        Paid.Health.Value / Paid.MaxHealth, UE_KINDA_SMALL_NUMBER);
}

bool ExerciseReturningNpc(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    const auto *Poison = Fixture.FindStatus(EMythicStatusMeter::Poison);
    const auto *Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Poison || !Views) return false;
    const auto Fighter = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    const auto Bandit = MythicMassHit::Subject(Living, Rival).Id;
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    if (MythicMassHit::NpcHitsNpc(Living, Rival, Fighter, GetDefault<UMythicCombatSettings>()->MinChipDamage).Lost <= 0.f) return false;
    for (int32 Index = 0; Index < 2; ++Index) {
        if (!MythicMassHit::NpcGivesNpcStatus(Living, Rival, Fighter, Poison->StatusType,
            GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds)) return false;
    }
    const auto Saved = Fixture.Read(Fighter);
    if (!Test.TestTrue(TEXT("the guard is wounded"), Saved.Health.Value > 0.f && Saved.Health.Value < Saved.MaxHealth)
        || !Test.TestEqual(TEXT("the guard was struck once"), Saved.StrikesTaken, 1)
        || !Test.TestEqual(TEXT("the guard has one status"), Saved.Statuses.Num(), 1)
        || !Test.TestEqual(TEXT("the status stacked"), Saved.Statuses[0].Stacks, 2)
        || !Test.TestTrue(TEXT("the status belongs to the bandit"), Saved.Statuses[0].Source == Bandit && Saved.Statuses[0].Rolls.IsValid())) return false;
    const auto &Row = Saved.Statuses[0];
    MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Fighter, 1));
    if (Manager.DoesEntityHaveElement<FTransformFragment>(Fighter)) Manager.RemoveFragmentFromEntity(Fighter, FTransformFragment::StaticStruct());
    Fixture.AdvanceTo(Saved.WrittenAt + Row.FirstPulse + .001);
    const auto Away = Fixture.Read(Fighter);
    if (!Test.TestEqual(TEXT("the poison follows a guard nobody can see"), Away.Statuses.Num(), 1)) return false;
    const double Elapsed = Away.WrittenAt - Saved.WrittenAt;
    Test.TestEqual(TEXT("one pulse is paid while away"), Away.Health.Value, HealthAfterFirstPulse(Saved, Row, Elapsed), .01f);
    Test.TestTrue(TEXT("the group keeps its source, roll and stacks"), Away.Statuses[0].Source == Row.Source
        && Away.Statuses[0].Rolls == Row.Rolls && Away.Statuses[0].Branch == Row.Branch && Away.Statuses[0].Stacks == Row.Stacks
        && Away.Statuses[0].Damage == Row.Damage);
    Test.TestEqual(TEXT("only the unspent duration is left"), Away.Statuses[0].Remaining, Row.Remaining - Elapsed, UE_DOUBLE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("a pulse is not another strike"), Away.StrikesTaken, 1);
    float Hunger, Thirst;
    if (!Living.ReadNpcNeeds(Fighter, Saved.Subject, Hunger, Thirst)) return false;
    const double Now = UMythicClockSubsystem::Now(*Fixture.World) - Saved.WrittenAt;
    Test.TestEqual(TEXT("time away also costs food"), Hunger, Saved.Needs.Hunger(Now), UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("time away also costs water"), Thirst, Saved.Needs.Thirst(Now), UE_KINDA_SMALL_NUMBER);

    Fixture.Activate(Fighter);
    const auto *View = Views->Find(Fighter);
    return Test.TestTrue(TEXT("the returning guard shows its current health"), View && View->Frame.Vitality
        == UMythicEntityPresentationComponent::QuantizePublicHealthFraction(Living.ReadBodyVitals(Fighter,
            Manager.GetFragmentDataChecked<FMythicConditionFragment>(Fighter), UMythicClockSubsystem::Now(*Fixture.World)).HealthFraction));
}

bool ExercisePulseShield(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Fixture.FindStatus(EMythicStatusMeter::Poison);
    if (!Poison) return false;
    for (const auto *Status : Registry->GetAllStatuses()) {
        const auto *Definition = Status->EffectToApply.GetDefaultObject();
        if (Definition && Definition->Period.GetValueAtLevel(1.f) > 0.f) {
            Test.TestTrue(*FString::Printf(TEXT("%s supports direct damage"), *Status->GetName()), MythicEffectTranslation::PaysStatusDamage(*Definition));
        }
    }
    const auto Fighter = Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole());
    if (!MythicMassHit::NpcGivesNpcStatus(Living, Rival, Fighter, Poison->StatusType,
        GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds)) return false;
    const auto Applied = Fixture.Read(Fighter);
    if (!Test.TestTrue(TEXT("a poison tick damages the guard"), Applied.Statuses.Num() == 1 && Applied.Statuses[0].Damage > 0.f)) return false;
    const float Cost = Applied.Statuses[0].Damage * Applied.Statuses[0].Incoming * (1.f - Applied.Statuses[0].ArmorMitigation);
    const FGuid Shield = Living.MassCombat().GrantShield(*Fixture.Manager, MythicMassHit::Subject(Living, Fighter),
        MythicMassCombat::Participant(Rival), FGuid::NewGuid(), TEXT("Shield"), Cost / 4.f,
        static_cast<float>(Applied.Statuses[0].Remaining), {});
    if (!Test.TestTrue(TEXT("the guard receives a shield"), Shield.IsValid())) return false;
    auto Saved = Fixture.Read(Fighter);
    const auto &Group = Saved.Statuses[0];
    const FMythicStatusProjection Projected(Saved, Group.FirstPulse);
    Test.TestEqual(TEXT("the tick consumes the shield first"), Projected.Shield, 0.f, UE_KINDA_SMALL_NUMBER);
    Test.TestEqual(TEXT("only the remainder reaches health"), Projected.Health,
        Saved.Health.Read(Group.FirstPulse, Saved.MaxHealth) - Cost * .75f, UE_KINDA_SMALL_NUMBER);
    Fixture.AdvanceTo(Saved.WrittenAt + Group.FirstPulse + .001);
    const auto Paid = Fixture.Read(Fighter);
    Test.TestEqual(TEXT("the live health matches the projected balance"), Paid.Health.Value,
        HealthAfterFirstPulse(Saved, Group, Paid.WrittenAt - Saved.WrittenAt), .01f);

    Saved.MaxShield = Cost;
    // Replay the shipped cadence with a full, partial and replenishing shield. Compare the independent
    // pulse-by-pulse result to the batched transfer up to the first lethal event.
    for (const float Regenerated : {0.f, Cost / 4.f, Cost}) {
        Saved.Shield = {Cost, static_cast<float>(Regenerated / Group.Period)};
        const FMythicStatusProjection Batched(Saved, Group.Remaining);
        float ExpectedHealth = Saved.Health.Value;
        float ExpectedShield = Saved.Shield.Value;
        double At = 0.;
        int32 Fatal = INDEX_NONE;
        for (double Pulse = Group.FirstPulse; Pulse <= Group.Remaining; Pulse += Group.Period) {
            ExpectedHealth = FMythicRateAttribute{ExpectedHealth, Saved.Health.PerSecond}.Read(Pulse - At, Saved.MaxHealth);
            ExpectedShield = FMythicRateAttribute{ExpectedShield, Saved.Shield.PerSecond}.Read(Pulse - At, Saved.MaxShield);
            At = Pulse;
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
        Test.TestEqual(TEXT("same fatal source"), Batched.LethalGroup, Fatal);
        Test.TestEqual(TEXT("same health at the boundary"), Batched.Health, ExpectedHealth, .01f);
        Test.TestEqual(TEXT("same shield at the boundary"), Batched.Shield, ExpectedShield, .01f);
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusClockTest, "Mythic.Values.Status.PulsesOnSchedule",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusClockTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExercisePulses);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusCheckpointBoundaryTest, "Mythic.Persistence.World.ConditionBoundary",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusCheckpointBoundaryTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExercisePulseOnSave);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusHandoffTest, "Mythic.Population.Handoff.KeepsCondition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusHandoffTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseReturningNpc);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusShieldTest, "Mythic.Combat.Origins.TickShieldParity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusShieldTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExercisePulseShield);
}

namespace {
enum class EDeadlineCase { Bleed, Offscreen, Reload };

template <EDeadlineCase Scenario>
bool ExerciseStatusDeadline(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    constexpr bool bReload = Scenario == EDeadlineCase::Reload;
    constexpr auto Provenance = EMythicEntityIdentityProvenance::AuthoredNPC;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    const auto *Status = Fixture.FindStatus(Scenario == EDeadlineCase::Bleed ? EMythicStatusMeter::Bleed : EMythicStatusMeter::Poison);
    if (!Clock || !Status) return false;
    auto Guard = Fixture.Place(MythicTestIdentity::GuardRole(), Provenance);
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole(), Provenance);
    const auto SourceId = MythicMassHit::Subject(Living, Rival).Id;
    if (!MythicMassHit::NpcGivesNpcStatus(Living, Rival, Guard, Status->StatusType,
        GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds)) return false;
    {
        auto &Values = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Guard).Values;
        const auto Applied = Fixture.Read(Guard);
        if (!Test.TestEqual(TEXT("one active status group"), Applied.Statuses.Num(), 1)) return false;
        const auto &Group = Applied.Statuses[0];
        const float Cost = Group.Damage * Group.Incoming * (1.f - Group.ArmorMitigation);
        Values.Shield.Value = 0.f;
        Values.Health = {Cost / 2.f, 0.f};
        if (!Test.TestTrue(TEXT("the status can kill a badly wounded guard"), Cost > 0.f && Cost < Applied.MaxHealth)) return false;
    }
    const auto Saved = Fixture.Read(Guard);
    const auto Deadline = Saved.LethalDeadline();
    if (!Test.TestTrue(TEXT("the first pulse is the exact lethal deadline"), Deadline.IsSet() && FMath::IsNearlyEqual(
        Deadline.GetValue(), Saved.WrittenAt + Saved.Statuses[0].FirstPulse, UE_DOUBLE_KINDA_SMALL_NUMBER))) return false;

    if constexpr (bReload) {
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        Living.SaveLivingWorld(Writer);
        FName Diagnostic;
        auto Frame = Living.PrepareLivingWorld(Bytes, Diagnostic);
        if (!Test.TestTrue(TEXT("the wounded world loads"), !Writer.IsError() && Frame.IsValid() && Living.InstallLivingWorld(*Frame))) return false;
        Fixture.Entities.Reset();
        Test.TestEqual(TEXT("loading arms one deadline"), Living.GetConditionDeadlineCount(), 1);
        Guard = Fixture.Create(MythicTestIdentity::GuardRole(), Provenance, Saved.Subject);
        const auto Rebound = Fixture.Read(Guard);
        if (!Test.TestTrue(TEXT("the new row owns the wound, needs, attribution and phase"),
                Rebound.Subject == Saved.Subject && Rebound.Health.Value == Saved.Health.Value
                && Rebound.Needs.Hydration.Value == Saved.Needs.Hydration.Value
                && Rebound.Needs.Nourishment.Value == Saved.Needs.Nourishment.Value
                && Rebound.EffectivePressure == Saved.EffectivePressure && Saved.EffectivePressure > 0.f
                && Rebound.Statuses.Num() == 1 && Rebound.LethalDeadline() == Deadline
                && Rebound.Statuses[0].Source == SourceId)) return false;
    } else if constexpr (Scenario == EDeadlineCase::Offscreen) {
        MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Guard, 1));
        if (Manager.DoesEntityHaveElement<FTransformFragment>(Guard)) Manager.RemoveFragmentFromEntity(Guard, FTransformFragment::StaticStruct());
        const auto &Grid = *Living.GetTerritoryGrid();
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard).Cell = Grid.WorldToCell(FVector::ForwardVector * Grid.GetCellSize());
    }
    const auto *Body = Manager.GetFragmentDataPtr<FTransformFragment>(Guard);
    const auto Cell = Body ? Living.GetTerritoryGrid()->WorldToCell(Body->GetTransform().GetLocation())
        : Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard).Cell;
    const auto Step = [&](double Time) {
        Fixture.AdvanceTo(Time);
        // A loaded wound waits on the world clock instead of the combat schedule.
        if constexpr (bReload) Fixture.World->Tick(LEVELTICK_All, 0.f);
    };
    Step(Deadline.GetValue() + .001);
    Step(Deadline.GetValue() + .002);
    Test.TestEqual(TEXT("no stale deadline can replay it"), Living.GetConditionDeadlineCount(), 0);
    Test.TestEqual(TEXT("the finished group leaves no storage behind"), Living.GetBodyStatusSpillCount(), 0);
    if (!Test.TestTrue(TEXT("The world can save the settled death"), Living.CaptureLivingWorld().IsValid())) return false;

    const auto &Record = *Living.GetCausalFabric();
    TArray<FMythicWorldEvent> Events;
    Record.QueryEventsBySubject(Saved.Subject, 0., MAX_dbl, Record.GetCapacity(), Events);
    int32 Deaths = 0;
    for (const auto &Event : Events) {
        if (Event.EventTag != TAG_WORLD_EVENT_DEATH_PERMANENT || Event.VictimEntityId != Saved.Subject) continue;
        ++Deaths;
        Test.TestEqual(TEXT("The death happens where the guard was"), Event.Cell.ToString(), Cell.ToString());
        Test.TestTrue(TEXT("The death keeps the original attacker"), Event.PerpEntityId == SourceId);
        Test.TestTrue(TEXT("The death belongs to an incident"), Event.IncidentId.IsValid());
    }
    Test.TestEqual(TEXT("Exactly one death reached the World Record"), Deaths, 1);

    const auto *Corpse = Fixture.FindCorpse(Saved.Subject);
    if (!Test.TestTrue(TEXT("The guard leaves a corpse"), Corpse != nullptr)) return false;
    const auto &Kill = Corpse->KillContext;
    Test.TestTrue(TEXT("The final status names the cause without counting as a strike"),
        Kill.CauseTags.HasTagExact(Status->StatusType) && Kill.CauseTags.HasTagExact(Status->GrantedStateTag) && !Kill.HitsTaken);
    if constexpr (Scenario == EDeadlineCase::Bleed) {
        const auto &Config = GetDefault<UMythicLootSettings>()->PeltQuality;
        Test.TestTrue(TEXT("a bleed tears the hide"), Kill.CauseTags.HasAny(Config.TornCauses)
            && FMythicSkinningRules::BaseTierForKill(Kill, Config) != EMythicYieldQuality::Fine);
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBleedOutTest, "Mythic.Combat.KillCause.BleedOut",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBleedOutTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseStatusDeadline<EDeadlineCase::Bleed>);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusOffscreenTest, "Mythic.Population.Handoff.LethalOffscreen",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusOffscreenTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseStatusDeadline<EDeadlineCase::Offscreen>);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusCheckpointTest, "Mythic.Population.Handoff.LethalAfterLoad",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusCheckpointTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseStatusDeadline<EDeadlineCase::Reload>);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerConditionCheckpointTest, "Mythic.Persistence.World.PlayerCondition",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerConditionCheckpointTest::RunTest(const FString &) {
    FMythicNpcTestWorld Fixture;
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
    auto *ASC = Player->GetCombatComponent();
    if (!ASC) return false;
    ASC->SetAvatar(Pawn);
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
    if (!Poison || !Wound.Restore(*ASC)) return false;
    const auto Bandit = Fixture.Read(Rival).Subject;
    const FMythicReactionStep Grant{Bandit, Player->GetPersistentEntityId(),
        {FGuid::NewGuid(), Poison->GetFName(), 0}, GAS_EVENT_DMG_DELIVERED.GetTag().GetTagName()};
    auto SecondItem = Grant;
    SecondItem.Id.Source = FGuid::NewGuid();
    FMythicReactionPath Path;
    if (!Path.TryAppend(Grant) || !Path.TryAppend(SecondItem)
        || !MythicMassHit::NpcGivesPlayerStatus(*Living, Rival, *Pawn, Poison->StatusType, 0.f, Path)) return false;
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
    ASC->SetAvatar(Player);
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
    NextVictim.Other = Bandit;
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
            UMythicTagComponent::Has(ASC, GAS_IMMUNE_HARDCC) && After.Recovery.ImmuneUntil > After.WrittenAt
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicRunningEffectsSaveTest, "Mythic.Persistence.World.RunningEffects",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicRunningEffectsSaveTest::RunTest(const FString &) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *Living = Fixture.Living;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *ASC = Fixture.Player->GetCombatComponent();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    const auto Buff = LoadHeldEffect(TEXT("Buffs/GE_Buff_StaminaCostReduction.GE_Buff_StaminaCostReduction"));
    const auto Ember = LoadHeldEffect(TEXT("Runes/GE_Rune_Ember.GE_Rune_Ember"));
    const auto Mending = LoadHeldEffect(TEXT("GE_PeriodicHeal.GE_PeriodicHeal"));
    auto *Definition = LoadObject<UMythicRuneDefinition>(nullptr, TEXT("/Game/Mythic/Progression/Runes/Rune_WolfsStride.Rune_WolfsStride"));
    if (!TestTrue(TEXT("the shipped effects load"), Clock && ASC && Life && Buff && Ember && Mending && Definition)) return false;
    Clock->SetPaused(true);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetHealthRegenRateAttribute(), 0.f);
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 1000.f);
    const auto &Discount = Buff.GetDefaultObject()->Modifiers[0].Attribute;
    const float Plain = ASC->GetNumericAttribute(Discount);
    constexpr float Amount = .1f;
    constexpr float Gain = 10.f;
    constexpr float Seconds = 30.f;
    const auto Supply = [&](const float &Strength) {
        return [&](FGameplayTag Tag) { return Tag == GAS_SETBYCALLER_GENERIC ? &Strength : Tag == GAS_SETBYCALLER_DURATION ? &Seconds : nullptr; };
    };
    const auto Schedule = Living->VitalEffects();
    const auto EndsIn = [&](const TSubclassOf<UGameplayEffect> &Effect) {
        double Left = 0.;
        Schedule->VisitEffects(*ASC, [&](const FMythicPlayerEffect &Held) {
            if (Held.Definition == Effect.GetDefaultObject()) Left = Held.Remaining;
        });
        return Left;
    };

    auto *Rune = UMythicRuneTestSeamAbility::Equip(ASC, Definition);
    auto Held = FMythicHeldEffect::Bind(*Buff.GetDefaultObject(), 1.f, Supply(Amount));
    const auto Heal = FMythicVitalEffect::Bind(*Mending.GetDefaultObject(), 1.f, Supply(Gain));
    Life->ServerSetHealthFraction(.1f);
    if (!TestTrue(TEXT("a potion, a heal and a rune bonus start"), Held && Heal && Heal->IsTimed() && Rune
            && Schedule->Hold(*ASC, *Held).IsValid()
            && Heal->TryApply(*ASC, ASC->MakeEffectContext(), {}) && Rune->SetRuneBonus(Ember, 0.f, Seconds))) return false;
    const float Period = Mending.GetDefaultObject()->Period.GetValueAtLevel(1.f);
    const auto Wait = [&](double For) {
        Clock->Restore(Clock->GetWorldTime() + For, true);
        Schedule->Drain();
    };
    Wait(Period * 1.5);

    FMythicCondition Before;
    if (!Before.Capture(*ASC) || !TestEqual(TEXT("all three are stored"), Before.Running.Num(), 3)) return false;
    const auto SaveAndLoad = [&] {
        if (!Living->DetachPlayerCondition(*Fixture.Player)) return false;
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        Living->SaveLivingWorld(Writer);
        Rune->Detach();
        Schedule->CancelBodies();
        FName Diagnostic;
        const auto Frame = Writer.IsError() ? nullptr : Living->PrepareLivingWorld(Bytes, Diagnostic);
        if (!Frame || !Living->InstallLivingWorld(*Frame)) return false;
        Clock->SetPaused(true);
        return Living->RestorePlayerCondition(*Fixture.Player);
    };
    FMythicCondition After;
    if (!TestTrue(TEXT("the world saves and loads"), SaveAndLoad()) || !After.Capture(*ASC)
        || !TestEqual(TEXT("all three come back once"), After.Running.Num(), 3)) return false;
    for (const auto &Saved : Before.Running) {
        const auto *Restored = After.Running.FindByPredicate([&](const auto &Row) { return Row.Definition == Saved.Definition; });
        TestTrue(FString::Printf(TEXT("%s keeps its time, strength and source"), *Saved.Definition.GetAssetName()), Restored
            && Restored->Remaining == Saved.Remaining && Restored->UntilPulse == Saved.UntilPulse && Restored->Duration == Saved.Duration
            && Restored->Amounts == Saved.Amounts && Restored->Level == Saved.Level && Restored->Stacks == Saved.Stacks
            && Restored->Origin == Saved.Origin && Restored->DamageOrigin == Saved.DamageOrigin);
    }
    TestEqual(TEXT("the buff still changes its stat"), ASC->GetNumericAttribute(Discount), Plain + Amount, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("its tags are back"), UMythicTagComponent::Read(ASC).HasAll(Buff.GetDefaultObject()->GetGrantedTags()));

    Rune = UMythicRuneTestSeamAbility::Equip(ASC, Definition);
    if (!Rune) return false;
    TestTrue(TEXT("the rune replaces the bonus it left in the save"),
        Rune->SetRuneBonus(Ember, 0.f, Seconds * 2.f) && CountHeldEffects(*ASC, Ember) == 1 && EndsIn(Ember) > Seconds);

    // The rune bonus regenerates health on top of the heal.
    const float Tick = Period * ASC->GetNumericAttribute(UMythicAttributeSet_Defense::GetHealthRegenRateAttribute());
    const float Health = Life->GetHealth();
    Wait(Period);
    TestEqual(TEXT("the heal goes on at the same pace"), Life->GetHealth(), Health + Gain + Tick, UE_KINDA_SMALL_NUMBER);

    const auto Leave = [&](double For) {
        if (!Living->DetachPlayerCondition(*Fixture.Player)) return false;
        Schedule->CancelBodies();
        Clock->Restore(Clock->GetWorldTime() + For, true);
        return Living->RestorePlayerCondition(*Fixture.Player);
    };
    // The world keeps running while the player is away.
    const double BuffLeft = EndsIn(Buff);
    const float Paused = Life->GetHealth();
    if (!TestTrue(TEXT("the player returns later"), Leave(Period * 2.))) return false;
    TestEqual(TEXT("the buff ran on meanwhile"), EndsIn(Buff), BuffLeft - Period * 2., .001);
    TestEqual(TEXT("both missed heals arrive"), Life->GetHealth(), Paused + (Gain + Tick) * 2.f, UE_KINDA_SMALL_NUMBER);
    TestTrue(TEXT("a rune still worn also replaces its bonus"), Rune->SetRuneBonus(Ember, 0.f, Seconds * 2.f) && CountHeldEffects(*ASC, Ember) == 1);
    if (!Leave(0.) || !TestEqual(TEXT("a quick return changes nothing"), CountHeldEffects(*ASC, Ember), 1)) return false;
    Rune->Detach();
    TestEqual(TEXT("taking the rune off ends the bonus a save brought back"), CountHeldEffects(*ASC, Ember), 0);

    const int32 Unpaid = FMath::CeilToInt32(EndsIn(Mending) / Period);
    FMythicCondition Left;
    if (!Left.Capture(*ASC)) return false;
    auto Unhealed = Left;
    Unhealed.Running.Reset();
    Clock->Restore(Clock->GetWorldTime() + Seconds * 2., true);
    if (!Unhealed.Restore(*ASC)) return false;
    const float Rested = Life->GetHealth();
    if (!Left.Restore(*ASC)) return false;
    TestTrue(TEXT("everything is over after a long absence"), CountHeldEffects(*ASC, Buff) == 0 && CountHeldEffects(*ASC, Mending) == 0
        && FMath::IsNearlyEqual(ASC->GetNumericAttribute(Discount), Plain));
    TestEqual(TEXT("the rest of the heal was not lost"), Life->GetHealth(), Rested + Gain * Unpaid, .01f);

    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    auto Broken = Before;
    Broken.Running[0].Amounts[0] = std::numeric_limits<float>::quiet_NaN();
    TestFalse(TEXT("a broken amount cannot enter the world"), FMythicConditionCheckpoint::Prepare(Broken, Registry, Before.WrittenAt));
    auto Patched = Before;
    Patched.Running[0].Amounts.Add(1.f);
    AddExpectedMessage(TEXT("The effect is gone or has changed since the save"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    TestTrue(TEXT("an effect that changed in a patch is dropped alone"),
        FMythicConditionCheckpoint::Prepare(Patched, Registry, Before.WrittenAt) && Patched.Running.Num() == 2);

    const auto Endless = LoadHeldEffect(TEXT("Runes/GE_Rune_RedTithe_NoRegen.GE_Rune_RedTithe_NoRegen"));
    auto Timed = Endless ? FMythicHeldEffect::Bind(*Endless.GetDefaultObject(), 1.f, Supply(Amount)) : TOptional<FMythicHeldEffect>();
    if (!TestTrue(TEXT("an effect without a duration loads"), Timed && Timed->Duration.IsZero())) return false;
    Timed->Duration = FTimespan::FromSeconds(Seconds);
    TestTrue(TEXT("a skill can put a time on it"), Schedule->Hold(*ASC, *Timed).IsValid());
    Wait(Seconds + 1.);
    TestEqual(TEXT("and it ends on time"), CountHeldEffects(*ASC, Endless), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCombatTagDeadlineTest, "Mythic.Combat.InCombat.EndsOnClock",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatTagDeadlineTest::RunTest(const FString &) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    auto *Clock = Fixture.World->GetSubsystem<UMythicClockSubsystem>();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Fixture.Pawn);
    auto *ASC = Fixture.Player->GetCombatComponent();
    if (!TestTrue(TEXT("the player has a life"), Life && ASC && Life->CombatTagDuration > 0.f)) return false;
    const auto InCombat = [&] { return UMythicTagComponent::Has(ASC, GAS_STATE_INCOMBAT); };
    const double Duration = Life->CombatTagDuration;
    Life->MarkInCombat();
    TestTrue(TEXT("a hit puts the player in combat"), InCombat());
    Clock->Restore(Clock->GetWorldTime() + Duration + 1., true);
    Fixture.World->Tick(LEVELTICK_All, 0.f);
    TestTrue(TEXT("a paused clock keeps the player in combat"), InCombat());
    Fixture.Step(0.);
    TestFalse(TEXT("combat ends once the clock runs again"), InCombat());

    Life->MarkInCombat();
    Fixture.Step(Duration * .5);
    Life->MarkInCombat();
    Fixture.Step(Duration * .5 + .5);
    TestTrue(TEXT("the first hit's deadline cannot end a longer fight"), InCombat());
    Fixture.Step(Duration * .5);
    TestFalse(TEXT("combat ends after the last hit"), InCombat());
    return true;
}
#endif
