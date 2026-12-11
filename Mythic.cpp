// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mythic.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"

#if PLATFORM_WINDOWS && UE_SERVER
#include "Windows/WindowsHWrapper.h"

namespace {
void HonorServerTimerResolution() {
    HANDLE Process = ::GetCurrentProcess();
    PROCESS_POWER_THROTTLING_STATE Power{PROCESS_POWER_THROTTLING_CURRENT_VERSION, 0, 0};
    if (!::GetProcessInformation(Process, ProcessPowerThrottling, &Power, sizeof(Power))) {
        const uint32 Error = ::GetLastError();
        UE_LOG(Myth, Warning, TEXT("Could not read Windows server timer policy (error %u)."), Error);
        return;
    }

    // A hidden Windows 11 process can lose the 1 ms timer resolution requested by Unreal at startup.
    Power.ControlMask |= PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    Power.StateMask &= ~PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    if (!::SetProcessInformation(Process, ProcessPowerThrottling, &Power, sizeof(Power))) {
        const uint32 Error = ::GetLastError();
        UE_LOG(Myth, Warning, TEXT("Could not apply Windows server timer policy (error %u)."), Error);
    }
}
}
#endif

#if WITH_GAMEPLAY_DEBUGGER
#include "GameplayDebugger.h"
#include "Debug/GameplayDebuggerCategory_MythicLivingWorld.h"
#endif

class FMythicGameModule : public FDefaultGameModuleImpl {
    virtual void StartupModule() override {
#if PLATFORM_WINDOWS && UE_SERVER
        HonorServerTimerResolution();
#endif
        if (IsRunningDedicatedServer() && !FApp::ShouldUseThreadingForPerformance()) {
            UE_LOG(Myth, Error, TEXT("Dedicated server started without -useperfthreads, so animation and ParallelFor work run on the game thread. Start it with StartServer.cmd."));
        }
#if WITH_GAMEPLAY_DEBUGGER
        IGameplayDebugger &GameplayDebugger = IGameplayDebugger::Get();
        GameplayDebugger.RegisterCategory(
            "MythicLivingWorld",
            IGameplayDebugger::FOnGetCategory::CreateStatic(&FGameplayDebuggerCategory_MythicLivingWorld::MakeInstance),
            EGameplayDebuggerCategoryState::EnabledInGameAndSimulate);
        GameplayDebugger.NotifyCategoriesChanged();
#endif
    }

    virtual void ShutdownModule() override {
#if WITH_GAMEPLAY_DEBUGGER
        if (IGameplayDebugger::IsAvailable()) {
            IGameplayDebugger::Get().UnregisterCategory("MythicLivingWorld");
        }
#endif
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FMythicGameModule, Mythic, "Mythic");

DEFINE_LOG_CATEGORY(Myth)
DEFINE_LOG_CATEGORY(Myth_Environment)
DEFINE_LOG_CATEGORY(Myth_Mods)
DEFINE_LOG_CATEGORY(MythSaveLoad)
