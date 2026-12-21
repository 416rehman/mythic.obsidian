#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Mass/MythicNpcAgent.h"
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "Engine/HitResult.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicTags_GAS.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerDeathClosesTest, "Mythic.Combat.Incident.PlayerDeathCloses",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace {
struct FPlayerDeathScenario final : IAutomationLatentCommand {
    struct FGuard {
        AMythicNpcHusk* Body = nullptr;
        FMassEntityHandle Entity;
        FMythicEntityId Id;
        float Health = 0.f;
        EMythicSchedulePhase Routine = EMythicSchedulePhase::Work;

        bool Remembers(const AMythicPlayerState& Player, const FMassEntityManager& Manager) const {
            FMythicNpcRelation Relation;
            return Player.GetAcquaintanceComponent()->GetRelation(Id, Relation)
                && Relation.HasFlag(EMythicNpcRelationFlags::Wronged)
                && Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Entity).RelevantEventCount > 0;
        }
    };

    FAutomationTestBase &Test;
    TFunction<void(UMythicLivingWorldSubsystem *)> DrainSim;
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    AMythicPlayerState *Player = nullptr;
    AMythicCharacter_Player *Avatar = nullptr;
    UMythicLifeComponent *Life = nullptr;
    FMythicFactionId Faction;
    float Standing = 0.f;
    uint32 Record = 0;
    FGuard Guards[2];
    FMassEntityHandle OtherFight;
    int32 Closures = 0;
    FDelegateHandle Before, After;

    FPlayerDeathScenario(FAutomationTestBase &InTest, TFunction<void(UMythicLivingWorldSubsystem *)> InDrainSim)
        : Test(InTest), DrainSim(MoveTemp(InDrainSim)) {
        Game->InitializeStandalone();
    }

    ~FPlayerDeathScenario() override {
        if (Life) {
            Life->OnDeathResolved.Remove(After);
            Player->GetMythicAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH_PRE).Remove(Before);
        }
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    void CheckClosure(const FMythicDeathRecord &Death) {
        ++Closures;
        Test.TestTrue(TEXT("the terminal record identifies the player and the attacking guard"),
            Life->IsDead() && Death.VictimId == Player->GetPersistentEntityId() && Death.KillerId == Guards[0].Id);
        const auto* Relations = Player->GetFactionStanding();
        Test.TestEqual(TEXT("the player's standing remains"), Relations->GetStanding(Faction), Standing);
        Test.TestTrue(TEXT("faction hostility persists"), Standing <= Relations->GetHostileThreshold());
        auto& World = *Game->GetWorld();
        auto& Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
        const auto Deed = World.GetSubsystemChecked<UMythicLivingWorldSubsystem>()->GetCausalFabric()->GetEvent(Record);
        Test.TestTrue(TEXT("the earlier crime still names the player"), Deed && Deed->PerpEntityId == Death.VictimId);
        Test.TestEqual(TEXT("a late alarm cannot reopen pursuit of a corpse"),
            UMythicCrimeConsequenceSubsystem::DispatchGuardResponse(World, Avatar->GetActorLocation(), Death.VictimId, Faction), 0);
        for (const auto& Guard : Guards) {
            const auto& Fight = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Guard.Entity);
            const auto& Agent = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Guard.Entity);
            Test.TestTrue(TEXT("the player is no longer a target or remembered order"),
                !Fight.Opponent.IsValid() && !Fight.Focus.IsValid() && !Fight.bOrdered);
            Test.TestTrue(TEXT("current shift resumes without another combat move"),
                !Agent.bEngaged && !Agent.bHold && Agent.bReplan
                && Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Guard.Entity).Phase == Guard.Routine);
            Test.TestEqual(TEXT("closing the incident leaves the guard's health alone"), Guard.Body->Health().GetHealth(), Guard.Health);
            Test.TestTrue(TEXT("the witness keeps the report and grudge"), Guard.Remembers(*Player, Manager));
        }
        const auto& Other = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(OtherFight);
        Test.TestTrue(TEXT("a separate pursuit continues without the obsolete order"),
            Other.Opponent == Guards[0].Id && !Other.Focus.IsValid() && !Other.bOrdered
            && Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(OtherFight).bEngaged);
    }

    bool Update() override {
        UWorld *World = Game->GetWorld();
        UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
        UMythicLivingWorldSubsystem *Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
        const auto *Step = GetDefault<UMythicClockSettings>()->SimulationCadence();
        if (!Test.TestTrue(TEXT("clock and simulation cadence are active"), Clock && Living && Step && Step->IntervalSeconds > 0.0)) {
            return true;
        }
        const double Seconds = static_cast<double>(GetDefault<UMythicCombatSettings>()->DownedBleedOutSeconds) + 1.0;
        const int32 Budget = FMath::Max(1, Step->BudgetFor(World->GetNetMode()));
        const int32 Frames = FMath::CeilToInt(Seconds / (Step->IntervalSeconds * Budget));
        Clock->Restore(Clock->GetWorldTime() + Seconds, false);
        for (int32 Index = 0; Index <= Frames; ++Index) {
            World->Tick(LEVELTICK_All, 0.0f);
            if (DrainSim) {
                DrainSim(Living);
            }
        }
        Test.TestEqual(TEXT("bleeding out ends the incident once"), Closures, 1);
        return true;
    }
};

bool CheckPlayerIncident(FAutomationTestBase &Test, const TSharedRef<FPlayerDeathScenario> &Scenario) {
    auto &S = *Scenario;
    auto *World = S.Game->GetWorld();
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Batch = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Test.TestTrue(TEXT("the authority has a population and Decision"), Living && Living->IsSystemActive() && Batch && Mass)) return false;
    auto *Factions = Living->GetFactionDatabase();
    S.Faction = MythicTestIdentity::CivicFaction(*Living);
    FMythicFactionData Data;
    if (!Test.TestTrue(TEXT("the population has a civic faction"), Factions->GetFaction(S.Faction, Data))) return false;
    S.Player = World->SpawnActor<AMythicPlayerState>();
    if (!Test.TestNotNull(TEXT("the player has a character"), S.Player)) return false;
    InitializeAbilityTestPlayer(S.Player, false);
    S.Avatar = InitializeAbilityTestAvatar(S.Player);
    if (!Test.TestNotNull(TEXT("the player has a possessed body"), S.Avatar)) return false;
    S.Life = UMythicLifeComponent::FindHealthComponent(S.Avatar);
    auto *Standing = S.Player->GetFactionStanding();
    auto *Contacts = S.Player->GetAcquaintanceComponent();
    auto *Target = S.Player->GetMythicAbilitySystemComponent();
    if (!Test.TestTrue(TEXT("the player has life, faction and memory"), Target && S.Life && Standing && Contacts)) return false;
    Standing->ServerAdjustStanding(S.Faction, Standing->GetHostileThreshold() - Standing->GetStanding(S.Faction));
    S.Standing = Standing->GetStanding(S.Faction);
    if (!Test.TestTrue(TEXT("the faction is hostile to the player"), S.Standing <= Standing->GetHostileThreshold())) return false;

    auto &Manager = Mass->GetMutableEntityManager();
    const auto MaxHealth = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const float Full = Target->GetNumericAttribute(MaxHealth);
    if (!Test.TestTrue(TEXT("the player has positive max health"), Full > 0.f)) return false;
    for (auto& Guard : S.Guards) {
        Guard.Body = MythicTestIdentity::SpawnCombatant(*Living, MythicTestIdentity::GuardRole(), S.Faction);
        if (!Test.TestNotNull(TEXT("a guard enters combat"), Guard.Body)) return false;
        Guard.Entity = Guard.Body->GetMassSource();
        Guard.Id = Guard.Body->GetEntityId();
        auto* ASC = Guard.Body->GetAbilitySystemComponent();
        ASC->SetNumericAttributeBase(MaxHealth, Full);
        UMythicAttributeSet_Life::SeedHealth(*ASC, Full * GetDefault<UMythicCombatSettings>()->ReviveHealthFraction);
        Contacts->ServerRecordInteraction(Guard.Id, Data.FactionTag, EMythicNpcInteraction::Attacked);
    }
    S.OtherFight = MythicTestIdentity::SpawnNpc(*Living, MythicTestIdentity::GuardRole(), S.Faction);
    if (!Test.TestTrue(TEXT("a third guard has another opponent"), S.OtherFight.IsSet())) return false;
    S.Avatar->SetActorLocation(S.Guards[0].Body->GetActorLocation(), false, nullptr, ETeleportType::TeleportPhysics);

    // Both guards remember an earlier crime by this player, independently of the incident that kills them.
    FMythicWorldEvent Attack;
    Attack.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Crime;
    Attack.PerpEntityId = S.Player->GetPersistentEntityId();
    Attack.PrimaryFaction = S.Faction;
    if (!Test.TestTrue(TEXT("World Record accepts the prior crime"), Living->SubmitWorldEvent(Attack))) return false;
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    S.Record = Living->GetCausalFabric()->GetTotalEventCount();
    const auto Record = Living->GetCausalFabric()->GetEvent(S.Record);
    if (!Test.TestTrue(TEXT("the published deed names this player"),
        !Writer.IsError() && Record.IsSet() && Record->PerpEntityId == S.Player->GetPersistentEntityId())) return false;
    const auto PlayerId = S.Player->GetPersistentEntityId();
    const int32 Responders = UMythicCrimeConsequenceSubsystem::DispatchGuardResponse(
        *World, S.Avatar->GetActorLocation(), PlayerId, S.Faction);
    if (!Test.TestEqual(TEXT("all three guards receive the order"), Responders, 3)) return false;
    S.Guards[1].Routine = EMythicSchedulePhase::Rest;
    for (const auto& Guard : S.Guards) {
        Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(Guard.Entity).RecordWitness();
        if (!Test.TestTrue(TEXT("the guard remembers the attack"), Guard.Remembers(*S.Player, Manager))) return false;
        Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Guard.Entity).Phase = Guard.Routine;
        Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Guard.Entity).Opponent = PlayerId;
        Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Guard.Entity).Pursue(S.Avatar->GetActorLocation(), 0.f, true);
    }
    Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(S.OtherFight).Opponent = S.Guards[0].Id;
    Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(S.OtherFight).Pursue(S.Guards[0].Body->GetActorLocation(), 0.f, false);
    UMythicCognitiveBrainSubsystem::FPlayerThreat Party[] = {{}, {PlayerId}};
    UMythicCognitiveBrainSubsystem::CheckPlayerThreats(*World, MakeArrayView(Party));
    Test.TestTrue(TEXT("Decision finds the targeted sleeper even after another pawn leaves"),
             !Party[0].bKnownToHostiles && Party[1].bKnownToHostiles);

    auto *Source = S.Guards[0].Body->GetAbilitySystemComponent();
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetPowerAttribute(), 1.f);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Full);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(), 1.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetShieldAttribute(), 0.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(), 0.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.f);
    UMythicAttributeSet_Life::SeedHealth(*Target, 1.f);
    const auto Handle = Source->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, S.Guards[0].Body));
    const auto *Spec = Source->FindAbilitySpecFromHandle(Handle);
    auto *Ability = Spec ? Cast<UMythicGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
    if (!Test.TestNotNull(TEXT("the guard has a real damage ability"), Ability)) return false;

    S.Before = Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH_PRE).AddLambda(
        [&Test, &S](const FGameplayEventData*) {
            const auto& MassManager = S.Game->GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
            for (auto& Guard : S.Guards) {
                Test.TestTrue(TEXT("the player is still targeted before terminal death"),
                    MassManager.GetFragmentDataChecked<FMythicNpcFightFragment>(Guard.Entity).Opponent == S.Player->GetPersistentEntityId());
                Guard.Health = Guard.Body->Health().GetHealth();
            }
        });
    S.After = S.Life->OnDeathResolved.AddRaw(&S, &FPlayerDeathScenario::CheckClosure);
    World->GetTimerManager().Tick(0.f);
    FHitResult Hit;
    Hit.HitObjectHandle = FActorInstanceHandle(S.Avatar);
    Ability->ApplyDamageContainer(MythicWeaponDamage::MakeDamageContainer(), {Hit}, {});
    if (S.Life->IsDowned()) {
        Test.TestEqual(TEXT("the co-op rescue window keeps the incident open"), S.Closures, 0);
        FAutomationTestFramework::Get().EnqueueLatentCommand(Scenario);
        return true;
    }
    return Test.TestEqual(TEXT("an immediate terminal hit ends the incident once"), S.Closures, 1);
}
}

bool FMythicPlayerDeathClosesTest::RunTest(const FString &Parameters) {
    auto Scenario = MakeShared<FPlayerDeathScenario>(*this, [](UMythicLivingWorldSubsystem *Living) {
        if (Living && Living->SimThread) {
            Living->SimThread->FinishDispatchedWork();
        }
    });
    auto *World = Scenario->Game->GetWorld();
    if (!TestTrue(TEXT("the authority starts"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Scenario, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Scenario->Game, [&] {
            TestTrue(TEXT("the guard's hit resolves against this player"), CheckPlayerIncident(*this, Scenario));
        });
    }));
    return true;
}

#endif
