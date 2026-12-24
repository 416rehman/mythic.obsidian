#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Party/PartySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicGA_Skill.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
FMythicAbilityRecipient AsRecipient(FMythicNpcTestWorld &Fixture, FMassEntityHandle Entity) {
    FMythicAbilityRecipient Result;
    if (!Entity.IsSet()) return Result;
    Fixture.Entities.Add(Entity);
    Result.Entity = Entity;
    Result.Id = MythicMassHit::Subject(*Fixture.Living, Entity).Id;
    return Result;
}

FMythicAbilityRecipient SpawnAnimal(FMythicNpcTestWorld &Fixture, const TCHAR *Kind) {
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Kind = FGameplayTag::RequestGameplayTag(Kind);
    Request.Cell = Fixture.Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    FMythicNpcSpawn Spawn;
    if (!MythicNpcSpawner::PrepareSpawn(*Fixture.Living, Request, Spawn)) return {};
    const auto Created = MythicNpcSpawner::CreateNpcs(*Fixture.Manager, MakeArrayView(&Spawn, 1));
    if (Created.Num() != 1) return {};
    const MythicNpcSpawner::FAgentSite Site{Created[0], FVector::ZeroVector};
    MythicNpcSpawner::ActivateAgents(*Fixture.Manager, *Fixture.Living, MakeArrayView(&Site, 1));
    return AsRecipient(Fixture, Created[0]);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildTargetsTest, "Mythic.Combat.Abilities.WildTargets",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWildTargetsTest::RunTest(const FString &) {
    return RunNpcTest(*this, [this](FAutomationTestBase &, FMythicNpcTestWorld &Fixture) {
        auto &World = *Fixture.World;
        auto &Manager = *Fixture.Manager;
        auto *Parties = World.GetSubsystem<UMythicPartySubsystem>();
        auto *Player = World.SpawnActor<AMythicPlayerState>();
        InitializeAbilityTestPlayer(Player);
        auto *Avatar = InitializeAbilityTestAvatar(Player);
        if (!TestTrue(TEXT("the hunter has a body and a party"), Parties && Avatar)
            || !FillAbilityTestStamina(*Player->GetCombatComponent(), 100.f)) return false;
        auto *Definition = MakeAbilityWindowTestDefinition(Fixture.Game.Get(), FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.Winterbite")));
        Definition->ReusePolicy = EMythicAbilityReusePolicy::NoTimedCooldown;
        auto *Skills = Player->GetSkillComponent();
        RegisterAbilityTestDefinition(Skills, Definition, true, false);
        Skills->ServerEquipSkill(0, Definition);
        auto *Window = Skills->GetWindow(0);
        if (!TestNotNull(TEXT("the skill is equipped"), Window)) return false;
        Window->IntentRange = 1200.f;
        Avatar->GetController()->SetControlRotation(FRotator::ZeroRotator);
        TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);

        FVector Eye;
        FRotator Facing;
        Avatar->GetActorEyesViewPoint(Eye, Facing);
        const FVector Ahead = Eye + FVector(600, 0, 0), NearMiss = Eye + FVector(1000, 80, 0), Away = Eye - FVector(5000, 0, 0);
        const auto Stand = [&](const FMythicAbilityRecipient &Who, const FVector &Center) {
            FMythicCombatCapsule Bounds;
            if (!FMythicStrikeTarget(Who.Entity, Who.Id).Resolve(World, Bounds)) return;
            Manager.GetFragmentDataChecked<FTransformFragment>(Who.Entity).GetMutableTransform().AddToTranslation(Center - Bounds.Center);
            Fixture.IndexTargets();
        };
        const auto FightOf = [&](const FMythicAbilityRecipient &Who) -> FMythicNpcFightFragment & {
            return Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Who.Entity);
        };
        const auto Press = [&] {
            FillAbilityTestStamina(*Player->GetCombatComponent(), 100.f);
            return Skills->PressSkill(0);
        };
        const auto Strike = [&] {
            FMythicEntityId Struck;
            Window->InitialIntent = EMythicAbilityIntent::Hostile;
            if (Press() && Window->IsWindowAuthority()) {
                const auto Target = Window->GetWindowRecipient();
                if (Window->ApplyActionToRecipient(Target, Window->BeginAbilityAction(TEXT("Probe"))).bAccepted) Struck = Target.Id;
            }
            if (Window->IsActive()) Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
            return Struck;
        };

        const auto Deer = SpawnAnimal(Fixture, TEXT("Npc.Kind.Deer"));
        const auto Wolf = SpawnAnimal(Fixture, TEXT("Npc.Kind.Wolf"));
        const auto Faction = MythicTestIdentity::CivicFaction(*Fixture.Living);
        const auto Neighbor = AsRecipient(Fixture, MythicTestIdentity::SpawnNpc(*Fixture.Living, MythicTestIdentity::GuardRole(), Faction));
        const auto Companion = AsRecipient(Fixture, MythicTestIdentity::SpawnNpc(*Fixture.Living, MythicTestIdentity::GuardRole(), Faction));
        if (!TestTrue(TEXT("two animals and two people exist without actors"),
            Deer.IsMass() && Wolf.IsMass() && Neighbor.IsMass() && Companion.IsMass())) return false;
        for (const auto &Who : {Deer, Wolf, Neighbor, Companion}) Stand(Who, Away);

        Stand(Deer, NearMiss);
        TestFalse(TEXT("a near miss is not pulled to a calm deer"), Strike().IsValid());
        Stand(Deer, Ahead);
        TestTrue(TEXT("a skill aimed at a calm deer hits it"), Strike() == Deer.Id);
        Stand(Deer, NearMiss);
        TestTrue(TEXT("the wounded deer stays a target while it runs"), !FightOf(Deer).Opponent.IsValid() && Strike() == Deer.Id);
        FightOf(Deer).RememberUntil = UMythicClockSubsystem::Now(World);
        TestFalse(TEXT("a deer that has calmed down is left alone"), Strike().IsValid());

        Stand(Deer, Away);
        Stand(Wolf, NearMiss);
        TestFalse(TEXT("a calm wolf is not an enemy"), Strike().IsValid());
        FightOf(Wolf).Opponent = Neighbor.Id;
        TestTrue(TEXT("a hunting wolf is an enemy even when it is after someone else"), Strike() == Wolf.Id);
        const auto IsEnemy = [&](const FMythicAbilityRecipient &Who) {
            return UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(&World,
                UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar), Who.Id);
        };
        FightOf(Deer).Opponent = Wolf.Id;
        TestFalse(TEXT("a deer that defends itself against a wolf is not an enemy"), IsEnemy(Deer));
        FightOf(Deer).Opponent = {};
        FightOf(Neighbor).Opponent = Companion.Id;
        TestFalse(TEXT("a neighbor fighting a stranger is not an enemy"), IsEnemy(Neighbor));
        TestTrue(TEXT("the stranger joins the party"), Parties->AddCompanion(Player->GetCanonicalPlayerKey(), Companion.Id));
        TestTrue(TEXT("a neighbor fighting a companion is an enemy"), IsEnemy(Neighbor));
        FightOf(Neighbor).Opponent = {};
        Stand(Companion, Ahead);
        TestFalse(TEXT("a skill aimed at a companion is refused"), Strike().IsValid());

        const auto Sweep = [&] {
            TArray<FMythicEntityId> Found;
            Window->InitialIntent = EMythicAbilityIntent::Self;
            FMythicAbilityQuery Everyone;
            Everyone.Radius = Window->IntentRange;
            if (Press()) {
                for (const auto &Who : Window->QueryAbilityRecipients(Everyone, Avatar->GetActorLocation(), Window->GetAimDirection())) Found.Add(Who.Id);
            }
            if (Window->IsActive()) Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
            return Found;
        };
        Stand(Companion, Eye + FVector(300, 400, 0));
        Stand(Neighbor, Eye + FVector(300, -400, 0));
        Stand(Deer, Eye + FVector(500, 300, 0));
        TestTrue(TEXT("a wide skill leaves the neighbor, the companion and the calm deer alone"), Sweep() == TArray{Wolf.Id});
        Stand(Deer, Ahead);
        const auto Both = Sweep();
        if (!TestTrue(TEXT("a wide skill aimed at the deer strikes it too"), Both.Num() == 2 && Both[0] == Deer.Id && Both[1] == Wolf.Id)) return false;

        FMythicTriggerSpec Burst;
        Burst.TriggerEvent = GAS_EVENT_DMG_DELIVERED;
        Burst.Radius = Window->IntentRange;
        FMythicTriggerParty Hunter, Struck;
        Hunter.ReadActor(*Avatar);
        const auto Reach = [&](const FMythicAbilityRecipient &Hit) {
            TArray<FMythicEntityId> Found;
            FMythicTriggerState Talent;
            Struck.Contact.Kind = EMythicCombatQueryHitKind::MassEntity;
            Struck.Contact.MassEntity = Hit.Entity;
            Struck.Contact.EntityId = Hit.Id;
            Struck.Contact.ImpactPoint = Avatar->GetActorLocation();
            if (!Talent.Bind(MakeArrayView(&Burst, 1), TEXT("Burst"), [](FGameplayTag, float Amount) { return Amount; }, FGuid::NewGuid())) return Found;
            const FMythicReactionPath Path;
            const FMythicTriggerEvent Landed{World, Burst.TriggerEvent, FGameplayTagContainer::EmptyContainer, Hunter, Struck,
                MythicCombat::ReserveHit(nullptr, Avatar), 0, false, Path};
            Talent.Fire(0, Burst, Landed, [&](FMythicCombatQueryHit &Reached, float, uint32, float, const FMythicReactionPath &) {
                Found.Add(Reached.EntityId);
                return true;
            });
            return Found;
        };
        TestTrue(TEXT("an area talent reaches enemies only"), Reach(Wolf) == TArray{Wolf.Id});
        const auto Around = Reach(Deer);
        TestTrue(TEXT("an area talent also reaches whoever the hit struck"), Around.Num() == 2 && Around.Contains(Deer.Id) && Around.Contains(Wolf.Id));

        Skills->GrantSlot();
        auto *Cleave = EquipAbilityTestWindow<UMythicGA_Skill>(*Player,
            *MakeAbilityWindowTestDefinition(Fixture.Game.Get(), FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash"))), 1);
        if (!TestNotNull(TEXT("the area skill is equipped"), Cleave)) return false;
        Player->GetCombatComponent()->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 10.f);
        Cleave->Damage = MythicWeaponDamage::MakeDamageContainer();
        Cleave->Shape.Radius = Window->IntentRange;
        const auto HealthOf = [&](const FMythicAbilityRecipient &Who) { return Fixture.Read(Who.Entity).Health.Value; };
        FillAbilityTestStamina(*Player->GetCombatComponent(), 100.f);
        const float Calm = HealthOf(Neighbor), Friend = HealthOf(Companion), Aimed = HealthOf(Deer), Foe = HealthOf(Wolf);
        TestTrue(TEXT("the area skill is cast"), Skills->PressSkill(1));
        TestTrue(TEXT("an area skill hurts the wolf and the deer it was aimed at"), HealthOf(Wolf) < Foe && HealthOf(Deer) < Aimed);
        TestTrue(TEXT("an area skill spares the neighbor and the companion"), HealthOf(Neighbor) == Calm && HealthOf(Companion) == Friend);

        if (!TestTrue(TEXT("friendly fire turns on"), MythicSessionFixture::Install(&World)
            && MythicSessionFixture::SetRule(&World, SESSION_RULE_FRIENDLYFIRE, 1.f))) return false;
        const auto Spilled = Sweep();
        return TestTrue(TEXT("with friendly fire on a wide skill reaches the companion, never the neighbor"),
            Spilled.Contains(Companion.Id) && Spilled.Contains(Wolf.Id) && !Spilled.Contains(Neighbor.Id));
    });
}
#endif
