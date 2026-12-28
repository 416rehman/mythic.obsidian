#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"

struct FMythicDeathFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    UMythicPersistentNPCRegistry *Registry = nullptr;
    UMythicCausalFabric *Fabric = nullptr;
    UMythicFactionDatabase *Factions = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    const UMythicWorldSimulationSettings *Simulation = GetDefault<UMythicWorldSimulationSettings>();
    FMythicFactionId Faction;

    ~FMythicDeathFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Test.TestTrue(TEXT("the server runs the shipped population simulation"), Living && Living->IsSystemActive() && Clock
            && World->GetSubsystem<UMassEntitySubsystem>() && !Simulation->ArmedRoles.IsEmpty())) {
            return false;
        }
        Registry = Living->GetPersistentNPCRegistry();
        Fabric = Living->GetCausalFabric();
        Factions = Living->GetFactionDatabase();
        Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
            if (!Faction.IsValid() && Data.bHasEconomy && Data.Population > 1) {
                Faction = Id;
            }
        });
        Clock->SetPaused(true);
        return Test.TestTrue(TEXT("a populated economy can take losses"), Registry && Faction.IsValid());
    }

    FMythicEntityId Spawn(FGameplayTag Role, FMythicFactionId Side = {}) const {
        auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        const UScriptStruct *Composition[] = {FMythicIdentityFragment::StaticStruct()};
        const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::SetRole(Identity, Role, Side.IsValid() ? Side : Faction);
        MythicNpcSpawner::CreateGeneratedIdentity(*Registry, EMythicEntityIdentityProvenance::SettlementPopulation, Identity, true);
        MythicNpcSpawner::ResolveOrigin(*Living, Identity);
        return Identity.GetEntityId();
    }

    bool Kill(const FMythicEntityId &Id, FGameplayTag Role, bool bAffectsFaction = true) const {
        return FMythicDeathRecord(Id, Faction, Role, {}, bAffectsFaction).Publish(*Living);
    }

    bool WhileWriterBusy(TFunctionRef<void()> Submit) const {
        auto *Sim = Living->SimThread.Get();
        Sim->FinishDispatchedWork();
        Living->MoveStores(Faction, EMythicResourceType::Arms, Simulation->Trading.MaxReserveInjectionPerAxisPerTick);
        FEventRef Busy, Done;
        const auto Timeout = FTimespan::FromSeconds(10);
        bool bSubmitted = false;
        const auto Handle = Sim->OnWorldSimCommitted.AddLambda([&](bool bSimulated) {
            if (bSimulated && !bSubmitted) {
                Busy->Trigger();
                bSubmitted = Done->Wait(Timeout);
            }
        });
        Sim->Wake();
        const bool bStarted = Busy->Wait(Timeout);
        if (bStarted) Submit();
        Done->Trigger();
        Sim->FinishDispatchedWork();
        Sim->OnWorldSimCommitted.Remove(Handle);
        return bStarted && bSubmitted;
    }

    void Step() const {
        Fabric->PublishFrame(World, LEVELTICK_All, 0.f);
        Living->SimThread->FinishDispatchedWork();
    }

    /** Somebody who would lead the faction. */
    void Nominate(const FMythicEntityId &Id) const { Fabric->NominateLeader(Faction, Id, 100.f); }

    /** Lets one step of the simulation pass, with everything that has been asked of it. */
    void Simulate() const {
        Step();
        Clock->Restore(Clock->GetWorldTime() + GetDefault<UMythicClockSettings>()->SimulationInterval());
        World->Tick(LEVELTICK_All, 0.f);
        Living->SimThread->FinishDispatchedWork();
        Clock->SetPaused(true);
        // Whatever answers a finished step waits in a task for the game thread.
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
    }

    void Conquer(int32 SettlementId, FMythicFactionId Governor) const {
        Fabric->QueueTransfer(SettlementId, Governor);
        Step();
    }

    FMythicWorldSimThread &Worker() const { return *Living->SimThread; }
};

#endif
