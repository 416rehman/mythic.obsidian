#pragma once

#if WITH_DEV_AUTOMATION_TESTS
class UWorld;
class FAutomationTestBase;

struct FMythicReserveInjectionProbe {
    static bool Run(UWorld &World, FAutomationTestBase *Test = nullptr);
};
#endif
