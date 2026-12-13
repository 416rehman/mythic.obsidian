#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "HAL/PlatformProcess.h"
#include "Tests/Arch/MythicArchBaseline.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNoNewConstexprTunables, "Mythic.Settings.NoNewConstexprTunables",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext |
                                     EAutomationTestFlags::ProductFilter)

bool FMythicNoNewConstexprTunables::RunTest(const FString &Parameters) {
    // Keep the source scan, its syntax examples and the debt fingerprints identical to scripts/verify.
#if PLATFORM_WINDOWS
    const TCHAR *Python = TEXT("python.exe");
    const TCHAR *Prefix = TEXT("");
#else
    const TCHAR *Python = TEXT("/usr/bin/env");
    const TCHAR *Prefix = TEXT("python3 ");
#endif
    const FString Arguments = FString::Printf(TEXT("%s-B \"%s\" --rule UE-DEC-040"), Prefix,
                                              *FMythicArchBaseline::ArchFile(TEXT("check.py")));
    FString Output;
    FString Errors;
    int32 ExitCode = INDEX_NONE;
    if (!FPlatformProcess::ExecProcess(Python, *Arguments, &ExitCode, &Output, &Errors) || ExitCode != 0) {
        AddError(FString::Printf(TEXT("UE-DEC-040 failed (%d)\n%s\n%s"), ExitCode, *Output, *Errors));
        return false;
    }
    AddInfo(Errors.TrimStartAndEnd());
    return true;
}
#endif
