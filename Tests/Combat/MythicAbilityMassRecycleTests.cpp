#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Party/PartySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntityManager.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityMassRecipientRecycleTest, "Mythic.Combat.Abilities.MassRecipientRecycle",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FAbilityMassRecipientRecycleTest::RunTest(const FString &) {
    return RunNpcTest(*this, [this](FAutomationTestBase &, FMythicNpcTestWorld &Fixture) {
        auto &World = *Fixture.World;
        auto &Living = *Fixture.Living;
        auto &Manager = *Fixture.Manager;
        auto *Presentation = World.GetSubsystem<UMythicEntityPresentationRegistry>();
        auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        auto *Parties = World.GetSubsystem<UMythicPartySubsystem>();
        const auto Faction = MythicTestIdentity::CivicFaction(Living);
        if (!TestTrue(TEXT("the authority has people, parties and a civic faction"),
            Presentation && Views && Parties && Faction.IsValid())) return false;
        auto *Player = World.SpawnActor<AMythicPlayerState>();
        InitializeAbilityTestPlayer(Player);
        auto *Avatar = InitializeAbilityTestAvatar(Player);
        if (!TestNotNull(TEXT("the player has a body"), Avatar)) return false;
        Player->GetFactionStanding()->SetStanding(Faction, Player->GetFactionStanding()->GetHostileThreshold());
        if (!FillAbilityTestStamina(*Player->GetMythicAbilitySystemComponent(), 100.f)) return false;
        auto *Skills = Player->GetSkillComponent();
        UMythicSkillDefinition *Definitions[] = {
            MakeAbilityWindowTestDefinition(Fixture.Game.Get(), FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash"))),
            MakeAbilityWindowTestDefinition(Fixture.Game.Get(), FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.ObsidianMaw")))};
        Skills->GrantSlot();
        for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(Definitions); ++Slot) {
            RegisterAbilityTestDefinition(Skills, Definitions[Slot], true, false);
            Skills->ServerEquipSkill(Slot, Definitions[Slot]);
        }
        auto *Earlier = Skills->GetWindow(0);
        auto *Later = Skills->GetWindow(1);
        if (!TestTrue(TEXT("both skills are equipped"), Earlier && Later)) return false;
        ON_SCOPE_EXIT {
            for (auto *Window : {Earlier, Later}) {
                if (Window->IsWindowAuthority()) Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
            }
        };

        const auto Spawn = [&] {
            const auto Entity = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::GuardRole(), Faction,
                Avatar->GetActorLocation() + Avatar->GetActorForwardVector() * 400.);
            Fixture.Entities.Add(Entity);
            return Entity;
        };
        const auto Recipient = [&](FMassEntityHandle Entity) {
            FMythicAbilityRecipient Result;
            Result.Entity = Entity;
            Result.Id = MythicMassHit::Subject(Living, Entity).Id;
            return Result;
        };
        const auto IsPublished = [&](FMassEntityHandle Entity, const FMythicEntityId &Id) {
            const auto *View = Views->Find(Entity);
            FMythicEntityId Resolved;
            return View && Views->Resolve(View->Frame.Instance) == Entity
                && Presentation->ResolveAuthorityEntity(View->Frame.Instance, Resolved) && Resolved == Id;
        };
        if (!TestTrue(TEXT("the first skill is cast"), Skills->PressSkill(0) && Earlier->IsWindowAuthority())) return false;
        const auto First = Recipient(Spawn());
        if (!TestTrue(TEXT("clients can see the first guard"), IsPublished(First.Entity, First.Id))) return false;
        const auto Instance = Views->Find(First.Entity)->Frame.Instance;
        const FGuid Unspent = Earlier->BeginAbilityAction(TEXT("Probe"));
        const FGuid Activation = Earlier->GetWindowActivationId();
        if (!TestTrue(TEXT("the first skill holds an unspent hit"), Unspent.IsValid())) return false;

        const auto Attacker = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
        TOptional<FMythicHarmScope> Harm;
        Harm.Emplace(*Earlier, Avatar);
        const auto CanHarm = [&](const FMythicEntityId &Target) { return FMythicHarmScope::Admit(*Earlier, &World, Attacker, Target); };
        TestTrue(TEXT("an independent NPC can be hit"), CanHarm(First.Id));
        TestTrue(TEXT("a second check reuses the decision"), CanHarm(First.Id) && Harm->ResolutionCount == 1 && Harm->ReuseCount == 1);
        TestTrue(TEXT("the guard joins the party"), Parties->AddCompanion(Player->GetCanonicalPlayerKey(), First.Id));
        TestFalse(TEXT("recruitment invalidates the previous verdict"), CanHarm(First.Id));
        TestTrue(TEXT("the companion leaves the party"), Parties->RemoveCompanionFromAnyParty(First.Id));
        TestTrue(TEXT("departure restores ordinary harm"), CanHarm(First.Id));
        const int32 Decided = Harm->ResolutionCount;

        MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&First.Entity, 1));
        Manager.DestroyEntity(First.Entity);
        FMythicEntityId Resolved;
        TestFalse(TEXT("nobody can look up the guard who left"),
            Presentation->ResolveAuthorityEntity(Instance, Resolved) || Views->Resolve(Instance).IsSet());
        const auto Second = Recipient(Spawn());
        if (!TestTrue(TEXT("clients can see the second guard"), IsPublished(Second.Entity, Second.Id))) return false;
        TestTrue(TEXT("a different person stands in the same place"), Second.Id != First.Id && Second.Entity != First.Entity
            && Views->Find(Second.Entity)->Frame.Instance != Instance);
        TestNull(TEXT("the second guard has no party"), Parties->FindLeaderKey(Second.Id));
        TestTrue(TEXT("the second guard receives a fresh verdict"), CanHarm(Second.Id) && Harm->ResolutionCount == Decided + 1);
        Harm.Reset();

        if (!TestTrue(TEXT("the second skill is cast"), Skills->PressSkill(1) && Later->IsWindowAuthority())) return false;
        const FGuid Fresh = Later->BeginAbilityAction(TEXT("Probe"));
        const auto Held = Earlier->ActionGroups.FindRef(Unspent);
        if (!TestTrue(TEXT("the first skill's hit is still live and unspent"), Earlier->IsWindowAuthority()
            && Earlier->GetWindowActivationId() == Activation && Held && Held->Activation == Activation
            && Held->ClaimedTargets.Num() == 1 && Held->ClaimedTargets[0].IsEmpty())) return false;
        TestTrue(TEXT("the second guard is a valid target"), Later->IsValidRecipient(Second, false, true));

        TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
        const auto Before = Fixture.Read(Second.Entity);
        const auto Missed = Earlier->ApplyActionToRecipient(First, Unspent);
        TestTrue(TEXT("a hit held for the first guard cannot reach the second"), !Missed.bAccepted
            && Missed.HealthLost == 0.f && Missed.ShieldAbsorbed == 0.f && Held->ClaimedTargets[0].IsEmpty()
            && Fixture.Read(Second.Entity).Health.Value == Before.Health.Value);
        const auto Hit = Later->ApplyActionToRecipient(Second, Fresh);
        const auto After = Fixture.Read(Second.Entity);
        TestTrue(TEXT("the second skill damages the second guard"), Hit.bAccepted && Hit.HealthLost + Hit.ShieldAbsorbed > 0.f
            && After.Health.Value > 0.f);
        TestEqual(TEXT("an unhurt guard loses the reported health"), After.MaxHealth - After.Health.Value, Hit.HealthLost, .01f);
        TestEqual(TEXT("the guard loses the reported shield"), Before.Shield.Value - After.Shield.Value, Hit.ShieldAbsorbed, .01f);
        const auto Repeated = Later->ApplyActionToRecipient(Second, Fresh);
        return TestTrue(TEXT("one hit cannot reach the same guard twice"), !Repeated.bAccepted
            && Fixture.Read(Second.Entity).Health.Value == After.Health.Value);
    });
}
#endif
