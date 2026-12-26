#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Processors/MythicNpcMovementProcessors.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "MassEntityManager.h"
#include "MassEntitySettings.h"
#include "MassNavigationProcessors.h"
#include "MassProcessor.h"
#include "MassProcessorDependencySolver.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "UObject/UObjectIterator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassProcessorOrderTest, "Mythic.LivingWorld.MassProcessorOrderResolves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Mass solves each phase alone, drops processors that do not run in the world's net mode, and turns an unknown
// ExecuteBefore or ExecuteAfter name into an empty node. An order against a processor in another phase, one missing
// from a net mode the dependent runs in, or a group whose processors are all switched off silently does nothing.
bool FMythicMassProcessorOrderTest::RunTest(const FString&) {
    TMap<EMassProcessingPhase, TMap<FName, EProcessorExecutionFlags>> NodesByPhase;
    TArray<const UMassProcessor*> MythicProcessors;
    for (TObjectIterator<UClass> It; It; ++It) {
        if (!It->IsChildOf<UMassProcessor>() || It->HasAnyClassFlags(CLASS_Abstract)) continue;
        const UMassProcessor* Processor = It->GetDefaultObject<UMassProcessor>();
        if (!Processor->ShouldAutoAddToGlobalList()) continue;
        const EProcessorExecutionFlags NetModes = Processor->GetExecutionFlags() & EProcessorExecutionFlags::AllNetModes;
        TMap<FName, EProcessorExecutionFlags>& Nodes = NodesByPhase.FindOrAdd(Processor->GetProcessingPhase());
        Nodes.FindOrAdd(It->GetFName()) |= NetModes;
        FString Group = Processor->GetExecutionOrder().ExecuteInGroup.ToString();
        while (!Group.IsEmpty()) {
            Nodes.FindOrAdd(FName(*Group)) |= NetModes;
            int32 Dot;
            Group = Group.FindLastChar(TEXT('.'), Dot) ? Group.Left(Dot) : FString();
        }
        if (It->GetOutermost()->GetFName() == TEXT("/Script/Mythic")) MythicProcessors.Add(Processor);
    }
    TestTrue(TEXT("Mythic registers Mass processors"), MythicProcessors.Num() > 10);
    for (const UMassProcessor* Processor : MythicProcessors) {
        const TMap<FName, EProcessorExecutionFlags>& Nodes = NodesByPhase.FindChecked(Processor->GetProcessingPhase());
        const EProcessorExecutionFlags NetModes = Processor->GetExecutionFlags() & EProcessorExecutionFlags::AllNetModes;
        const FMassProcessorExecutionOrder& Order = Processor->GetExecutionOrder();
        for (const TArray<FName>* Names : {&Order.ExecuteAfter, &Order.ExecuteBefore}) {
            for (const FName Name : *Names) {
                const EProcessorExecutionFlags* Found = Nodes.Find(Name);
                TestTrue(FString::Printf(TEXT("%s orders against %s in its own phase and net modes"),
                    *Processor->GetClass()->GetName(), *Name.ToString()), Found && EnumHasAllFlags(*Found, NetModes));
            }
        }
    }
    return true;
}

namespace {
bool SharesData(const FMassExecutionRequirements& One, const FMassExecutionRequirements& Other) {
    const auto Changes = [](const FMassExecutionRequirements& Writer, const FMassExecutionRequirements& User) {
        for (const auto* Written : {&Writer.Fragments.Write, &Writer.IndirectFragments.Write}) {
            for (const auto* Used : {&User.Fragments, &User.IndirectFragments}) {
                if (Written->HasAny(Used->Read) || Written->HasAny(Used->Write)) return true;
            }
        }
        return Writer.RequiredSubsystems.Write.HasAny(User.RequiredSubsystems.Read)
            || Writer.RequiredSubsystems.Write.HasAny(User.RequiredSubsystems.Write);
    };
    return Changes(One, Other) || Changes(Other, One);
}

/** Finds each pair of steps where Unreal may run the second on another thread while the first uses the same data. */
TArray<FString> FindOverlaps(TConstArrayView<UMassProcessor*> Steps) {
    TMultiMap<FName, int32> Named;
    TArray<FMassExecutionRequirements> Uses;
    for (int32 Index = 0; Index < Steps.Num(); ++Index) {
        Named.Add(Steps[Index]->GetClass()->GetFName(), Index);
        const FName Group = Steps[Index]->GetExecutionOrder().ExecuteInGroup;
        if (!Group.IsNone()) Named.Add(Group, Index);
        Steps[Index]->ExportRequirements(Uses.AddDefaulted_GetRef());
    }
    TArray<TBitArray<>> RunsBefore;
    RunsBefore.Init(TBitArray<>(false, Steps.Num()), Steps.Num());
    for (int32 Index = 0; Index < Steps.Num(); ++Index) {
        const auto& Order = Steps[Index]->GetExecutionOrder();
        for (const FName Name : Order.ExecuteBefore) {
            for (auto It = Named.CreateConstKeyIterator(Name); It; ++It) RunsBefore[Index][It.Value()] = true;
        }
        for (const FName Name : Order.ExecuteAfter) {
            for (auto It = Named.CreateConstKeyIterator(Name); It; ++It) RunsBefore[It.Value()][Index] = true;
        }
    }
    for (int32 Middle = 0; Middle < Steps.Num(); ++Middle) {
        for (int32 First = 0; First < Steps.Num(); ++First) {
            if (RunsBefore[First][Middle]) RunsBefore[First].CombineWithBitwiseOR(RunsBefore[Middle], EBitwiseOperatorFlags::MaintainSize);
        }
    }

    TArray<FString> Overlaps;
    for (int32 Ours = 0; Ours < Steps.Num(); ++Ours) {
        if (Steps[Ours]->GetClass()->GetOutermost()->GetFName() != TEXT("/Script/Mythic") || !Steps[Ours]->DoesRequireGameThreadExecution()) continue;
        for (int32 Other = 0; Other < Steps.Num(); ++Other) {
            if (Steps[Other]->DoesRequireGameThreadExecution() || RunsBefore[Ours][Other] || RunsBefore[Other][Ours]) continue;
            if (SharesData(Uses[Ours], Uses[Other])) {
                Overlaps.Add(FString::Printf(TEXT("%s and %s"), *Steps[Ours]->GetClass()->GetName(), *Steps[Other]->GetClass()->GetName()));
            }
        }
    }
    return Overlaps;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassOverlapTest, "Mythic.LivingWorld.MassStepsNeverOverlap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// A dedicated server runs the steps one after another. A player's own game runs them side by side, and Mass does not
// know which data a step uses while it shares out its own work, so only an order between two steps keeps them apart.
bool FMythicMassOverlapTest::RunTest(const FString&) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this)) return false;
    Fixture.Place(MythicTestIdentity::GuardRole());
    const auto Manager = Fixture.Manager->AsShared();

    for (const auto Flags : {EProcessorExecutionFlags::Standalone, EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Client}) {
        TSet<const UClass*> Running;
        for (const auto& Phase : GetMutableDefault<UMassEntitySettings>()->GetProcessingPhasesConfig()) {
            FMassRuntimePipeline Pipeline(Flags);
            Pipeline.AppendUniqueRuntimeProcessorCopies(Phase.ProcessorCDOs, *Fixture.World, Manager);
            TArray<FMassProcessorOrderInfo> Order;
            FMassProcessorDependencySolver::FResult Result;
            FMassProcessorDependencySolver(Pipeline.GetMutableProcessors()).ResolveDependencies(Order, Manager, &Result);

            TArray<UMassProcessor*> Steps;
            for (const auto& Step : Order) {
                Steps.Add(Step.Processor);
                Running.Add(Step.Processor->GetClass());
            }
            for (const FString& Pair : FindOverlaps(Steps)) {
                AddError(FString::Printf(TEXT("%s use the same data with no order between them"), *Pair));
            }
        }
        for (const UClass* Step : {UMythicNpcFightProcessor::StaticClass(), UMythicNpcPathProcessor::StaticClass(),
            UMythicNpcSteeringProcessor::StaticClass(), UMythicNpcGroundProcessor::StaticClass(), UMassNavigationObstacleGridProcessor::StaticClass()}) {
            TestTrue(FString::Printf(TEXT("%s runs with an NPC in the world"), *Step->GetName()), Running.Contains(Step));
        }
    }
    return true;
}
#endif
