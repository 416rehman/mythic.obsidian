#if WITH_DEV_AUTOMATION_TESTS

#include "Mass/MythicMassSignals.h"
#include "Engine/World.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "MassSignalSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
bool ProfileDeathFilters(FAutomationTestBase& Test, UWorld& World, UMythicLivingWorldSubsystem& Living,
    FMassEntityManager& Manager, const FMythicPedSpawnRequest& Request, int32 Population, int32 Passes) {
    if (!Test.TestTrue(TEXT("A paired sample needs both a population and a pass count"), Population >= 2 && Passes > 0)) return false;

    TArray<FMythicCreaturePedData> Hunters;
    Hunters.Reserve(Population);
    for (int32 Index = 0; Index < Population; ++Index) {
        if (!MythicPedFactory::PrepareSpawn(Living, Request, Hunters.AddDefaulted_GetRef())) return false;
    }
    // Keep this batch distinct from the world's other wildlife while measuring the same fragments.
    MythicPedFactory::CreateCreatureEntities(Manager, Hunters, EMythicPedProjection::Debug);
    FMassEntityQuery All(Manager.AsShared()), Alive(Manager.AsShared());
    for (auto* Query : {&All, &Alive}) {
        Query->AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
        Query->AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
        Query->AddTagRequirement<FMythicDebugPedTag>(EMassFragmentPresence::All);
    }
    Alive.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    FMassExecutionContext Context(Manager);
    TArray<FMassEntityHandle> Entities;
    Entities.Reserve(Population);
    All.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) Entities.Add(Chunk.GetEntity(Index));
    });
    if (!Test.TestEqual(TEXT("The profile cohort is isolated"), Entities.Num(), Population)) return false;
    ON_SCOPE_EXIT { Manager.BatchDestroyEntities(Entities); };

    auto* Registry = Living.GetPersistentNPCRegistry();
    const auto Scan = [&](FMassEntityQuery& Query, auto Include) {
        TPair<int32, uint64> Result(0, 0);
        Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
            for (const auto& Identity : Chunk.GetFragmentView<FMythicIdentityFragment>()) {
                if (Include(Identity)) {
                    ++Result.Key;
                    Result.Value += Identity.GetNameSeed();
                }
            }
        });
        return Result;
    };
    const auto Poll = [&] { return Scan(All, [&](const auto& Identity) { return !Registry->IsPermaDead(Identity.GetEntityId()); }); };
    const auto Filter = [&] { return Scan(Alive, [](const auto&) { return true; }); };
    const auto Measure = [&](int32 Deaths) {
        const auto Expected = Poll();
        if (!Test.TestTrue(TEXT("Warm scans agree on the surviving population"), Expected.Key == Population - Deaths && Filter() == Expected)) return false;
        TArray<uint64> PollCycles, FilterCycles;
        PollCycles.Reserve(Passes);
        FilterCycles.Reserve(Passes);
        const auto Time = [&](TArray<uint64>& Samples, auto Run) {
            const uint64 Start = FPlatformTime::Cycles64();
            const auto Result = Run();
            Samples.Add(FPlatformTime::Cycles64() - Start);
            return Result == Expected;
        };
        for (int32 Pass = 0; Pass < Passes; ++Pass) {
            const bool bMatch = (Pass & 1) ? Time(PollCycles, Poll) && Time(FilterCycles, Filter)
                                           : Time(FilterCycles, Filter) && Time(PollCycles, Poll);
            if (!bMatch) return false;
        }
        PollCycles.Sort();
        FilterCycles.Sort();
        const auto Micros = [](uint64 Cycles) { return FPlatformTime::ToMilliseconds64(Cycles) * 1000.; };
        const int32 Median = (Passes - 1) / 2;
        const int32 P95 = FMath::CeilToInt(0.95 * Passes) - 1;
        Test.AddInfo(FString::Printf(TEXT("Mass death filter population=%d dead=%d paired_passes=%d registry_us_p50=%.3f registry_us_p95=%.3f archetype_us_p50=%.3f archetype_us_p95=%.3f"),
            Population, Deaths, Passes, Micros(PollCycles[Median]), Micros(PollCycles[P95]), Micros(FilterCycles[Median]), Micros(FilterCycles[P95])));
        return true;
    };
    if (!Measure(0)) return false;
    const double Now = UMythicClockSubsystem::Now(World);
    uint64 TagCycles = 0;
    const int32 Deaths = Population / 2;
    for (int32 Index = 0; Index < Deaths; ++Index) {
        const auto Entity = Entities[Index * 2];
        const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
        if (!Registry->RegisterDeath(Id, {}, {}, Request.Cell, Now)) return false;
        const uint64 Start = FPlatformTime::Cycles64();
        if (!MythicMass::MarkDead(World, Entity, Id)) return false;
        TagCycles += FPlatformTime::Cycles64() - Start;
    }
    Test.AddInfo(FString::Printf(TEXT("Mass death tag and signal count=%d total_ms=%.3f"), Deaths, FPlatformTime::ToMilliseconds64(TagCycles)));
    return Measure(Deaths);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassDeathTest, "Mythic.LivingWorld.Population.Died",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassDeathTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto* Signals = World->GetSubsystem<UMassSignalSubsystem>();
    if (!TestTrue(TEXT("The authority has a live population and signal bus"), Living && Living->IsSystemActive() && Mass && Signals)) return false;
    auto* Registry = Living->GetPersistentNPCRegistry();
    auto& Manager = Mass->GetMutableEntityManager();
    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Ecology;
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    for (const auto& [Id, Kind] : Living->GetCreatureSpeciesRows()) {
        if (Kind->Habitat != EMythicCreatureHabitat::Domestic && Living->GetKindRelations().Hunts(Living->GetKindRelations().FromSource(Id))) {
            Request.Species = Kind->SpeciesTag;
            break;
        }
    }
    int32 Population = 0;
    int32 Passes = 0;
    const bool bPopulation = FParse::Value(FCommandLine::Get(), TEXT("MythicMassDeathPopulation="), Population);
    const bool bPasses = FParse::Value(FCommandLine::Get(), TEXT("MythicMassDeathPasses="), Passes);
    if ((bPopulation || bPasses) && !ProfileDeathFilters(*this, *World, *Living, Manager, Request, Population, Passes)) return false;

    FMythicCreaturePedData Victim, Survivor;
    if (!TestTrue(TEXT("Two hunters from the shipped catalog share a cell"),
            MythicPedFactory::PrepareSpawn(*Living, Request, Victim) && MythicPedFactory::PrepareSpawn(*Living, Request, Survivor))) return false;
    const FMythicCreaturePedData Hunters[] = {Victim, Survivor};
    MythicPedFactory::CreateCreatureEntities(Manager, MakeArrayView(Hunters));

    FMassEntityHandle Dead, Live;
    FMassEntityQuery Query(Manager.AsShared());
    Query.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    {
        FMassExecutionContext Context(Manager);
        Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
            const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
            for (int32 Index = 0; Index < Identities.Num(); ++Index) {
                if (Identities[Index].GetEntityId() == Victim.Identity.GetEntityId()) Dead = Chunk.GetEntity(Index);
                if (Identities[Index].GetEntityId() == Survivor.Identity.GetEntityId()) Live = Chunk.GetEntity(Index);
            }
        });
    }
    if (!TestTrue(TEXT("Both authoritative handles resolved"), Dead.IsSet() && Live.IsSet() && Dead != Live)) return false;
    Manager.AddTagToEntity(Dead, FMythicActorSpawnRequestTag::StaticStruct());
    const auto VictimId = Victim.Identity.GetEntityId();
    if (!TestTrue(TEXT("Identity retains the death"), Registry->RegisterDeath(VictimId, {}, {}, Request.Cell, UMythicClockSubsystem::Now(*World)))) return false;
    int32 Notifications = 0;
    const auto Subscription = Signals->GetSignalDelegateByName(MythicMass::Died()).AddLambda(
        [&](FName, TConstArrayView<FMassEntityHandle> Entities) {
            for (const auto Entity : Entities) {
                ++Notifications;
                TestTrue(TEXT("The signal targets only the committed identity and follows its tag"),
                    Entity == Dead && Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)
                    && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId() == VictimId);
            }
        });
    ON_SCOPE_EXIT { Signals->GetSignalDelegateByName(MythicMass::Died()).Remove(Subscription); };

    TestFalse(TEXT("A stale body cannot mark a different individual"), MythicMass::MarkDead(*World, Live, VictimId));
    {
        const auto Processing = Manager.NewProcessingScope();
        TestTrue(TEXT("Death can arrive during a Mass pass"), MythicMass::MarkDead(*World, Dead, VictimId));
        MythicMass::MarkDead(*World, Dead, VictimId);
        MythicMass::MarkDead(*World, Live, VictimId);
        TestEqual(TEXT("Observers never see a partially moved entity"), Notifications, 0);
    }
    Manager.FlushCommands();
    TestEqual(TEXT("A deferred duplicate produces one signal"), Notifications, 1);
    TestFalse(TEXT("Replaying a completed transition is inert"), MythicMass::MarkDead(*World, Dead, VictimId));
    TestFalse(TEXT("The other hunter remains alive"), Manager.DoesEntityHaveElement<FMythicDeadTag>(Live));

    const auto &Ecology = UMythicPopulationSettings::Get().Ecology;
    const auto Run = [&](UMassProcessor& Processor) {
        Processor.CallInitialize(World, Manager.AsShared());
        UE::Mass::FProcessingContext Context(Manager.AsShared(), Ecology.CreatureEcologyIntervalSeconds);
        UE::Mass::Executor::Run(Processor, Context);
    };
    Run(*NewObject<UMythicCreatureEcologyProcessor>(World));
    TestEqual(TEXT("The dead archetype no longer feeds ecology"),
        Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Dead).CurrentAggression, Victim.Creature.CurrentAggression);
    const auto& Hunter = Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Live);
    TestEqual(TEXT("The live archetype still feeds ecology"), Hunter.CurrentAggression,
        UMythicCreatureEcologyProcessor::ComputeTerritorialAggression(Hunter.BaseAggression,
            UMythicCreatureEcologyProcessor::IsNearDen(Hunter, Survivor.Identity.Cell), Ecology.TerritorialAggressionBoost));
    float Hunger, Thirst;
    TestFalse(TEXT("A dead identity cannot supply a need"), Living->ReadNpcNeeds(Dead, VictimId, Hunger, Thirst));
    TestFalse(TEXT("A stale identity cannot read a live handle"), Living->ReadNpcNeeds(Live, VictimId, Hunger, Thirst));
    TestTrue(TEXT("The survivor can still make a hunting decision"),
        Living->ReadNpcNeeds(Live, Survivor.Identity.GetEntityId(), Hunger, Thirst) && Hunger > 0.f);
    Run(*NewObject<UMythicActorSpawnProcessor>(World));
    Manager.FlushCommands();
    TestTrue(TEXT("A pending admission cannot bring back the victim"), !Manager.IsEntityValid(Dead) && Registry->IsPermaDead(VictimId));
    TestFalse(TEXT("A retired handle cannot signal a second death"), MythicMass::MarkDead(*World, Dead, VictimId));
    TestEqual(TEXT("Only the committed transition reached subscribers"), Notifications, 1);
    TestTrue(TEXT("The other hunter stays in Mass"), Manager.IsEntityValid(Live));
    return true;
}
#endif
