#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/NPCs/MythicNpcHusk.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GameFramework/WorldSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcAgent.h"
#include "MassAbilities/Participant.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "TimerManager.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicHabitat.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Misc/AutomationTest.h"

namespace MythicEffectStudy {
inline void UseStudyClock(UWorld& World, float MaxStep) {
    World.SetShouldTick(false);
    World.GetWorldSettings()->MaxUndilatedFrameTime = MaxStep;
    World.GetTimerManager().Tick(0.f);
}

inline void StepClock(UWorld& World, float Seconds) {
    World.Tick(LEVELTICK_TimeOnly, Seconds);
    World.GetTimerManager().Tick(Seconds);
}

struct FSubject {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
    float Base = 0.f;

    bool PublishDeath(UMythicLivingWorldSubsystem &Living, const FMassEntityManager &Manager,
            const FGuid &Incident, const FMythicEntityId &Killer = {}) const {
        if (!Manager.IsEntityActive(Entity)) return false;
        const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        if (Identity.GetEntityId() != Id) return false;
        FMythicDeathRecord Death(Id, Identity.GetFaction(), Identity.GetRoleTag(), Identity.Cell, false);
        Death.IncidentId = Incident;
        Death.KillerId = Killer;
        return Death.Publish(Living) && MythicMass::MarkDead(*Living.GetWorld(), Entity, Id);
    }
};

struct FReceipt {
    float Current = 0.f;
    int32 Stacks = 0;
};

struct FMassSubjects {
    TArray<FSubject> Subjects;
    FMassEntityManager* Manager = nullptr;

    bool Matches(int32 Index) const {
        const auto& Subject = Subjects[Index];
        return Manager->IsEntityActive(Subject.Entity)
            && Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Subject.Entity).GetEntityId() == Subject.Id;
    }
};

struct FCohort : FMassSubjects {
    struct FPlacement {
        FMythicHabitatAdmission Home;
        FMythicEntityId Id;
    };

    FAbilityCombatFixture Fixture;
    TArray<UMythicAbilitySystemComponent*> Components;
    TArray<FActiveGameplayEffectHandle> Handles;
    TArray<FReceipt> Ledger;

    UMythicLivingWorldSubsystem* Living = nullptr;
    float Radius = 0.f;

    bool Activate(TConstArrayView<FMythicNpcSpawn> Population, TArray<MythicNpcSpawner::FAgentSite>& Sites) {
        const auto Agents = MythicNpcSpawner::CreateNpcs(*Manager, Population, EMythicNpcParts::Debug);
        if (Agents.Num() != Sites.Num()) return false;
        for (int32 Index = 0; Index < Agents.Num(); ++Index) Sites[Index].Entity = Agents[Index];
        MythicNpcSpawner::ActivateAgents(*Manager, *Living, Sites);
        return true;
    }

    bool HoldOthers(int32 First) const;
    bool ReleaseOthers(int32 First) const;

    bool Start() {
        auto* World = Fixture.World;
        if (!World || !World->SetGameMode(FURL())) return false;
        World->InitializeActorsForPlay(FURL());
        Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
        if (!Mass || !Living || !Living->IsSystemActive() || !Living->GetTerritoryGrid()) return false;
        Manager = &Mass->GetMutableEntityManager();
        return true;
    }

    bool Create(int32 Count, int32 Held, bool bSameKind = false, float Clearance = 0.f, TArray<FPlacement>* SaveSites = nullptr) {
        if (!Start()) return false;
        const auto* Clock = SaveSites ? Fixture.World->GetSubsystem<UMythicClockSubsystem>() : nullptr;
        if (SaveSites && !Clock) return false;
        TArray<const FMythicNpcProfile*> Kinds;
        for (const auto& Definition : Living->GetKindDefinitions()) {
            const auto Habitat = Definition->Profile.Habitat;
            // A temporary visitor has no home to restore. Each saved placement needs its own anchor.
            if (SaveSites ? Habitat == EMythicNpcHabitat::Domestic : Habitat != EMythicNpcHabitat::Scheduled) {
                Kinds.Add(&Definition->Profile);
            }
        }
        if (Kinds.IsEmpty()) return false;

        const int32 Width = FMath::CeilToInt(FMath::Sqrt(static_cast<double>(Count)));
        const double Offset = (Width - 1) * .5;
        const float Spacing = UMythicDecisionSettings::Get().SupportSpacing;
        Radius = Spacing * Width;
        TArray<FMythicNpcSpawn> Population;
        TArray<MythicNpcSpawner::FAgentSite> Sites;
        const int32 Total = Count + Held;
        Population.Reserve(Total);
        Sites.Reserve(Total);
        if (SaveSites) SaveSites->Reset(Total);
        for (int32 Index = 0; Index < Total; ++Index) {
            const auto& Kind = *Kinds[bSameKind ? 0 : Index % Kinds.Num()];
            FMythicNpcSpawnRequest Request;
            Request.Purpose = EMythicNpcPurpose::Ecology;
            Request.Seed = Index + 1;
            Request.Kind = Kind.KindTag;
            Request.Location = FVector(Index % Width - Offset, Index / Width - Offset, 0.) * Spacing;
            if (Index >= Count) {
                const int32 Other = Index - Count;
                Request.Location = FVector(Other % Width, Other / Width, 0.) * Spacing + FVector::ForwardVector * (Radius * 2. + Clearance);
            }
            Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
            if (Kind.Habitat == EMythicNpcHabitat::Domestic) Request.LivestockRadius = UMythicPopulationSettings::Get().PenRadius;
            auto& Spawn = Population.AddDefaulted_GetRef();
            if (SaveSites) {
                auto& Entry = SaveSites->AddDefaulted_GetRef();
                Entry.Home.Slot = {Request.Location, Request.Cell, Request.Kind, 0, true};
                Entry.Home.Seed = Request.Seed.GetValue();
                Entry.Home.RoamRadius = Request.LivestockRadius;
                if (!MythicNpcSpawner::PrepareSpawn(*Living, Entry.Home, Clock->GetWorldTime(), Spawn)) return false;
                Entry.Id = Spawn.Identity.GetEntityId();
            } else if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, Spawn)) return false;
            Sites.Add({{}, Request.Location});
        }
        if (!Activate(Population, Sites)) return false;
        Subjects.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            Subjects.Add({Sites[Index].Entity, Population[Index].Identity.GetEntityId(), float(Index + 1)});
        }
        for (int32 Index = Count; Index < Total; ++Index) {
            if (!Living->ClaimHit(Sites[Index].Entity, Population[Index].Identity.GetEntityId())) return false;
        }
        Ledger.SetNum(Count);
        return true;
    }

    bool CheckRecipients(FAutomationTestBase& Test) const {
        FMythicCombatQueryFilter Filter;
        Filter.bIncludeActors = false;
        TArray<FMythicCombatQueryHit> Recipients;
        FMythicCombatQueryResolver::QuerySphere(*Fixture.World, FVector::ZeroVector, Radius, Filter, Recipients);
        TSet<FMythicEntityId> Remaining;
        for (const auto& Hit : Recipients) Remaining.Add(Hit.EntityId);
        if (!Test.TestEqual(TEXT("Every identity found once"), Recipients.Num(), Subjects.Num())) return false;
        for (const auto& Subject : Subjects) {
            if (Remaining.Remove(Subject.Id) != 1) {
                Test.AddError(TEXT("Missing or duplicate Mass recipient"));
                return false;
            }
        }
        return true;
    }

    bool Pin(FAutomationTestBase& Test, int32 Slots) {
        const int32 Held = Living->NumActiveHusks();
        const int32 Available = Slots - Held;
        const double Start = FPlatformTime::Seconds();
        int32 Served = 0;
        for (const auto& Subject : Subjects) {
            const auto* Lease = Living->ClaimHit(Subject.Entity, Subject.Id);
            if (Lease && Lease->GetEntityId() == Subject.Id) ++Served;
        }
        Test.AddInfo(FString::Printf(TEXT("EffectStudy control=simultaneous_contacts held=%d available=%d requested=%d served=%d blocked=%d elapsed_ms=%.4f"),
            Held, Available, Subjects.Num(), Served, Subjects.Num() - Served, (FPlatformTime::Seconds() - Start) * 1000.));
        return Test.TestEqual(TEXT("Same frame claims use available slots"), Served, FMath::Min(Subjects.Num(), Available))
            && Test.TestEqual(TEXT("Pinned identities still hold their slots"), Living->NumActiveHusks(), Held + Served)
            && CheckRecipients(Test);
    }

    void Provision(const FGameplayAttribute& Attribute) {
        Components.Reserve(Subjects.Num());
        Handles.SetNum(Subjects.Num());
        for (const FSubject& Subject : Subjects) {
            auto* ASC = Fixture.Combatant();
            ASC->SetNumericAttributeBase(Attribute, Subject.Base);
            Components.Add(ASC);
        }
    }
};

inline UE::MassAbilities::FParticipant Participant(FMassEntityHandle Entity) {
    return {uint32(Entity.Index) + 2, uint32(Entity.SerialNumber)};
}

inline UE::MassAbilities::FParticipant Participant(const FMassSubjects& Group, int32 Index) {
    return Participant(Group.Subjects[Index].Entity);
}
}

#endif
