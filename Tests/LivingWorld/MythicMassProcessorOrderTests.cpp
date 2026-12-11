#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "MassProcessor.h"
#include "UObject/UObjectIterator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassProcessorOrderTest, "Mythic.LivingWorld.MassProcessorOrderResolves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Mass solves each phase alone, drops processors that do not run in the world's net mode, and turns an unknown
// ExecuteBefore or ExecuteAfter name into an empty node. An order against a processor in another phase, or one missing
// from a net mode the dependent runs in, silently does nothing.
bool FMythicMassProcessorOrderTest::RunTest(const FString&) {
    TMap<EMassProcessingPhase, TMap<FName, EProcessorExecutionFlags>> NodesByPhase;
    TArray<const UMassProcessor*> MythicProcessors;
    for (TObjectIterator<UClass> It; It; ++It) {
        if (!It->IsChildOf<UMassProcessor>() || It->HasAnyClassFlags(CLASS_Abstract)) continue;
        const UMassProcessor* Processor = It->GetDefaultObject<UMassProcessor>();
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
#endif
