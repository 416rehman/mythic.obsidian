#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMemory.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectArray.h"

namespace MythicAbilityStudy {
struct FResidentMemory {
    int64 Allocated;
    int64 Process;
    int32 Objects;

    static FResidentMemory Read() {
        int64 Tracked = 0;
        LLM_IF_ENABLED(Tracked = FLowLevelMemTracker::Get().GetTotalTrackedMemory(ELLMTracker::Default));
        return {Tracked, int64(FPlatformMemory::GetStats().UsedPhysical),
            GUObjectArray.GetObjectArrayNumMinusAvailable()};
    }

    FString Delta(const FResidentMemory &Before) const {
        return FString::Printf(TEXT("objects_delta=%d llm_delta=%lld process_delta=%lld"),
            Objects - Before.Objects, Allocated && Before.Allocated ? Allocated - Before.Allocated : -1,
            Process - Before.Process);
    }

    void Report(FAutomationTestBase &Test, const TCHAR *Phase, const FResidentMemory &Before) const {
        Test.AddInfo(FString::Printf(TEXT("ResidentStudy phase=%s %s"), Phase, *Delta(Before)));
    }
};
}
#endif
