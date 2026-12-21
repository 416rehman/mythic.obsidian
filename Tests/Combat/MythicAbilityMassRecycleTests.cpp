#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Mass/MythicNpcAgent.h"
#include "Replication/MythicNpcReplication.h"
#include "AI/Party/PartySubsystem.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Player/MythicFactionStandingComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "UObject/ObjectKey.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityMassRecipientRecycleTest,"Mythic.Combat.Abilities.MassRecipientRecycle",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityMassRecipientRecycleTest::RunTest(const FString&) {
    const int32 OriginalContexts = GEngine->GetWorldContexts().Num();
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    UWorld* World = Game->GetWorld();
    bool bQueued = false;
    ON_SCOPE_EXIT { if (!bQueued) DestroyOwnedAbilityTestWorld(Game.Get()); };

    // A dedicated process reports server mode even for a world without a net driver.
    const ENetMode ExpectedMode = IsRunningDedicatedServer() ? NM_DedicatedServer : NM_Standalone;
    if (!TestTrue(TEXT("fixture owns a separate authoritative game world"),
            World && World->WorldType == EWorldType::Game && World->GetGameInstance() == Game.Get()
            && !World->GetNetDriver() && World->GetNetMode() == ExpectedMode
            && GEngine->GetWorldContexts().Num() == OriginalContexts + 1)) return false;
    const TActorIterator<AMythicLivingWorldReplicator> EarlyReplicator(World);
    if (!TestFalse(TEXT("the temporary world has no LivingWorld replicator"), static_cast<bool>(EarlyReplicator))) return false;
    if (!TestTrue(TEXT("the gameplay world establishes authority"),World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    int32 Replicators = 0;
    for (TActorIterator<AMythicLivingWorldReplicator> It(World); It; ++It) {
        if (!TestTrue(TEXT("the replicator has a dynamic network identity"),
            !It->bNetLoadOnClient && !It->IsNetStartupActor() && !It->IsNameStableForNetworking())) return false;
        ++Replicators;
    }
    if (!TestEqual(TEXT("one LivingWorld replicator belongs to the authoritative world"),Replicators,1)) return false;
    auto Verify = [this, Game, World] {
        auto* LWS=World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto* Mass=World->GetSubsystem<UMassEntitySubsystem>();
        auto* PresentationRegistry=World->GetSubsystem<UMythicEntityPresentationRegistry>();
        auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        if (!TestTrue(TEXT("authority registries exist"), LWS && Mass && Views && PresentationRegistry && LWS->GetFactionDatabase())) return false;
        const auto Faction = MythicTestIdentity::CivicFaction(*LWS);
        if (!TestTrue(TEXT("the world has a civic faction"), Faction.IsValid())) return false;
        auto* Player=World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player); auto* Avatar=InitializeAbilityTestAvatar(Player);
        if (!TestNotNull(TEXT("production player avatar initializes"),Avatar)) return false;
        Player->GetFactionStanding()->SetStanding(Faction, Player->GetFactionStanding()->GetHostileThreshold());
        auto* ASC=Player->GetMythicAbilitySystemComponent(); auto* Skills=Player->GetSkillComponent();
        if (!FillAbilityTestStamina(*ASC, 100.f)) return false;
        auto* A=MakeAbilityWindowTestDefinition(Game.Get(),FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash")));
        auto* B=MakeAbilityWindowTestDefinition(Game.Get(),FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.ObsidianMaw")));
        RegisterAbilityTestDefinition(Skills,A,true,false); RegisterAbilityTestDefinition(Skills,B,true,false); Skills->GrantSlot();
        Skills->ServerEquipSkill(0,A); Skills->ServerEquipSkill(1,B);
        auto* SpecA=FindAbilityTestSpec(ASC,A); auto* SpecB=FindAbilityTestSpec(ASC,B);
        if (!TestTrue(TEXT("both probes use real granted Q/E specs"),SpecA && SpecB)) return false;
        auto* WindowA=Cast<UMythicGA_AbilityWindow>(SpecA->GetPrimaryInstance()); auto* WindowB=Cast<UMythicGA_AbilityWindow>(SpecB->GetPrimaryInstance());
        if (!TestTrue(TEXT("both probes are production windows"),WindowA && WindowB)) return false;
        auto& Manager=Mass->GetMutableEntityManager();
        const auto Spawn = [&] {
            return MythicTestIdentity::SpawnNpc(*LWS, MythicTestIdentity::GuardRole(), Faction,
                Avatar->GetActorLocation() + Avatar->GetActorForwardVector() * 400.);
        };
        const auto Retire = [&](FMassEntityHandle Entity) {
            if (!Manager.IsEntityActive(Entity)) return;
            MythicTestIdentity::ReleaseEffectHost(*LWS, Entity);
            MythicNpcSpawner::ReleaseAgents(Manager, MakeArrayView(&Entity, 1));
            Manager.DestroyEntity(Entity);
            if (LWS->HasHuskDemand(Entity)) MythicTestIdentity::ReleaseEffectHost(*LWS, Entity);
        };
        const auto CheckBinding = [&](FMassEntityHandle Entity, const AMythicNpcHusk* Host) {
            const auto* View = Views->Find(Entity);
            FMythicEntityId Id;
            return View && Host && Host->GetMassSource() == Entity && Host->GetActivation()
                && Views->Resolve(View->Frame.Instance) == Entity && PresentationRegistry->ResolveAuthorityEntity(View->Frame.Instance, Id)
                && Host->GetEntityId() == Id && LWS->FindHusk(Entity) == Host;
        };
        FMassEntityHandle EA, EB;
        const auto CleanupEntities=[&]() {
            if (WindowA->IsWindowAuthority()) WindowA->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
            if (WindowB->IsWindowAuthority()) WindowB->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
            Retire(EA);
            Retire(EB);
        };
        bool bCleaned=false; ON_SCOPE_EXIT { if (!bCleaned) CleanupEntities(); };
        if (!TestTrue(TEXT("first action activates through real GAS"), TryActivateTestWindow(*ASC, SpecA->Handle) && WindowA->IsWindowAuthority())) return false;
        EA = Spawn();
        auto* OriginalActor = MythicTestIdentity::BorrowForEffect(*LWS, EA);
        if (!TestTrue(TEXT("the guard was placed in Mass"), Manager.IsEntityActive(EA))
            || !TestNotNull(TEXT("the guard can borrow a test actor"), OriginalActor)
            || !TestTrue(TEXT("the first host matches the published Mass identity"), CheckBinding(EA, OriginalActor))) return false;
        const FObjectKey OriginalKey(OriginalActor);
        const auto OldIdentity = OriginalActor->GetEntityId();
        const auto OldInstance = Views->Find(EA)->Frame.Instance;
        const auto OldActivation = OriginalActor->GetActivation();
        if (!TestTrue(TEXT("retain the first recipient"), WindowA->TryVisitAbilityTarget(TEXT("RecycleProbe"), OriginalActor, 1))) return false;
        const FGuid H1=WindowA->BeginAbilityAction(TEXT("Probe")); if (!TestTrue(TEXT("first unspent action exists"),H1.IsValid())) return false;
        const FGuid ActivationA=WindowA->GetWindowActivationId();
        auto *Parties = World->GetSubsystem<UMythicPartySubsystem>();
        if (!TestNotNull(TEXT("the authority party registry exists"), Parties)) return false;
        TOptional<FMythicHarmScope> Harm;
        Harm.Emplace(*WindowA, Avatar);
        TestTrue(TEXT("an independent NPC can be hit"), FMythicHarmScope::Admit(*WindowA, Avatar, OriginalActor));
        TestTrue(TEXT("a second check for this host reuses the decision"),
            FMythicHarmScope::Admit(*WindowA, Avatar, OriginalActor) && Harm->ResolutionCount == 1 && Harm->ReuseCount == 1);
        TestTrue(TEXT("the real Mass identity joins the party"), Parties->AddCompanion(Player->GetCanonicalPlayerKey(), OldIdentity));
        TestFalse(TEXT("recruitment invalidates the previous verdict"), FMythicHarmScope::Admit(*WindowA, Avatar, OriginalActor));
        TestTrue(TEXT("the companion departs through the owner index"), Parties->RemoveCompanionFromAnyParty(OldIdentity));
        TestTrue(TEXT("departure restores ordinary harm"), FMythicHarmScope::Admit(*WindowA, Avatar, OriginalActor));
        const int32 BeforeReuse = Harm->ResolutionCount;
        if (!TestTrue(TEXT("the host returns to the pool"), MythicTestIdentity::ReleaseEffectHost(*LWS, EA))) return false;
        TestTrue(TEXT("the parked host has no life or identity binding"),
            !LWS->FindHusk(EA) && !OriginalActor->GetMassSource().IsSet() && !OriginalActor->GetEntityId().IsValid() && !OriginalActor->GetActivation());
        TestTrue(TEXT("the visible person outlives the host lease"), Views->Resolve(OldInstance) == EA);
        Retire(EA);
        FMythicEntityId Resolved;
        TestFalse(TEXT("the retired incarnation leaves the authority registry"), PresentationRegistry->ResolveAuthorityEntity(OldInstance, Resolved));
        TestFalse(TEXT("the retired incarnation leaves the view index"), Views->Resolve(OldInstance).IsSet());
        EB = Spawn();
        auto* Reused = MythicTestIdentity::BorrowForEffect(*LWS, EB);
        if (!TestTrue(TEXT("the second host matches its new Mass identity"), CheckBinding(EB, Reused))) return false;
        if (!TestTrue(TEXT("the exact same host now serves a different person"), Reused == OriginalActor && FObjectKey(Reused) == OriginalKey
            && Reused->GetActivation() != OldActivation && Reused->GetEntityId() != OldIdentity && EA != EB)) return false;
        const auto NewInstance = Views->Find(EB)->Frame.Instance;
        TestTrue(TEXT("a new recipient gets a fresh incarnation"), NewInstance != OldInstance);
        TestNull(TEXT("the new person has no previous party binding"), Parties->FindLeaderKey(Reused->GetEntityId()));
        TestTrue(TEXT("the new person receives a fresh verdict"), FMythicHarmScope::Admit(*WindowA, Avatar, Reused));
        TestEqual(TEXT("body reuse costs one required re-resolution"), Harm->ResolutionCount, BeforeReuse + 1);
        Harm.Reset();
        if (!TestTrue(TEXT("fresh action activates with its own cooldown identity"), TryActivateTestWindow(*ASC, SpecB->Handle) && WindowB->IsWindowAuthority())) return false;
        const FGuid H2=WindowB->BeginAbilityAction(TEXT("Probe")); if (!TestTrue(TEXT("fresh unspent action exists"),H2.IsValid())) return false;
        const auto OldGroup = WindowA->ActionGroups.FindRef(H1);
        if (!TestTrue(TEXT("the original activation and action are still live and unspent"),
            WindowA->IsWindowAuthority() && WindowA->GetWindowActivationId() == ActivationA && OldGroup
            && OldGroup->Activation == ActivationA
            && OldGroup->ClaimedTargets.Num() == 1 && OldGroup->ClaimedTargets[0].IsEmpty())) return false;
        const auto Group = WindowB->ActionGroups.FindRef(H2);
        if (!TestTrue(TEXT("An offensive group can hit Mass before any actor needs an effect"),
            Group && Group->Damage.Effect && !Group->ActorApplication.IsValid())) return false;
        TestTrue(TEXT("a fresh action passes the other target gates"), WindowB->IsValidAbilityTarget(Reused, false, true));
        auto* TargetASC=Reused->GetAbilitySystemComponent();
        // This fixture destroys its world before an async impact cue can finish loading.
        TargetASC->bSuppressGameplayCues = true;
        TargetASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(),0);
        const auto Health=[&]() { return TargetASC->GetSet<UMythicAttributeSet_Life>()->GetHealth(); };
        const auto Shield=[&]() { return TargetASC->GetSet<UMythicAttributeSet_Defense>()->GetShield(); };
        const float HealthBefore = Health(), ShieldBefore = Shield();
        const auto Stale = WindowA->ApplyAbilityAction(Reused, H1);
        TestTrue(TEXT("a stale action cannot damage the second recipient"),
            !Stale.bAccepted && Stale.HealthLost == 0 && Stale.ShieldAbsorbed == 0 && Health() == HealthBefore && Shield() == ShieldBefore);
        const auto Fresh = WindowB->ApplyAbilityAction(Reused, H2);
        TestTrue(TEXT("Only the accepted actor contact needs an application effect"),
            !OldGroup->ActorApplication.IsValid() && Group->ActorApplication.IsValid()
            && *Group->ActorApplication.Data->CapturedSourceTags.GetAggregatedTags() == *Group->Damage.Tags.GetAggregatedTags());
        TestTrue(TEXT("a fresh activation settles damage on the second NPC"),
            Fresh.bAccepted && Fresh.HealthLost + Fresh.ShieldAbsorbed > 0 && Health() > 0
            && FMath::IsNearlyEqual(HealthBefore - Health(), Fresh.HealthLost)
            && FMath::IsNearlyEqual(ShieldBefore - Shield(), Fresh.ShieldAbsorbed));
        CleanupEntities(); bCleaned=true;
        TestFalse(TEXT("both Mass rows have retired"), Manager.IsEntityValid(EA) || Manager.IsEntityValid(EB));
        TestFalse(TEXT("no active leases remain"), LWS->FindHusk(EA) || LWS->FindHusk(EB));
        TestFalse(TEXT("both incarnations have retired"), Views->Resolve(OldInstance).IsSet() || Views->Resolve(NewInstance).IsSet());
        TestFalse(TEXT("both activations ended"), WindowA->IsActive() || WindowB->IsActive());
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Game, World, OriginalContexts,
            Verify = MoveTemp(Verify), Equipment = FMythicTestItemCatalog()] {
        if (!Equipment.RunWhenReady(*this, *Game, [&] {
            TestTrue(TEXT("the reused actor responds only to a fresh action"), Verify());
        })) return false;
        DestroyOwnedAbilityTestWorld(Game.Get());
        TestNull(TEXT("the temporary world is gone"), GEngine->GetWorldContextFromWorld(World));
        TestEqual(TEXT("world contexts restored"), GEngine->GetWorldContexts().Num(), OriginalContexts);
        return true;
    }));
    bQueued = true;
    return true;
}
#endif
