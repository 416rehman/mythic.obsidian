#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCAIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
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
#include "Settings/MythicPopulationSettings.h"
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
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerDeathClosesTest, "Mythic.Combat.Incident.PlayerDeathCloses",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace {
struct FPlayerDeathScenario final : IAutomationLatentCommand {
    struct FGuard {
        AMythicNPCCharacter *Body = nullptr;
        AMythicAIController *AI = nullptr;
        uint32 NameSeed = 0;
        float Health = 0.f;
        EMythicDesireType Routine = EMythicDesireType::FollowSchedule;

        bool Remembers(const AMythicPlayerState &Player, uint32 Record) const {
            FMythicNpcRelation Relation;
            return Player.GetAcquaintanceComponent()->GetRelation(NameSeed, Relation)
                && Relation.HasFlag(EMythicNpcRelationFlags::Wronged)
                && Body->CognitiveBrain->GetBeliefs().ContainsByPredicate([Record](const FMythicBelief &Belief) {
                    return Belief.SourceEventId == Record;
                });
        }
    };

    FAutomationTestBase &Test;
    TFunction<void(UMythicLivingWorldSubsystem *)> DrainSim;
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    AMythicPlayerState *Player = nullptr;
    AMythicCharacter_Player *Avatar = nullptr;
    UMythicLifeComponent *Life = nullptr;
    FMythicFactionId Faction;
    float Heat = 0.f;
    uint32 Record = 0;
    FGuard Guards[2];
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
        Test.TestTrue(TEXT("one terminal record identifies the player and the guard"),
            Life->IsDead() && Death.VictimId == Player->GetPersistentEntityId() && Death.KillerId.IsValid());
        Test.TestEqual(TEXT("the player's heat remains"), -Player->GetFactionStanding()->GetStanding(Faction), Heat);
        for (const auto &Guard : Guards) {
            Test.TestTrue(TEXT("the controller and its visible body have left combat"),
                !Guard.AI->GetCurrentHostileTarget() && !Guard.Body->GetEngagedTarget() && Guard.AI->GetFocusActor() != Avatar);
            const auto &Intention = Guard.Body->CognitiveBrain->GetCurrentIntention();
            Test.TestTrue(TEXT("the current Mass schedule replaces pursuit immediately"),
                Intention.bValid && Intention.Desire.Type == Guard.Routine);
            Test.TestEqual(TEXT("closing the incident leaves the guard's health alone"),
                Guard.Body->GetAbilitySystemComponent()->GetNumericAttribute(UMythicAttributeSet_Life::GetHealthAttribute()), Guard.Health);
            Test.TestTrue(TEXT("the witness keeps the deed and the personal grudge"), Guard.Remembers(*Player, Record));
            Test.TestTrue(TEXT("faction hostility persists"), Guard.AI->GetTeamAttitudeTowards(*Avatar) == ETeamAttitude::Hostile);
            Guard.AI->ForceEngageTarget(Avatar);
            Test.TestNull(TEXT("a late order cannot reopen pursuit of a corpse"), Guard.AI->GetCurrentHostileTarget());
        }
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
}

bool FMythicPlayerDeathClosesTest::RunTest(const FString &Parameters) {
    auto Scenario = MakeShared<FPlayerDeathScenario>(*this, [](UMythicLivingWorldSubsystem *Living) {
        if (Living && Living->SimThread) {
            Living->SimThread->FinishDispatchedWork();
        }
    });
    auto &S = *Scenario;
    auto *World = S.Game->GetWorld();
    if (!TestTrue(TEXT("the authority starts"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Living = S.Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Batch = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("the authority has a population and Decision"), Living && Living->IsSystemActive() && Batch && Mass)) return false;
    auto *Factions = Living->GetFactionDatabase();
    Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Row) {
        if (!S.Faction.IsValid() && Row.bCanNegotiate && Row.bHasCivilianPopulation) S.Faction = Id;
    });
    FMythicFactionData Data;
    auto *People = Living->GetPersistentNPCRegistry();
    UClass *GuardClass = MythicPedFactory::GetKinds().LoadRoleBody();
    if (!TestTrue(TEXT("the shipped population has guards"), People && GuardClass && Factions->GetFaction(S.Faction, Data))) return false;
    S.Player = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("the player has a character"), S.Player)) return false;
    InitializeAbilityTestPlayer(S.Player, false);
    S.Avatar = InitializeAbilityTestAvatar(S.Player);
    if (!TestNotNull(TEXT("the player has a possessed body"), S.Avatar)) return false;
    S.Life = UMythicLifeComponent::FindHealthComponent(S.Avatar);
    auto *Standing = S.Player->GetFactionStanding();
    auto *Contacts = S.Player->GetAcquaintanceComponent();
    auto *Target = S.Player->GetMythicAbilitySystemComponent();
    if (!TestTrue(TEXT("the player has life, faction and memory"), Target && S.Life && Standing && Contacts)) return false;
    Standing->ServerAdjustStanding(S.Faction, Standing->GetHostileThreshold() - Standing->GetStanding(S.Faction));
    S.Heat = -Standing->GetStanding(S.Faction);
    if (!TestTrue(TEXT("the player is wanted"), S.Heat > 0.f)) return false;

    auto &Manager = Mass->GetMutableEntityManager();
    const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct(), FMythicPersonalityFragment::StaticStruct(),
        FMythicConditionFragment::StaticStruct(), FMythicScheduleFragment::StaticStruct()};
    const auto Archetype = Manager.CreateArchetype(MakeArrayView(Composition));
    const auto Health = UMythicAttributeSet_Life::GetHealthAttribute();
    const auto MaxHealth = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const float Full = Target->GetNumericAttribute(MaxHealth);
    if (!TestTrue(TEXT("the player has positive max health"), Full > 0.f)) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    for (auto &Guard : S.Guards) {
        const auto Entity = Manager.CreateEntity(Archetype);
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::SetRole(Identity, MythicTestIdentity::GuardRole(), S.Faction);
        if (!MythicPedFactory::CreateGeneratedIdentity(*People,
            EMythicEntityIdentityProvenance::SettlementPopulation, Identity, true)) return false;
        auto &Personality = Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Entity);
        Personality = FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), Data.Ideology, Living->GetRoleCatalog().Find(Identity.GetRoleTag()));
        Guard.NameSeed = Identity.GetNameSeed();
        Guard.Body = World->SpawnActor<AMythicNPCCharacter>(GuardClass, FTransform::Identity, Spawn);
        if (!TestTrue(TEXT("the guard has a body and brain"), Guard.Body && Guard.Body->CognitiveBrain)) return false;
        Guard.Body->BindDesignerIdentity(Identity.GetEntityId());
        Guard.Body->InitializeASC();
        auto *ASC = Guard.Body->GetAbilitySystemComponent();
        ASC->SetNumericAttributeBase(MaxHealth, Full);
        ASC->SetNumericAttributeBase(Health, Full * GetDefault<UMythicCombatSettings>()->ReviveHealthFraction);
        auto *Brain = Guard.Body->CognitiveBrain;
        if (!Brain->IsRegistered()) Brain->RegisterComponent();
        if (!Brain->HasBegunPlay()) {
            Brain->RegisterAllComponentTickFunctions(true);
            Brain->BeginPlay();
        }
        Brain->InitializeBrain(S.Faction, Identity.Cell, Personality, Entity, S.Faction, Identity.GetRoleTag());
        Guard.AI = Cast<AMythicAIController>(Guard.Body->GetController());
        if (!Guard.AI) {
            Guard.AI = World->SpawnActor<AMythicNPCAIController>();
            if (!TestNotNull(TEXT("the guard has a controller"), Guard.AI)) return false;
            Guard.AI->Possess(Guard.Body);
        }
        Contacts->ServerRecordInteraction(Guard.NameSeed, Data.FactionTag, EMythicNpcInteraction::Attacked);
    }

    // Both guards remember an earlier crime by this player, independently of the incident that kills them.
    FMythicWorldEvent Attack;
    Attack.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CategoryFlags = EMythicEventCategory::Combat | EMythicEventCategory::Crime;
    Attack.PerpEntityId = S.Player->GetPersistentEntityId();
    Attack.PrimaryFaction = S.Faction;
    if (!TestTrue(TEXT("World Record accepts the prior crime"), Living->SubmitWorldEvent(Attack))) return false;
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Living->SaveLivingWorld(Writer);
    S.Record = Living->GetCausalFabric()->GetTotalEventCount();
    const auto Record = Living->GetCausalFabric()->GetEvent(S.Record);
    if (!TestTrue(TEXT("the published deed names this player"),
        !Writer.IsError() && Record.IsSet() && Record->PerpEntityId == S.Player->GetPersistentEntityId())) return false;
    for (const auto &Guard : S.Guards) Guard.Body->CognitiveBrain->OnSignificantEvent(Attack.EventTag, Attack.Cell);
    Batch->RunDue(0.f);

    // The shift changes while fighting, after the last decision batch.
    S.Guards[1].Routine = EMythicDesireType::Rest;
    for (const auto &Guard : S.Guards) {
        if (!TestTrue(TEXT("each guard remembers the player's attack"), Guard.Remembers(*S.Player, S.Record))) return false;
        auto &Schedule = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Guard.Body->CognitiveBrain->GetSourceEntity());
        Schedule.Phase = Guard.Routine == EMythicDesireType::Rest ? EMythicSchedulePhase::Rest : EMythicSchedulePhase::Work;
        Guard.AI->ForceEngageTarget(S.Avatar);
        if (!TestTrue(TEXT("both guards are pursuing the player"),
            Guard.AI->GetCurrentHostileTarget() == S.Avatar && Guard.Body->GetEngagedTarget() == S.Avatar)) return false;
    }
    UMythicCognitiveBrainSubsystem::FPlayerThreat Party[] = {{nullptr}, {S.Avatar}};
    UMythicCognitiveBrainSubsystem::CheckPlayerThreats(*World, MakeArrayView(Party));
    TestTrue(TEXT("Decision finds the targeted sleeper even after another pawn leaves"),
             !Party[0].bKnownToHostiles && Party[1].bKnownToHostiles);

    auto *Source = S.Guards[0].Body->GetAbilitySystemComponent();
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetPowerAttribute(), 1.f);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Full);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(), 1.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetShieldAttribute(), 0.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(), 0.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.f);
    Target->SetNumericAttributeBase(Health, 1.f);
    const auto Handle = Source->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, S.Guards[0].Body));
    const auto *Spec = Source->FindAbilitySpecFromHandle(Handle);
    auto *Ability = Spec ? Cast<UMythicGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
    if (!TestNotNull(TEXT("the guard has a real damage ability"), Ability)) return false;

    S.Before = Target->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DEATH_PRE).AddLambda(
        [this, &S, Health](const FGameplayEventData *) {
            for (auto &Guard : S.Guards) {
                TestTrue(TEXT("the player is still targeted before terminal death"), Guard.AI->GetCurrentHostileTarget() == S.Avatar);
                Guard.Health = Guard.Body->GetAbilitySystemComponent()->GetNumericAttribute(Health);
            }
        });
    S.After = S.Life->OnDeathResolved.AddRaw(&S, &FPlayerDeathScenario::CheckClosure);
    World->GetTimerManager().Tick(0.f);
    FHitResult Hit;
    Hit.HitObjectHandle = FActorInstanceHandle(S.Avatar);
    Ability->ApplyDamageContainer(MythicWeaponDamage::MakeDamageContainer(), {Hit}, {});
    if (S.Life->IsDowned()) {
        TestEqual(TEXT("the co-op rescue window keeps the incident open"), S.Closures, 0);
        FAutomationTestFramework::Get().EnqueueLatentCommand(Scenario);
        return true;
    }
    return TestEqual(TEXT("an immediate terminal hit ends the incident once"), S.Closures, 1);
}

#endif
