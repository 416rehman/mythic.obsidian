#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/NPCs/MythicNpcHusk.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassMovementFragments.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"

namespace { struct FLifeWorld; }

class FMythicEntityLifeKeyedTest : public FAutomationTestBase {
public:
    FMythicEntityLifeKeyedTest(const FString &InName, const bool bInComplexTask)
        : FAutomationTestBase(InName, bInComplexTask) {}

    virtual EAutomationTestFlags GetTestFlags() const override {
        return EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter;
    }
    virtual uint32 GetRequiredDeviceNum() const override { return 1; }
    virtual FString GetBeautifiedTestName() const override { return TEXT("Mythic.Combat.Life.EntityKeyed"); }
    virtual void GetTests(TArray<FString> &OutBeautifiedNames, TArray<FString> &OutTestCommands) const override {
        OutBeautifiedNames.Add(TEXT("Mythic.Combat.Life.EntityKeyed"));
        OutTestCommands.Add(FString());
    }
    virtual bool RunTest(const FString &Parameters) override;
    bool ExerciseLife(FLifeWorld &Scene);

    static void DrainLifeClock(UWorld *World, UMythicLivingWorldSubsystem *Living, double AdvanceSeconds);
    static bool StepMovementSample(UWorld *World, UMythicLivingWorldSubsystem *Living, double IntervalSeconds);
};

namespace {
FMythicEntityLifeKeyedTest GMythicEntityLifeKeyedTestInstance(TEXT("FMythicEntityLifeKeyedTest"), false);

bool ApplyBlow(UMythicAbilitySystemComponent *SourceASC, UMythicAbilitySystemComponent *TargetASC, float DamageAmount) {
    if (!SourceASC || !TargetASC) {
        return false;
    }
    SourceASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetPowerAttribute(), 1.0f);
    SourceASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(), 1.0f);
    SourceASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), DamageAmount);

    FGameplayEffectContextHandle Context = SourceASC->MakeEffectContext();
    if (FMythicGameplayEffectContext *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
        MythicCtx->DamageOrigin = GAS_HIT_NATURALATTACK;
    }
    const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.0f, Context);
    if (!Spec.IsValid()) {
        return false;
    }
    SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetASC);
    return true;
}

struct FHuskAgent {
    AActor *Actor = nullptr;
    UMythicAbilitySystemComponent *ASC = nullptr;
    UMythicLifeComponent *Life = nullptr;
    FMassEntityHandle Entity;
    FMythicEntityId EntityId;
};

struct FLifeWorld {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    FHuskAgent Helper;
    int32 Characters = 0;

    ~FLifeWorld() { DestroyOwnedAbilityTestWorld(Game.Get()); }
};

bool BuildHuskAgent(UMythicLivingWorldSubsystem &Living, FMassEntityManager &Manager, const FVector &Location,
                    bool bRevivable, FHuskAgent &Out) {
    FMythicPedSpawnRequest Request;
    Request.Location = Location;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(Location);
    Request.Role = MythicTestIdentity::GuardRole();
    MythicPedFactory::FRoleBatch Roles;
    FMythicHumanoidPedData Ped;
    if (!MythicPedFactory::Resolve(Living, Request, Roles) || !MythicPedFactory::PrepareSpawn(Living, Request, Roles, Ped)) return false;
    const auto Created = MythicPedFactory::CreateHumanoidEntities(Manager, MakeArrayView(&Ped, 1));
    if (Created.IsEmpty()) return false;
    Out.Entity = Created[0];
    Out.EntityId = Ped.Identity.GetEntityId();
    Manager.GetFragmentDataChecked<FMythicConditionFragment>(Out.Entity).Values.Life.bRevivable = bRevivable;
    const MythicPedFactory::FAgentSite Site{Out.Entity, Location};
    MythicPedFactory::ActivateAgents(Manager, Living, MakeArrayView(&Site, 1));
    auto *Body = Living.ClaimHit(Out.Entity, Out.EntityId);
    if (!Body) return false;
    Out.Actor = Body;
    Out.ASC = &Body->Abilities();
    Out.Life = &Body->Health();
    return Out.Life->IsInitialized();
}

int32 CountWorldCharacters(UWorld *World) {
    int32 Count = 0;
    for (TActorIterator<ACharacter> It(World); It; ++It) {
        ++Count;
    }
    return Count;
}
}

void FMythicEntityLifeKeyedTest::DrainLifeClock(UWorld *World, UMythicLivingWorldSubsystem *Living, double AdvanceSeconds) {
    UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const FMythicCadence *Step = GetDefault<UMythicClockSettings>()->SimulationCadence();
    if (!World || !Clock || !Step || Step->IntervalSeconds <= 0.0) {
        return;
    }
    const int32 Budget = FMath::Max(1, Step->BudgetFor(World->GetNetMode()));
    const int32 Frames = FMath::Max(1, FMath::CeilToInt(FMath::Max(0.0, AdvanceSeconds) / (Step->IntervalSeconds * Budget)));
    if (AdvanceSeconds > 0.0) {
        Clock->Restore(Clock->GetWorldTime() + AdvanceSeconds, false);
    }
    for (int32 Index = 0; Index <= Frames; ++Index) {
        World->Tick(LEVELTICK_All, 0.0f);
        if (Living && Living->SimThread) {
            Living->SimThread->FinishDispatchedWork();
        }
    }
}

bool FMythicEntityLifeKeyedTest::StepMovementSample(UWorld *World, UMythicLivingWorldSubsystem *Living, double IntervalSeconds) {
    UMythicClockSubsystem *Clock = World ? World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!Clock) {
        return false;
    }
    Clock->Restore(Clock->GetWorldTime() + IntervalSeconds * 1.001, false);
    Living->ServiceHusks(World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager(), Clock->GetWorldTime());
    World->Tick(LEVELTICK_All, 0.0f);
    if (Living && Living->SimThread) {
        Living->SimThread->FinishDispatchedWork();
    }
    return true;
}

bool FMythicEntityLifeKeyedTest::RunTest(const FString &Parameters) {
    auto Scene = MakeShared<FLifeWorld>();
    Scene->Game->InitializeStandalone();
    UWorld *World = Scene->Game->GetWorld();
    if (!TestTrue(TEXT("husk authority world starts"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    Scene->Characters = CountWorldCharacters(World);
    if (!TestTrue(TEXT("the helper borrows a husk"), Living && Mass && Living->IsSystemActive()
        && BuildHuskAgent(*Living, Mass->GetMutableEntityManager(), FVector(650.f, 0.f, 0.f), false, Scene->Helper))) return false;

    // A cold first admission can spend the entire frame's allowance.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Scene, Frame = GFrameCounter] {
        if (Frame == GFrameCounter) return false;
        ExerciseLife(*Scene);
        return true;
    }));
    return true;
}

bool FMythicEntityLifeKeyedTest::ExerciseLife(FLifeWorld &Scene) {
    UMythicCombatSettings *CombatSettings = GetMutableDefault<UMythicCombatSettings>();
    const bool bSavedCoopDown = CombatSettings->bCoopDownStateEnabled;
    const float SavedBleedOut = CombatSettings->DownedBleedOutSeconds;
    const float SavedReviveChannel = CombatSettings->ReviveChannelSeconds;
    const float SavedReviveRange = CombatSettings->ReviveChannelRange;
    const float SavedReviveFraction = CombatSettings->ReviveHealthFraction;
    ON_SCOPE_EXIT {
        CombatSettings->bCoopDownStateEnabled = bSavedCoopDown;
        CombatSettings->DownedBleedOutSeconds = SavedBleedOut;
        CombatSettings->ReviveChannelSeconds = SavedReviveChannel;
        CombatSettings->ReviveChannelRange = SavedReviveRange;
        CombatSettings->ReviveHealthFraction = SavedReviveFraction;
    };

    CombatSettings->bCoopDownStateEnabled = true;
    CombatSettings->DownedBleedOutSeconds = 10.0f;
    CombatSettings->ReviveChannelSeconds = 1.0f;
    CombatSettings->ReviveChannelRange = 300.0f;
    CombatSettings->ReviveHealthFraction = 0.5f;

    const float Interval = CombatSettings ? CombatSettings->MovementSampleIntervalSeconds : 0.0f;
    const float MovingThreshold = CombatSettings ? CombatSettings->MovingSpeedThresholdCmPerSec : 0.0f;
    if (!TestTrue(TEXT("movement sample interval and stagger rules are configured"),
                  Interval > 0.0f && CombatSettings->Poise.ForcePerPoint > 0.0f)) {
        return false;
    }

    {
        UWorld *World = Scene.Game->GetWorld();
        UMythicLivingWorldSubsystem *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>();
        UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
        UMythicPersistentNPCRegistry *People = Living ? Living->GetPersistentNPCRegistry() : nullptr;
        if (!TestTrue(TEXT("living world, Mass, Clock, Actions, and identity registry exist"),
                      Living && Living->IsSystemActive() && Mass && Clock && Actions && People)) {
            return false;
        }

        FMassEntityManager &Manager = Mass->GetMutableEntityManager();
        auto &Helper = Scene.Helper;
        FHuskAgent Victim;
        if (!TestTrue(TEXT("the helper keeps the same lease"), Living->ClaimHit(Helper.Entity, Helper.EntityId) == Helper.Actor)
            || !TestTrue(TEXT("the victim borrows a distinct husk"),
                BuildHuskAgent(*Living, Manager, FVector(500.f, 0.f, 0.f), true, Victim) && Victim.Actor != Helper.Actor)) return false;
        TestTrue(TEXT("husk actors are not ACharacter subclasses"),
                 !Victim.Actor->IsA<ACharacter>() && !Helper.Actor->IsA<ACharacter>());
        TestEqual(TEXT("husk suite spawns zero ACharacter actors"), CountWorldCharacters(World), Scene.Characters);

        const float MaxHealth = Victim.Life->GetMaxHealth();
        Victim.ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetArmorAttribute(), 0.0f);
        Victim.ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetShieldAttribute(), 0.0f);
        Victim.ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.0f);

        // Movement sampling reads Mass velocity and transform fragments without ACharacter or MovementComponent.
        StepMovementSample(World, Living, Interval);
        Manager.GetFragmentDataChecked<FMassVelocityFragment>(Victim.Entity).Value = FVector(MovingThreshold + 150.0f, 0.0f, 0.0f);
        Manager.GetFragmentDataChecked<FTransformFragment>(Victim.Entity).GetMutableTransform().SetLocation(FVector(580.0f, 0.0f, 0.0f));
        StepMovementSample(World, Living, Interval);
        TestTrue(TEXT("husk movement sampling activates GAS.State.Moving from Mass fragments"),
                 Victim.ASC->HasMatchingGameplayTag(GAS_STATE_MOVING));
        TestEqual(TEXT("husk movement odometer records Mass transform displacement"),
                  Victim.Life->GetDistanceSinceStill(), 80.0f, 0.1f);

        auto* Visitor = World->SpawnActor<AMythicPlayerState>();
        const auto VisitorId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
        if (!Visitor || !Visitor->AuthoritySetPersistentEntityId(VisitorId)) return false;
        const auto DirectGuard = [&] {
            Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Victim.Entity).Remember(VisitorId, Clock->GetWorldTime(), true);
        };
        const auto ClearOfThreats = [&] {
            const auto& Join = UMythicIdentitySettings::Get().PlayerPlacement.Join;
            const FVector Point = FVector::ForwardVector * Join.Minimum;
            const FMythicNpcArrivalQuery Threats(*Visitor, {}, Point, Join.Maximum);
            double Proximity;
            return Threats.IsConcealed(Point, Proximity);
        };
        DirectGuard();
        TestFalse(TEXT("The active guard blocks a visible arrival"), ClearOfThreats());

        // Stagger on a husk.
        const float Poise = CombatSettings->BasePoise;
        Victim.ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetPoiseAttribute(), Poise);
        const float HeavyBlow = Poise * CombatSettings->Poise.HeavyBand / CombatSettings->Poise.ForcePerPoint;
        if (!TestTrue(TEXT("heavy hit lands on husk"), ApplyBlow(Helper.ASC, Victim.ASC, HeavyBlow))) {
            return false;
        }
        TestTrue(TEXT("heavy hit staggers husk without ACharacter"),
                 Victim.ASC->HasMatchingGameplayTag(GAS_DEBUFF_STAGGER));

        // Lethal down on a husk -> paused Clock preserves downed state -> Clock-channeled revive restores alive state.
        if (!TestTrue(TEXT("lethal blow lands on husk"), ApplyBlow(Helper.ASC, Victim.ASC, MaxHealth * 5.0f))) {
            return false;
        }
        TestTrue(TEXT("husk enters co-op downed state"), Victim.Life->IsDowned());
        TestTrue(TEXT("husk ASC receives GAS.State.Downed"), Victim.ASC->HasMatchingGameplayTag(GAS_STATE_DOWNED));
        const FMythicEntityLifeState *DownedStored = Actions->GetCombatLifeStates().FindState(Victim.EntityId);
        TestTrue(TEXT("entity life store tracks downed phase and killer id"),
                 DownedStored && DownedStored->IsDowned() && DownedStored->DownedBy == Helper.EntityId);
        TestTrue(TEXT("Mass condition fragment mirrors downed phase"),
                 Manager.GetFragmentDataChecked<FMythicConditionFragment>(Victim.Entity).Values.Life.IsDowned());

        TestTrue(TEXT("A downed guard no longer blocks arrival"), ClearOfThreats());
        Clock->SetPaused(true);
        const double PausedTime = Clock->GetWorldTime();
        Clock->Restore(PausedTime + CombatSettings->DownedBleedOutSeconds + 2.0, true);
        DrainLifeClock(World, Living, 0.0);
        TestTrue(TEXT("paused Clock keeps downed husk from bleeding out"), Victim.Life->IsDowned());

        Clock->Restore(PausedTime, false);
        Victim.Life->ServerBeginReviveChannel(Helper.Actor);
        DrainLifeClock(World, Living, CombatSettings->ReviveChannelSeconds + 0.5);
        TestFalse(TEXT("Clock-channeled revive clears husk downed state"), Victim.Life->IsDowned());
        TestFalse(TEXT("revived husk clears GAS.State.Downed"), Victim.ASC->HasMatchingGameplayTag(GAS_STATE_DOWNED));
        TestTrue(TEXT("revived husk restores configured health fraction"),
                 Victim.Life->GetHealth() >= MaxHealth * CombatSettings->ReviveHealthFraction - KINDA_SMALL_NUMBER
                 && Victim.Life->GetHealth() <= MaxHealth);
        const FMythicEntityLifeState *RevivedStored = Actions->GetCombatLifeStates().FindState(Victim.EntityId);
        TestTrue(TEXT("entity life store updates back to Alive"), RevivedStored && RevivedStored->IsAlive());
        TestTrue(TEXT("Mass condition fragment mirrors Alive after revive"),
                 Manager.GetFragmentDataChecked<FMythicConditionFragment>(Victim.Entity).Values.Life.IsAlive());

        DirectGuard();
        TestFalse(TEXT("Revival restores the guard's ability to intercept"), ClearOfThreats());

        // Second down -> Clock bleed-out -> terminal DeathRecord & permanent NPC death.
        int32 DeathsResolved = 0;
        FMythicDeathRecord TerminalRecord;
        Victim.Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Record) {
            ++DeathsResolved;
            TerminalRecord = Record;
        });
        if (!TestTrue(TEXT("second lethal hit downs husk again"), ApplyBlow(Helper.ASC, Victim.ASC, MaxHealth * 5.0f))) {
            return false;
        }
        TestTrue(TEXT("husk re-enters downed state"), Victim.Life->IsDowned());
        DrainLifeClock(World, Living, CombatSettings->DownedBleedOutSeconds + 1.0);

        TestFalse(TEXT("bleed-out exits downed state on husk"), Victim.Life->IsDowned());
        TestTrue(TEXT("bleed-out kills husk"), Victim.Life->IsDead());
        TestTrue(TEXT("husk ASC receives GAS.State.Dead"), Victim.ASC->HasMatchingGameplayTag(GAS_STATE_DEAD));
        TestEqual(TEXT("husk bleed-out publishes one DeathRecord"), DeathsResolved, 1);
        TestEqual(TEXT("DeathRecord identifies victim husk entity id"), TerminalRecord.VictimId, Victim.EntityId);
        TestEqual(TEXT("DeathRecord identifies killer husk entity id"), TerminalRecord.KillerId, Helper.EntityId);
        TestTrue(TEXT("PersistentNPCRegistry marks bled-out husk permanently dead"), People->IsPermaDead(Victim.EntityId));
        const FMythicEntityLifeState *DeadStored = Actions->GetCombatLifeStates().FindState(Victim.EntityId);
        TestTrue(TEXT("entity life store retains Dead phase for husk"), DeadStored && DeadStored->IsDead());
        TestTrue(TEXT("Mass condition fragment mirrors Dead phase"),
                 Manager.GetFragmentDataChecked<FMythicConditionFragment>(Victim.Entity).Values.Life.IsDead());
        TestTrue(TEXT("A dead guard no longer blocks arrival"), ClearOfThreats());
        TestEqual(TEXT("husk suite ends with zero extra ACharacter actors"), CountWorldCharacters(World), Scene.Characters);
    }

    {
        TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
        Game->InitializeStandalone();
        ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

        UWorld *World = Game->GetWorld();
        if (!TestTrue(TEXT("player authority world starts"), World && World->SetGameMode(FURL()))) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());

        UMythicLivingWorldSubsystem *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>();
        UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
        UMassEntitySubsystem *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        UMythicPersistentNPCRegistry *People = Living ? Living->GetPersistentNPCRegistry() : nullptr;
        if (!TestTrue(TEXT("player world subsystems active"), Living && Clock && Actions && Mass && People)) {
            return false;
        }

        AMythicPlayerState *VictimPS = World->SpawnActor<AMythicPlayerState>();
        AMythicPlayerState *ReviverPS = World->SpawnActor<AMythicPlayerState>();
        if (!TestTrue(TEXT("player states spawned"), VictimPS != nullptr && ReviverPS != nullptr)) {
            return false;
        }
        InitializeAbilityTestPlayer(VictimPS, false);
        InitializeAbilityTestPlayer(ReviverPS, false);
        AMythicCharacter_Player *VictimPawn = InitializeAbilityTestAvatar(VictimPS);
        AMythicCharacter_Player *ReviverPawn = InitializeAbilityTestAvatar(ReviverPS);
        if (!TestTrue(TEXT("player avatars possessed"), VictimPawn != nullptr && ReviverPawn != nullptr)) {
            return false;
        }
        UMythicLifeComponent *VictimLife = UMythicLifeComponent::FindHealthComponent(VictimPawn);
        UMythicAbilitySystemComponent *VictimASC = VictimPS->GetMythicAbilitySystemComponent();
        UMythicAbilitySystemComponent *ReviverASC = ReviverPS->GetMythicAbilitySystemComponent();
        if (!TestTrue(TEXT("player life component and ASCs ready"), VictimLife && VictimASC && ReviverASC)) {
            return false;
        }
        VictimPawn->SetActorLocation(FVector(500.0f, 0.0f, 0.0f));
        ReviverPawn->SetActorLocation(FVector(620.0f, 0.0f, 0.0f));

        FHuskAgent Attacker;
        if (!TestTrue(TEXT("attacker husk ready"),
                      BuildHuskAgent(*Living, Mass->GetMutableEntityManager(), FVector(400.0f, 0.0f, 0.0f), false, Attacker))) {
            return false;
        }

        const float MaxHealth = 200.0f;
        VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), MaxHealth);
        VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(), MaxHealth);
        VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetShieldAttribute(), 0.0f);
        VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.0f);
        VictimASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetPoiseAttribute(), CombatSettings->BasePoise);

        // Movement sampling on player via Clock.
        StepMovementSample(World, Living, Interval);
        VictimPawn->GetCharacterMovement()->Velocity = FVector(MovingThreshold + 150.0f, 0.0f, 0.0f);
        VictimPawn->SetActorLocation(FVector(590.0f, 0.0f, 0.0f));
        StepMovementSample(World, Living, Interval);
        TestTrue(TEXT("player movement sampling activates GAS.State.Moving on Clock"),
                 VictimASC->HasMatchingGameplayTag(GAS_STATE_MOVING));
        TestTrue(TEXT("player odometer accrues distance"), VictimLife->GetDistanceSinceStill() > 0.0f);

        // Heavy-hit Stagger on player.
        const float HeavyBlow = CombatSettings->BasePoise * CombatSettings->Poise.HeavyBand / CombatSettings->Poise.ForcePerPoint;
        if (!TestTrue(TEXT("heavy hit lands on player"), ApplyBlow(Attacker.ASC, VictimASC, HeavyBlow))) {
            return false;
        }
        TestTrue(TEXT("heavy hit staggers player"), VictimASC->HasMatchingGameplayTag(GAS_DEBUFF_STAGGER));

        // Down -> Clock-channeled revive -> bleed-out -> Death on player.
        if (!TestTrue(TEXT("lethal hit downs player"), ApplyBlow(Attacker.ASC, VictimASC, MaxHealth * 5.0f))) {
            return false;
        }
        TestTrue(TEXT("player enters co-op downed state"), VictimLife->IsDowned());
        VictimLife->ServerBeginReviveChannel(ReviverPawn);
        DrainLifeClock(World, Living, CombatSettings->ReviveChannelSeconds + 0.5);
        TestFalse(TEXT("player revived cleanly from downed state"), VictimLife->IsDowned());
        TestTrue(TEXT("revived player has authored revive health"),
                 VictimLife->GetHealth() >= MaxHealth * CombatSettings->ReviveHealthFraction - KINDA_SMALL_NUMBER
                 && VictimLife->GetHealth() <= MaxHealth);

        int32 PlayerDeaths = 0;
        FMythicDeathRecord PlayerDeathRecord;
        VictimLife->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Record) {
            ++PlayerDeaths;
            PlayerDeathRecord = Record;
        });
        if (!TestTrue(TEXT("second lethal hit downs player"), ApplyBlow(Attacker.ASC, VictimASC, MaxHealth * 5.0f))) {
            return false;
        }
        TestTrue(TEXT("player re-enters downed state"), VictimLife->IsDowned());
        DrainLifeClock(World, Living, CombatSettings->DownedBleedOutSeconds + 1.0);
        TestTrue(TEXT("player dies after Clock bleed-out"), VictimLife->IsDead());
        TestTrue(TEXT("player ASC has GAS.State.Dead"), VictimASC->HasMatchingGameplayTag(GAS_STATE_DEAD));
        TestEqual(TEXT("player bleed-out emits one DeathRecord"), PlayerDeaths, 1);
        TestEqual(TEXT("player DeathRecord identifies victim entity id"),
                  PlayerDeathRecord.VictimId, VictimPS->GetPersistentEntityId());
        const FMythicEntityLifeState *PlayerStored = Actions->GetCombatLifeStates().FindState(VictimPS->GetPersistentEntityId());
        TestTrue(TEXT("entity life store retains Dead phase for player"), PlayerStored && PlayerStored->IsDead());
    }

    return true;
}

#endif
