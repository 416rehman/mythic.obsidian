#pragma once

#include "CoreMinimal.h"
#include "ProfilingDebugging/TagTrace.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
struct FMythicCombatDispatchTrace {
    static TUniquePtr<FMythicCombatDispatchTrace> Begin();
    ~FMythicCombatDispatchTrace();

    uint64 Start = FPlatformTime::Cycles64();
};
#endif
