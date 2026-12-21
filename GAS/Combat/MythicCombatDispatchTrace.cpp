#include "GAS/Combat/MythicCombatDispatchTrace.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/CountersTrace.h"

TRACE_DECLARE_INT_COUNTER(MythicCombatDispatchCycles, TEXT("Mythic/Combat/DispatchCycles"));

TUniquePtr<FMythicCombatDispatchTrace> FMythicCombatDispatchTrace::Begin() {
    static const bool bTraceAllocations = FParse::Param(FCommandLine::Get(), TEXT("MythicCombatQAAllocations"));
    if (!bTraceAllocations) return nullptr;
    // MemoryTrace samples time. The allocation and free give the exact first and last event indices.
    UE_MEMSCOPE(FName(TEXT("MythicCombatDispatch")));
    return MakeUnique<FMythicCombatDispatchTrace>();
}

FMythicCombatDispatchTrace::~FMythicCombatDispatchTrace() {
    TRACE_COUNTER_SET(MythicCombatDispatchCycles, static_cast<int64>(FPlatformTime::Cycles64() - Start));
}
#endif
