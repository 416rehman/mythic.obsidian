#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

namespace MythicAbilityStudy {

struct FTimings {
    TArray<double> Milliseconds;

    template <typename F>
    bool Sample(F &&Run) {
        const double Start = FPlatformTime::Seconds();
        const bool bSuccess = Run();
        Milliseconds.Add((FPlatformTime::Seconds() - Start) * 1000.);
        return bSuccess;
    }

    void Report(FAutomationTestBase &Test, const TCHAR *Label, int32 Count) {
        if (Milliseconds.IsEmpty()) return;
        const double First = Milliseconds[0];
        if (Milliseconds.Num() > 1) Milliseconds.RemoveAtSwap(0, EAllowShrinking::No);
        Milliseconds.Sort();
        const auto Percentile = [&](double Fraction) {
            return Milliseconds[FMath::CeilToInt(Fraction * Milliseconds.Num()) - 1];
        };
        Test.AddInfo(FString::Printf(TEXT("AbilityTiming %s count=%d trials=%d first_ms=%.6f p50=%.6f p95=%.6f p99=%.6f worst=%.6f"),
            Label, Count, Milliseconds.Num(), First, Percentile(.50), Percentile(.95), Percentile(.99), Milliseconds.Last()));
    }
};

}
#endif
